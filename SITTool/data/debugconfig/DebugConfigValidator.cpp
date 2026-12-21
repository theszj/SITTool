#include "DebugConfigValidator.h"

/* ------------------------------------------------------------------
 * 内部工具
 * ------------------------------------------------------------------ */

static void addErr(std::vector<DcError> &errors, DcGroup group, int index,
				   DcErrorCode code, const char *field)
{
	DcError e;
	e.group = group;
	e.index = index;
	e.code = code;
	e.field = field;
	errors.push_back(e);
}

/* 标量类型：u8/u16/u32/i8/i16/i32/f32/f64/bool（0~8） */
static bool isScalarType(uint8_t type)
{
	return type <= (uint8_t)SIT_TYPE_BOOL;
}

/* 聚合类型：定长数组 / 结构体（9、10），宽度由配置显式给出 */
static bool isAggregateType(uint8_t type)
{
	return (type == (uint8_t)SIT_TYPE_ARRAY || type == (uint8_t)SIT_TYPE_STRUCT);
}

/* 类型与宽度自洽性：标量必须等于类型宽度；聚合类型必须显式给宽度 */
static void checkTypeWidth(std::vector<DcError> &errors, DcGroup group, int index,
						   uint8_t type, uint8_t width)
{
	if (type > (uint8_t)SIT_TYPE_STRUCT)
	{
		addErr(errors, group, index, DC_E_VAR_TYPE_INVALID, "type");
		return;
	}

	if (isScalarType(type))
	{
		uint8_t expect = sit_type_width(type);
		if (expect == 0 || width != expect)
		{
			addErr(errors, group, index, DC_E_TYPE_WIDTH_MISMATCH, "width");
		}
	}
	else if (isAggregateType(type))
	{
		if (width == 0)
		{
			addErr(errors, group, index, DC_E_TYPE_WIDTH_MISMATCH, "width");
		}
	}
}

/* 时间窗（H1/TS19 Q-16/Q-27）：核心拍号从 1 起算，且区间为闭区间 [start, end]，
   允许单拍 start == end，拒绝 start == 0 或 start > end。 */
static bool isCycleWindowValid(uint32_t startCycle, uint32_t endCycle)
{
	return (startCycle >= 1u && startCycle <= endCycle);
}

/* ------------------------------------------------------------------
 * 对外实现
 * ------------------------------------------------------------------ */

int estimateSampleSlots(const DebugConfig &cfg)
{
	int total = 0;
	size_t i;
	for (i = 0; i < cfg.samples.size(); ++i)
	{
		total += (int)dcSlotNeed(cfg.samples[i].width);
	}
	return total;
}

std::vector<DcError> validateDebugConfig(const DebugConfig &cfg,
										 const DcValidateOptions &options)
{
	std::vector<DcError> errors;
	size_t i;
	size_t j;

	/* ---- 总体 ---- */
	if (!SIT_CPU_IS_ACTIVE(cfg.cpuId))
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CPU_ID_OUT_OF_RANGE, "cpuId");
	}
	if (cfg.goMode != (uint8_t)DC_GO_AUTO && cfg.goMode != (uint8_t)DC_GO_MANUAL)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_GO_MODE_INVALID, "goMode");
	}

	/* ---- points[] ---- */
	if ((int)cfg.points.size() > SIT_CFG_PTS_MAX)
	{
		addErr(errors, DC_GROUP_POINTS, -1, DC_E_TOO_MANY_ITEMS, "points");
	}
	for (i = 0; i < cfg.points.size(); ++i)
	{
		const PpItem &p = cfg.points[i];
		int idx = (int)i;

		if ((int)p.ppId > options.ppIdMax)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_ID_OUT_OF_RANGE, "ppId");
		}
		for (j = 0; j < i; ++j)
		{
			if (cfg.points[j].ppId == p.ppId)
			{
				addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_ID_DUPLICATE, "ppId");
				break;
			}
		}
		/* dutyMask == 0 是合法值：表示"纯心跳点"，回调命中该点只推进周期计数，
		   不采集 / 不写回 / 不注入。程序点改为自动推导后，未被三类条目引用、
		   只被 CycleHeartbeat 引用到的点就是这种（见 00 台账 D-08）。
		   仍然禁止的是"置了未定义位"——只允许低 3 位。 */
		if ((uint8_t)(p.dutyMask & (uint8_t)(~DC_DUTY_ALL)) != 0)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_DUTY_MASK_INVALID, "dutyMask");
		}
		if (p.triggerCycle > (uint32_t)SIT_DBG_TRIGGER_MAX)
		{
			/* TS19 Q-19：协议 PpEntry.trigger_cycle 有效上限 65535，编译期拒绝 */
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_TRIGGER_OUT_OF_RANGE, "triggerCycle");
		}
		if (p.enable && p.addr == 0)
		{
			/* 地址门禁：启用的程序点不许用占位地址（03 号文 2.5.4） */
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_ADDR_UNRESOLVED, "addr");
		}
		else if (p.enable)
		{
			for (j = 0; j < i; ++j)
			{
				if (cfg.points[j].enable && cfg.points[j].addr == p.addr)
				{
					/* 对齐 cfg_parse.c:226：已启用点地址必须唯一，否则目标机拒载 */
					addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_ADDR_DUPLICATE, "addr");
					break;
				}
			}
		}
	}

	/* ---- samples[] ---- */
	if ((int)cfg.samples.size() > SIT_CFG_SAMPLES_MAX)
	{
		addErr(errors, DC_GROUP_SAMPLES, -1, DC_E_TOO_MANY_ITEMS, "samples");
	}
	for (i = 0; i < cfg.samples.size(); ++i)
	{
		const SampleItem &s = cfg.samples[i];
		int idx = (int)i;

		if (s.addr == 0)
		{
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_ADDR_ZERO, "addr");
		}
		checkTypeWidth(errors, DC_GROUP_SAMPLES, idx, s.type, s.width);

		/* 数组策略（2026-11-12）：只允许单个数组元素，不允许整块。
		   整块采集有两个问题：① 上位机解不出元素值（配置里没有元素类型）；
		   ② 元素类型/个数一变，槽位布局就整片漂移。要看全部元素请逐个添加。 */
		if (isAggregateType(s.type))
		{
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_AGGREGATE_NOT_ALLOWED, "type");
		}

		for (j = 0; j < i; ++j)
		{
			if (cfg.samples[j].varId == s.varId)
			{
				addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_VAR_ID_DUPLICATE, "varId");
				break;
			}
		}

		if (!dcIsPpEnabled(cfg, s.ppId))
		{
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_PP_NOT_ENABLED, "ppId");
		}
		else if ((dcPpDutyMask(cfg, s.ppId) & DC_DUTY_SAMPLE) == 0)
		{
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_DUTY_MASK_MISMATCH, "ppId");
		}
	}

	/* ---- writes[] ---- */
	if ((int)cfg.writes.size() > SIT_CFG_WRITES_MAX)
	{
		addErr(errors, DC_GROUP_WRITES, -1, DC_E_TOO_MANY_ITEMS, "writes");
	}
	for (i = 0; i < cfg.writes.size(); ++i)
	{
		const WriteItem &w = cfg.writes[i];
		int idx = (int)i;

		if (w.addr == 0)
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_ADDR_ZERO, "addr");
		}
		checkTypeWidth(errors, DC_GROUP_WRITES, idx, w.type, w.width);

		/* writes[].target_value 在字节流里只有 u32；f64 要 8 字节、聚合类型要任意字节，
		   放不下。不拦住的话序列化只能写低 4 字节，目标机拿到的就是错值。
		   聚合类型单独报"只支持单个元素"（与采集/注入同一口径）。 */
		if (isAggregateType(w.type))
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_AGGREGATE_NOT_ALLOWED, "type");
		}
		else if (!dcWriteTypeSupported(w.type))
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_WRITE_TYPE_UNSUPPORTED, "type");
		}

		if (!isCycleWindowValid(w.startCycle, w.endCycle))
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_CYCLE_WINDOW_INVALID, "endCycle");
		}

		if (!dcIsPpEnabled(cfg, w.ppId))
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_PP_NOT_ENABLED, "ppId");
		}
		else if ((dcPpDutyMask(cfg, w.ppId) & DC_DUTY_WRITE) == 0)
		{
			addErr(errors, DC_GROUP_WRITES, idx, DC_E_DUTY_MASK_MISMATCH, "ppId");
		}
	}

	/* ---- waves[] ---- */
	if ((int)cfg.waves.size() > SIT_CFG_WAVES_MAX)
	{
		addErr(errors, DC_GROUP_WAVES, -1, DC_E_TOO_MANY_ITEMS, "waves");
	}
	for (i = 0; i < cfg.waves.size(); ++i)
	{
		const WaveItem &v = cfg.waves[i];
		int idx = (int)i;

		if (v.waveType != (uint8_t)DC_WAVE_STEP &&
			v.waveType != (uint8_t)DC_WAVE_TRI &&
			v.waveType != (uint8_t)DC_WAVE_SWEEP)
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_WAVE_TYPE_INVALID, "waveType");
		}
		if (v.targetAddr == 0)
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_ADDR_ZERO, "targetAddr");
		}
		checkTypeWidth(errors, DC_GROUP_WAVES, idx, v.targetType, v.targetWidth);

		/* 注入目标同样只允许单个元素且宽度 <= 4 字节（对齐 cfg_parse.c:303，不支持 f64） */
		if (isAggregateType(v.targetType))
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_AGGREGATE_NOT_ALLOWED, "targetType");
		}
		else if (v.targetType <= (uint8_t)SIT_TYPE_STRUCT && !dcWriteTypeSupported(v.targetType))
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_WAVE_TYPE_UNSUPPORTED, "targetType");
		}

		if (v.amp == 0u)
		{
			/* TS19 Q-28 / cfg_parse.c:310：幅值不可为 0 */
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_WAVE_AMP_ZERO, "amp");
		}

		if (v.injectMode != (uint8_t)DC_INJECT_REPLACE && v.injectMode != (uint8_t)DC_INJECT_ADD)
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_INJECT_MODE_INVALID, "injectMode");
		}

		/* 频率语义（R4）：
		   - 阶跃波：不使用频率参数，freq / freqEnd 允许为 0（界面显示「—」，底层存 0）；
		   - 三角波：只用起始频率 freq（1 ~ 奈奎斯特上限），不使用 freqEnd；
		   - 扫频正弦波：freq 与 freqEnd 都要合法（非 0、互不相等、不超过奈奎斯特上限）。
		   H-P2-2（TS19 Q-05）：三角/扫频不得超过控制周期的奈奎斯特上限（10 ms -> 50 Hz）。 */
		if (v.waveType == (uint8_t)DC_WAVE_TRI || v.waveType == (uint8_t)DC_WAVE_SWEEP)
		{
			if (v.freq == 0u || (options.maxWaveFreqHz > 0u && v.freq > options.maxWaveFreqHz))
			{
				addErr(errors, DC_GROUP_WAVES, idx, DC_E_WAVE_FREQ_INVALID, "freq");
			}
		}
		if (v.waveType == (uint8_t)DC_WAVE_SWEEP
			&& (v.freqEnd == 0u || v.freqEnd == v.freq
				|| (options.maxWaveFreqHz > 0u && v.freqEnd > options.maxWaveFreqHz)))
		{
			/* 扫频必须给出与起始不同且不超过奈奎斯特上限的终止频率 */
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_WAVE_FREQ_INVALID, "freqEnd");
		}

		/* 扫频正弦波的目标机实现依赖 end_cycle - start_cycle 计算扫频时长：
		   「一直有效」（0xFFFFFFFF）会让跨度变成约 42.9 亿拍，必须填有限结束周期。 */
		if (v.waveType == (uint8_t)DC_WAVE_SWEEP && v.endCycle == DC_CYCLE_ALWAYS_VALID)
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_SWEEP_ENDCYCLE_INFINITE, "endCycle");
		}

		if (!isCycleWindowValid(v.startCycle, v.endCycle))
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_CYCLE_WINDOW_INVALID, "endCycle");
		}

		if (!dcIsPpEnabled(cfg, v.ppId))
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_PP_NOT_ENABLED, "ppId");
		}
		else if ((dcPpDutyMask(cfg, v.ppId) & DC_DUTY_INJECT) == 0)
		{
			addErr(errors, DC_GROUP_WAVES, idx, DC_E_DUTY_MASK_MISMATCH, "ppId");
		}
	}

	/* ---- 容量（只在调用方给出容量时检查） ---- */
	if (options.slotCapacity > 0)
	{
		int need = estimateSampleSlots(cfg);
		if (need > options.slotCapacity)
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_SLOT_CAPACITY_EXCEEDED, "samples");
		}
	}

	return errors;
}

bool isDebugConfigValid(const DebugConfig &cfg, const DcValidateOptions &options)
{
	return validateDebugConfig(cfg, options).empty();
}

/* ------------------------------------------------------------------
 * 名称与说明
 * ------------------------------------------------------------------ */

const char *dcGroupName(DcGroup group)
{
	switch (group)
	{
	case DC_GROUP_GENERAL:	return "general";
	case DC_GROUP_POINTS:	return "points";
	case DC_GROUP_SAMPLES:	return "samples";
	case DC_GROUP_WRITES:	return "writes";
	case DC_GROUP_WAVES:	return "waves";
	default:				return "unknown";
	}
}

const char *dcErrorCodeName(DcErrorCode code)
{
	switch (code)
	{
	case DC_OK:							return "OK";
	case DC_E_CPU_ID_OUT_OF_RANGE:		return "CPU_ID_OUT_OF_RANGE";
	case DC_E_GO_MODE_INVALID:			return "GO_MODE_INVALID";
	case DC_E_TOO_MANY_ITEMS:			return "TOO_MANY_ITEMS";
	case DC_E_PP_ID_OUT_OF_RANGE:		return "PP_ID_OUT_OF_RANGE";
	case DC_E_PP_ID_DUPLICATE:			return "PP_ID_DUPLICATE";
	case DC_E_PP_ADDR_UNRESOLVED:		return "PP_ADDR_UNRESOLVED";
	case DC_E_DUTY_MASK_INVALID:		return "DUTY_MASK_INVALID";
	case DC_E_PP_NOT_ENABLED:			return "PP_NOT_ENABLED";
	case DC_E_DUTY_MASK_MISMATCH:		return "DUTY_MASK_MISMATCH";
	case DC_E_VAR_ID_DUPLICATE:			return "VAR_ID_DUPLICATE";
	case DC_E_ADDR_ZERO:				return "ADDR_ZERO";
	case DC_E_VAR_TYPE_INVALID:			return "VAR_TYPE_INVALID";
	case DC_E_TYPE_WIDTH_MISMATCH:		return "TYPE_WIDTH_MISMATCH";
	case DC_E_CYCLE_WINDOW_INVALID:		return "CYCLE_WINDOW_INVALID";
	case DC_E_WAVE_TYPE_INVALID:		return "WAVE_TYPE_INVALID";
	case DC_E_WAVE_FREQ_INVALID:		return "WAVE_FREQ_INVALID";
	case DC_E_INJECT_MODE_INVALID:		return "INJECT_MODE_INVALID";
	case DC_E_SLOT_CAPACITY_EXCEEDED:	return "SLOT_CAPACITY_EXCEEDED";
	case DC_E_SLOT_ITEM_TOO_LARGE:		return "SLOT_ITEM_TOO_LARGE";
	case DC_E_CFG_TOO_LARGE:		return "CFG_TOO_LARGE";
	case DC_E_CFG_BAD_MAGIC:		return "CFG_BAD_MAGIC";
	case DC_E_CFG_BAD_VERSION:		return "CFG_BAD_VERSION";
	case DC_E_CFG_BAD_LENGTH:		return "CFG_BAD_LENGTH";
	case DC_E_CFG_BAD_CRC:		return "CFG_BAD_CRC";
	case DC_E_CFG_TRUNCATED:		return "CFG_TRUNCATED";
	case DC_E_XML_PARSE:			return "XML_PARSE";
	case DC_E_XML_MISSING_ATTR:	return "XML_MISSING_ATTR";
	case DC_E_XML_BAD_VALUE:		return "XML_BAD_VALUE";
	case DC_E_PROFILE_PARSE:			return "PROFILE_PARSE";
	case DC_E_PROFILE_MISSING_FIELD:			return "PROFILE_MISSING_FIELD";
	case DC_E_PROFILE_BAD_VALUE:			return "PROFILE_BAD_VALUE";
	case DC_E_PROFILE_VERSION_UNSUPPORTED:			return "PROFILE_VERSION_UNSUPPORTED";
	case DC_E_PP_NOT_IN_PROFILE:			return "PP_NOT_IN_PROFILE";
	case DC_E_ADDR_GATE_UNVERIFIED:			return "ADDR_GATE_UNVERIFIED";
	case DC_E_GATE_SKIPPED_OFFLINE:			return "GATE_SKIPPED_OFFLINE";
	case DC_E_TIMING_PROVISIONAL:			return "TIMING_PROVISIONAL";
	case DC_E_RESUME_INSNKIND_CONFLICT:			return "RESUME_INSNKIND_CONFLICT";
	case DC_E_PP_ADDR_MISMATCH:			return "PP_ADDR_MISMATCH";
	case DC_E_ADDR_GATE_ZERO_ADDR:			return "ADDR_GATE_ZERO_ADDR";
	case DC_E_WRITE_TYPE_UNSUPPORTED:		return "WRITE_TYPE_UNSUPPORTED";
	case DC_E_PP_OVER_BP_LIMIT:			return "PP_OVER_BP_LIMIT";
	case DC_E_AGGREGATE_NOT_ALLOWED:	return "AGGREGATE_NOT_ALLOWED";
	case DC_E_PP_TRIGGER_OUT_OF_RANGE:	return "PP_TRIGGER_OUT_OF_RANGE";
	case DC_E_PP_ADDR_DUPLICATE:		return "PP_ADDR_DUPLICATE";
	case DC_E_WAVE_TYPE_UNSUPPORTED:	return "WAVE_TYPE_UNSUPPORTED";
	case DC_E_WAVE_AMP_ZERO:			return "WAVE_AMP_ZERO";
	case DC_E_SWEEP_ENDCYCLE_INFINITE:	return "SWEEP_ENDCYCLE_INFINITE";
	default:							return "UNKNOWN";
	}
}

const char *dcErrorText(DcErrorCode code)
{
	/* 中文说明：用窄字符串字面量（工程既有写法），界面侧用 QString::fromLocal8Bit 显示 */
	switch (code)
	{
	case DC_OK:							return "无错误";
	case DC_E_CPU_ID_OUT_OF_RANGE:		return "CPU 号超出范围（0～5 参与，BFCC 不参与）";
	case DC_E_GO_MODE_INVALID:			return "GO 放行方式非法（只能 auto 或 manual）";
	case DC_E_TOO_MANY_ITEMS:			return "条目数超过上限";
	case DC_E_PP_ID_OUT_OF_RANGE:		return "程序点编号超出范围";
	case DC_E_PP_ID_DUPLICATE:			return "程序点编号重复";
	case DC_E_PP_ADDR_UNRESOLVED:		return "启用的程序点地址为 0（地址尚未确认）";
	case DC_E_DUTY_MASK_INVALID:		return "程序点功能掩码非法（只能用低 3 位；0 表示仅心跳）";
	case DC_E_PP_NOT_ENABLED:			return "引用了未启用或不存在的程序点";
	case DC_E_DUTY_MASK_MISMATCH:		return "该程序点未开启对应的功能位（采集/写回/注入）";
	case DC_E_VAR_ID_DUPLICATE:			return "采集条目的变量编号重复";
	case DC_E_ADDR_ZERO:				return "变量地址为 0";
	case DC_E_VAR_TYPE_INVALID:			return "变量类型非法（应为 0～10）";
	case DC_E_TYPE_WIDTH_MISMATCH:		return "变量类型与字节宽度不一致";
	case DC_E_CYCLE_WINDOW_INVALID:		return "周期区间非法（拍号从 1 起算，且起始不能大于结束）";
	case DC_E_WAVE_TYPE_INVALID:		return "波形类型非法（1 阶跃 / 2 三角 / 3 扫频）";
	case DC_E_WAVE_FREQ_INVALID:		return "频率非法（三角波/扫频的起始频率须为 1~奈奎斯特上限 Hz；扫频终止频率须非 0、不等于起始频率且不超过上限；阶跃波不使用频率）";
	case DC_E_INJECT_MODE_INVALID:		return "注入方式非法（0 替换 / 1 叠加）";
	case DC_E_SLOT_CAPACITY_EXCEEDED:	return "采集展开后的槽位总数超过容量";
	case DC_E_SLOT_ITEM_TOO_LARGE:		return "单条变量展开后超过一组容量，无法装入回传帧";
	case DC_E_CFG_TOO_LARGE:		return "配置块超出容量上限";
	case DC_E_CFG_BAD_MAGIC:		return "配置块魔数不符（设备上不是本工具的配置）";
	case DC_E_CFG_BAD_VERSION:		return "配置块版本号与当前程序不一致（需重新下发）";
	case DC_E_CFG_BAD_LENGTH:		return "配置块长度与自述长度不一致（被截断或串包）";
	case DC_E_CFG_BAD_CRC:		return "配置块 CRC 校验失败（内容已损坏）";
	case DC_E_CFG_TRUNCATED:		return "配置块在读取条目时越界（条目数或字段宽度不对）";
	case DC_E_XML_PARSE:			return "XML 语法错误，无法解析配置文件";
	case DC_E_XML_MISSING_ATTR:	return "配置文件缺少必需属性";
	case DC_E_XML_BAD_VALUE:		return "配置文件里的属性值非法";
	case DC_E_PROFILE_PARSE:			return "平台参数配置文件缺失或无法解析（地址门禁按全部未确认处理）";
	case DC_E_PROFILE_MISSING_FIELD:			return "平台参数配置缺少必需的元素或属性";
	case DC_E_PROFILE_BAD_VALUE:			return "平台参数配置里的属性值非法";
	case DC_E_PROFILE_VERSION_UNSUPPORTED:			return "平台参数配置的 schemaVersion 不受支持（当前只认 2）";
	case DC_E_PP_NOT_IN_PROFILE:			return "运行配置引用了平台配置里未登记或未启用的程序点";
	case DC_E_ADDR_GATE_UNVERIFIED:			return "程序点地址未确认（addrSource 不是 verified），禁止登记断点";
	case DC_E_GATE_SKIPPED_OFFLINE:			return "脱机模式已跳过地址门禁（不设断点）";
	case DC_E_TIMING_PROVISIONAL:			return "时序参数为拟定值，未实测，不得作为验收依据";
	case DC_E_RESUME_INSNKIND_CONFLICT:			return "断点恢复策略 nop_skip 只能用于 nop_anchor 程序点（跳过业务指令会改变控制律行为）";
	case DC_E_PP_ADDR_MISMATCH:			return "运行配置里的程序点地址与工程配置不一致（地址唯一来源应为工程配置）";
	case DC_E_ADDR_GATE_ZERO_ADDR:			return "程序点声称地址已核对（verified）但地址为 0，自相矛盾，禁止登记断点";
	case DC_E_WRITE_TYPE_UNSUPPORTED:		return "写回的目标值只有 4 字节，装不下 f64 或数组/结构体；请改用 1/2/4 字节的标量类型";
	case DC_E_PP_OVER_BP_LIMIT:			return "本次引用到的程序点数超过平台配置里的硬件断点上限（Breakpoint/@limit）";
	case DC_E_AGGREGATE_NOT_ALLOWED:	return "数组/结构体只支持单个元素：请按元素逐个添加（如 g_surface[0]），不允许整块操作";
	case DC_E_PP_TRIGGER_OUT_OF_RANGE:	return "程序点触发周期超出上限（最大 65535）";
	case DC_E_PP_ADDR_DUPLICATE:		return "多个已启用程序点填写了相同地址，目标机会拒载";
	case DC_E_WAVE_TYPE_UNSUPPORTED:	return "波形注入只支持 1/2/4 字节标量类型（不支持 f64）";
	case DC_E_WAVE_AMP_ZERO:			return "波形幅值不能为 0";
	case DC_E_SWEEP_ENDCYCLE_INFINITE:	return "扫频正弦波必须填写有限的结束周期（用于计算扫频时长）";
	default:							return "未知错误";
	}
}
