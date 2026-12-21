#pragma once

/*
	调试配置数据模型（上位机侧）

	对应 03 号文 3.1.2 的四组条目：
		PpItem		程序点
		SampleItem	采集
		WriteItem	常值写回
		WaveItem	波形注入
	外加 DebugConfig 聚合体（含 02 号文 5.1 末尾的 GO 门控参数）。

	设计约定：
	1) 本文件**不依赖 Qt**，只用 <stdint.h> + std::vector，便于用 gcc/g++ 独立编译与单元测试；
	   界面上层再转成 QString/QLabel 显示。
	2) 字段名与 03 号文 3.1.2 逐字对应，字段序与 02 号文 5.2~5.5 的序列化顺序一致；
	   **序列化顺序在 U6 的编译器里定，本文件只定义数据**。
	3) 显示名、单位、备注等**只存 XML（U7）**，不进本模型，也不进字节流。
	4) 本模型同时在 U5（槽位分配）、U6（序列化）、U7（XML）、U16（配置页）复用，
	   任何字段变更都必须同步 03 号文的表与 CFG_VERSION。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "../../../shared/proto/proto_def.h"

/* ------------------------------------------------------------------
 * 枚举与位定义
 * ------------------------------------------------------------------ */

/* 波形类型（03 号文 3.1.5 / 02 号文 6.3：阶跃 / 三角 / 扫频） */
enum DcWaveType
{
	DC_WAVE_STEP = 1,	// 阶跃
	DC_WAVE_TRI = 2,	// 三角
	DC_WAVE_SWEEP = 3	// 扫频
};

/* 注入方式（03 号文 3.1.5：替换 / 叠加） */
enum DcInjectMode
{
	DC_INJECT_REPLACE = 0,	// 替换：直接写瞬时值
	DC_INJECT_ADD = 1		// 叠加：原值 + 瞬时值（饱和）
};

/* 程序点 dutyMask 位（03 号文 3.1.2：bit0 采集 bit1 写回 bit2 注入） */
enum
{
	DC_DUTY_SAMPLE = 0x01,
	DC_DUTY_WRITE = 0x02,
	DC_DUTY_INJECT = 0x04,
	DC_DUTY_ALL = 0x07
};

/* GO 放行方式（02 号文 5.1 末尾两字段） */
enum DcGoMode
{
	DC_GO_AUTO = 0,		// 上电后第 autoGoCycle 拍自动放行（0 = 立即）
	DC_GO_MANUAL = 1	// 等上位机 0x01 手动放行
};

/* 程序点编号上限：协议上是 u8，实际已确认的只有 0~4（02 号文：5 个程序点）。
   15 是承制方给的容器上界，留余量；校验时可被 DcValidateOptions 覆盖。 */
enum { DC_PP_ID_MAX_DEFAULT = 15 };

/* ------------------------------------------------------------------
 * 条目
 * ------------------------------------------------------------------ */

/* 程序点 */
struct PpItem
{
	uint8_t ppId = 0;			// 程序点编号
	uint32_t addr = 0;			// 指令地址（来源 PlatformProfile，界面只读；0 = 未确认）
	bool enable = false;		// 本次是否启用
	uint8_t prio = 0;			// 优先级（编号不是执行顺序时用于排序）
	uint32_t triggerCycle = 0;	// 触发间隔（0/1 = 每拍，N = 每 N 拍一次）；语义待冻结，本期恒 0
	uint8_t dutyMask = 0;		// 见 DC_DUTY_*
};

/* 采集条目 */
struct SampleItem
{
	uint32_t varId = 0;		// 变量编号（槽位分配按此升序）
	uint32_t addr = 0;		// 变量地址
	uint8_t type = 0;		// sit_var_type_t
	uint8_t width = 0;		// 字节宽度
	uint8_t cpuId = 0;		// 所属 CPU
	uint8_t ppId = 0;		// 所属程序点
	uint16_t slot = 0;		// 槽位（编译期分配，模型里初始为 0）
	/* 变量名（如 "g_char_var" / "a[3].f"）。
	   **只存 XML、不进字节流** —— 与"显示名不进字节流"的既有约定一致；
	   compileDebugConfig 不写这个字段。放最后，不打乱上面与序列化对齐的字段序。 */
	std::string varName;
};

/* 常值写回条目 */
struct WriteItem
{
	uint32_t addr = 0;
	uint8_t type = 0;
	uint8_t width = 0;
	uint32_t targetValue = 0;	// 整型为数值本身；f32 为 IEEE754 位模式（03 号文 3.1.5）
								// 注意：界面按「工程量」输入（1.5 / -3 / true），只有本字段与字节流存位模式
	uint32_t startCycle = 0;
	uint32_t endCycle = 0;
	uint8_t ppId = 0;
	uint16_t slot = 0;
	std::string varName;		// 只存 XML、不进字节流（同 SampleItem::varName）
};

/* 波形注入条目
   字段序严格按 02 号文 5.5 表：targetType/targetWidth 在 injectMode 之前 */
struct WaveItem
{
	uint8_t waveType = 0;
	uint8_t targetType = 0;
	uint8_t targetWidth = 0;
	uint32_t amp = 0;			// 幅值（定点 Q 格式，见 03 号文 3.1.4）
	uint32_t freq = 0;			// 起始频率
	uint32_t freqEnd = 0;		// 终止频率（扫频用）
	uint32_t startCycle = 0;
	uint32_t endCycle = 0;
	uint32_t targetAddr = 0;
	uint8_t injectMode = 0;
	uint8_t ppId = 0;
	uint16_t slot = 0;
	std::string varName;		// 注入目标的变量名；只存 XML、不进字节流
};

/* ------------------------------------------------------------------
 * 聚合体
 * ------------------------------------------------------------------ */

struct DebugConfig
{
	uint8_t cpuId = 0;			// 协议 CPU 号（0~5 参与）
	uint8_t goMode = DC_GO_AUTO;
	uint32_t autoGoCycle = 0;	// 仅 goMode=auto 时有意义

	std::vector<PpItem> points;
	std::vector<SampleItem> samples;
	std::vector<WriteItem> writes;
	std::vector<WaveItem> waves;
};

/* ------------------------------------------------------------------
 * 小工具
 * ------------------------------------------------------------------ */

/* 指定程序点是否在配置里且已启用 */
inline bool dcIsPpEnabled(const DebugConfig &cfg, uint8_t ppId)
{
	size_t i;
	for (i = 0; i < cfg.points.size(); ++i)
	{
		if (cfg.points[i].ppId == ppId)
		{
			return cfg.points[i].enable;
		}
	}
	return false;
}

/* 取指定程序点的 dutyMask；不存在返回 0 */
inline uint8_t dcPpDutyMask(const DebugConfig &cfg, uint8_t ppId)
{
	size_t i;
	for (i = 0; i < cfg.points.size(); ++i)
	{
		if (cfg.points[i].ppId == ppId)
		{
			return cfg.points[i].dutyMask;
		}
	}
	return 0;
}

/* 单条采集条目展开后的 4 字节槽位数（03 号文 3.1.3：need = ceil(width/4)） */
inline uint16_t dcSlotNeed(uint8_t width)
{
	return (uint16_t)((width + 3u) / 4u);
}

/* 写回条目能否表达目标值。
   02 号文 5.4 的 writes[] 里 target_value 只有 u32（4 字节），因此：
     - u8/u16/u32/i8/i16/i32/bool  -> 可以（值放低 width 字节，高位按补码/零扩展）
     - f32                          -> 可以（存 IEEE754 位模式）
     - f64                          -> 不行，8 字节装不进 4 字节
     - array / struct               -> 不行，宽度任意
   界面上"目标值"列、Codec 的编解码、校验器共用这一条判断，口径唯一。 */
inline bool dcWriteTypeSupported(uint8_t type)
{
	return (type <= (uint8_t)SIT_TYPE_F32) || (type == (uint8_t)SIT_TYPE_BOOL);
}

/* trigger_cycle 本期恒 0（语义待飞控方/甲方冻结，见 03 号文 5.6）：
   程序点级降频会连带波形注入一起降频，不满足"注入每拍递推"的前提，
   故本期不提供界面入口，编译期一律写 0。 */
enum { DC_TRIGGER_CYCLE_DISABLED = 0 };

/* ------------------------------------------------------------------
 * 「一直有效」的周期语义（协议零改动，仅上位机约定）
 *
 * writes[] 与 waves[] 的 end_cycle 在协议里是 uint32_t，目标机（cfg_parse.c / pre_post.c）
 * 按 k >= start_cycle && k <= end_cycle 闭区间判断。取 uint32_t 上限 4294967295
 * （0xFFFFFFFFu）即"本次试验期间一直生效"（按 10 ms 控制周期约合 497 天）；
 * 试验结束点「结束测试（清配置）」或软停止时，下位机立即清配置并恢复原值。
 *
 * 边界：扫频正弦波（DC_WAVE_SWEEP）在目标机 wave.c 里依赖 end_cycle - start_cycle
 * 计算扫频时长；填「一直有效」会让跨度达到 0xFFFFFFFF 拍，扫频斜率为 0。
 * 因此校验器禁止扫频正弦波使用「一直有效」（必须填有限结束周期）。
 * 界面显示统一为中文「一直有效」，内部真值与字节流仍是 4294967295。
 * ------------------------------------------------------------------ */
static const uint32_t DC_CYCLE_ALWAYS_VALID = 4294967295u;
