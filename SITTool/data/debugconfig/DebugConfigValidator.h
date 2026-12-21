#pragma once

/*
	调试配置校验器

	职责：把"人填的四组条目"检查到"可以安全编译成字节流"的程度，**只报告不修正**。
	设计要点：
	1) 一次性收集**全部**错误（不 fail-fast），界面才能一次列全让人改；
	2) 每条错误带 (组别, 条目下标, 错误码, 字段名)，界面可定位到具体单元格；
	3) 错误码是稳定的 ASCII 枚举，显示文本单独给，便于单元测试断言不依赖中文字符串；
	4) 容量类检查（槽位总数）需要 R2 容量，容量值待飞控方给出，
	   故设计成 DcValidateOptions.slotCapacity，0 = 暂不检查（**不编造容量数字**）。
*/

#include <vector>

#include "DebugConfig.h"

/* 组别 */
enum DcGroup
{
	DC_GROUP_GENERAL = 0,	// 与具体条目无关（cpuId、GO 参数、总槽位）
	DC_GROUP_POINTS,		// points[]
	DC_GROUP_SAMPLES,		// samples[]
	DC_GROUP_WRITES,		// writes[]
	DC_GROUP_WAVES			// waves[]
};

/* 错误码（顺序即稳定标识，测试与日志都用它，不要随意重排） */
enum DcErrorCode
{
	DC_OK = 0,
	DC_E_CPU_ID_OUT_OF_RANGE,		// cpuId 不在 0~5
	DC_E_GO_MODE_INVALID,			// goMode 不是 auto/manual
	DC_E_TOO_MANY_ITEMS,			// 条目数超上限
	DC_E_PP_ID_OUT_OF_RANGE,		// ppId 超范围
	DC_E_PP_ID_DUPLICATE,			// ppId 重复
	DC_E_PP_ADDR_UNRESOLVED,		// 启用的程序点地址为 0（= 未确认，地址门禁）
	DC_E_DUTY_MASK_INVALID,			// dutyMask 为 0 或含未定义位
	DC_E_PP_NOT_ENABLED,			// 引用了未启用/不存在的程序点
	DC_E_DUTY_MASK_MISMATCH,		// 该程序点未开启对应功能位（采集/写回/注入）
	DC_E_VAR_ID_DUPLICATE,			// 采集条目 varId 重复
	DC_E_ADDR_ZERO,					// 变量地址为 0
	DC_E_VAR_TYPE_INVALID,			// 变量类型不在 0~10
	DC_E_TYPE_WIDTH_MISMATCH,		// 类型与宽度不自洽
	DC_E_CYCLE_WINDOW_INVALID,		// startCycle >= endCycle
	DC_E_WAVE_TYPE_INVALID,			// 波形类型不是 1/2/3
	DC_E_WAVE_FREQ_INVALID,			// 三角/扫频起始频率为 0 或超上限；扫频终止频率不合法（阶跃波不校验频率）
	DC_E_INJECT_MODE_INVALID,		// 注入方式不是 替换/叠加
	DC_E_SLOT_CAPACITY_EXCEEDED,	// 展开槽位超容量（容量由调用方给）
	DC_E_SLOT_ITEM_TOO_LARGE,		// 单条变量展开后比一整组还大（永远装不进去）
	DC_E_CFG_TOO_LARGE,			// 配置块超出容量上限（SIT_CFG_MAX_LEN）
	DC_E_CFG_BAD_MAGIC,			// 配置块魔数不符
	DC_E_CFG_BAD_VERSION,			// 配置块版本号不符
	DC_E_CFG_BAD_LENGTH,			// 配置块长度与 payload_len 不自洽
	DC_E_CFG_BAD_CRC,				// 配置块 CRC 校验失败
	DC_E_CFG_TRUNCATED,			// 配置块在读取某字段时越界（被截断）
	DC_E_XML_PARSE,				// XML 语法错误（无法解析成文档）
	DC_E_XML_MISSING_ATTR,		// XML 缺少必需属性
	DC_E_XML_BAD_VALUE,			// XML 属性值非法（数字越界/超出可接受范围）
	/* ---- U8：平台参数配置文件（PlatformProfile）与两条启动门禁 ---- */
	DC_E_PROFILE_PARSE,				// 平台配置文件缺失/无法解析
	DC_E_PROFILE_MISSING_FIELD,		// 平台配置缺少必需元素或属性
	DC_E_PROFILE_BAD_VALUE,			// 平台配置属性值非法
	DC_E_PROFILE_VERSION_UNSUPPORTED,	// schemaVersion 不受支持
	DC_E_PP_NOT_IN_PROFILE,			// 运行配置引用了未登记或未启用的程序点
	DC_E_ADDR_GATE_UNVERIFIED,		// 地址门禁：启用点 addrSource != verified
	DC_E_GATE_SKIPPED_OFFLINE,		// 脱机模式跳过地址门禁（提示）
	DC_E_TIMING_PROVISIONAL,		// 时序为拟定值（提示）
	DC_E_RESUME_INSNKIND_CONFLICT,	// business_insn 程序点选了 nop_skip（03 号文五条硬约束）
	DC_E_PP_ADDR_MISMATCH,			// 运行配置地址与工程配置不一致（提示）
	DC_E_ADDR_GATE_ZERO_ADDR,		// 地址门禁：声称 verified 但 addr==0（自相矛盾）
	/* ---- 写回目标值：4 字节装不下该类型 ---- */
	DC_E_WRITE_TYPE_UNSUPPORTED,	// writes[].target_value 只有 u32，f64/聚合类型无法承载
	/* ---- 程序点自动推导（DcPointDerive）：引用的点数超过硬件断点上限 ---- */
	DC_E_PP_OVER_BP_LIMIT,			// points[] 条数 > PlatformProfile/Breakpoint@limit（limit=0 不检查）
	/* ---- 数组策略：只允许单个元素，不允许整块 ---- */
	DC_E_AGGREGATE_NOT_ALLOWED,		// samples/writes/waves 出现 ARRAY/STRUCT（整块操作）
	/* ---- H1：与目标机 shared/sitdbg/src/cfg_parse.c 对齐的 4 项编译期拦截 ---- */
	DC_E_PP_TRIGGER_OUT_OF_RANGE,	// points[].triggerCycle > SIT_DBG_TRIGGER_MAX (65535，Q-19)
	DC_E_PP_ADDR_DUPLICATE,			// 多个已启用程序点填写了相同指令地址
	DC_E_WAVE_TYPE_UNSUPPORTED,		// waves[].targetType 超出 4 字节（如 f64，目标机拒载）
	DC_E_WAVE_AMP_ZERO,				// waves[].amp == 0（目标机拒载，Q-28）
	/* ---- R3：扫频正弦波必须填有限的结束周期（依赖 end_cycle - start_cycle 算扫频时长） ---- */
	DC_E_SWEEP_ENDCYCLE_INFINITE	// waves[] 扫频行的 endCycle == 4294967295（一直有效）
};

/* 一条错误 */
struct DcError
{
	DcGroup group = DC_GROUP_GENERAL;
	int index = -1;					// 条目下标；-1 表示与条目无关
	DcErrorCode code = DC_OK;
	const char *field = "";			// 出错字段名（ASCII），如 "ppId"/"width"
};

/* 校验选项 */
struct DcValidateOptions
{
	int ppIdMax = DC_PP_ID_MAX_DEFAULT;	// 程序点编号上限
	int slotCapacity = SIT_R2_CAP;		// H1：默认对齐目标机 R2 容量（512）；传 0 可显式关闭检查
	uint32_t maxWaveFreqHz = 50u;		// H-P2-2：周期波形奈奎斯特上限（10 ms 周期默认 50 Hz）；0 = 不限
};

/* 错误码 -> 稳定 ASCII 名（日志/测试用） */
const char *dcErrorCodeName(DcErrorCode code);

/* 组别 -> 稳定 ASCII 名 */
const char *dcGroupName(DcGroup group);

/* 错误码 -> 中文说明（界面显示用）。
   只描述"为什么错"，位置由 DcError 的 group/index/field 提供，
   界面按「组别[下标].字段：说明」拼装，避免在库里做字符串格式化。 */
const char *dcErrorText(DcErrorCode code);

/* 全量校验：返回空表示通过 */
std::vector<DcError> validateDebugConfig(const DebugConfig &cfg,
										 const DcValidateOptions &options = DcValidateOptions());

/* 便捷判断 */
bool isDebugConfigValid(const DebugConfig &cfg,
						const DcValidateOptions &options = DcValidateOptions());

/* 采集条目展开后的槽位总数（不做分组，只做"够不够装"的粗估；
   精确的按组分配在 U6 的编译器里做） */
int estimateSampleSlots(const DebugConfig &cfg);
