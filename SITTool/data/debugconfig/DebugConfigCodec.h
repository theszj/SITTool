#pragma once

/*
	DebugConfigCodec —— DebugConfig 与表格行 编解码（U16b）

	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	职责：
	1. DebugConfig 四组条目 → DcRow 字符串数组（编码）
	2. DcRow 字符串数组 → DebugConfig 四组条目（解码）
	3. DcError → DcCellError 映射（校验红标定位）

	编码规则：
	  - 数值字段 → 十进制字符串（addr 用十六进制 "0x..."）
	  - bool 字段 → "true"/"false"
	  - slot 字段 → 十进制（编译期分配，显示用）
	  - **写回的「目标值」与波形的「幅值」按工程量显示**（写回 f32 显示 1.5；
	    波形幅值按工程量与 Q16.16 定点互转，如 10 ↔ 0x000A0000），
	    分别由 writeValueToText / writeTextToValue 与 waveAmpToText / waveTextToAmp 转换；
	    以 "0x" 开头视为直接给位模式 / 原始 Q16.16（高级兜底），不受工程量换算影响。
*/

#include <stdint.h>
#include <string>
#include <vector>

#include "DebugConfig.h"
#include "DebugConfigTableModel.h"
#include "DebugConfigValidator.h"

class DebugConfigCodec
{
public:
	/* ---- 编码：DebugConfig → DcRow ---- */
	static std::vector<DcRow> encodePoints(const DebugConfig &cfg);
	static std::vector<DcRow> encodeSamples(const DebugConfig &cfg);
	static std::vector<DcRow> encodeWrites(const DebugConfig &cfg);
	static std::vector<DcRow> encodeWaves(const DebugConfig &cfg);

	/* ---- 解码：DcRow → DebugConfig ---- */
	static bool decodePoints(const std::vector<DcRow> &rows, std::vector<PpItem> &out);
	static bool decodeSamples(const std::vector<DcRow> &rows, std::vector<SampleItem> &out);
	static bool decodeWrites(const std::vector<DcRow> &rows, std::vector<WriteItem> &out);
	static bool decodeWaves(const std::vector<DcRow> &rows, std::vector<WaveItem> &out);

	/* ---- 校验错误 → UI 红标 ---- */
	static DcCellError errorToCell(const DcError &err);

	/* ---- 数值编解码工具（public 供测试） ---- */
	static std::string u32ToStr(uint32_t v);
	static std::string u32ToHex(uint32_t v);
	static std::string boolToStr(bool v);
	static bool strToU32(const std::string &s, uint32_t &out);
	static bool strToBool(const std::string &s, bool &out);

	/* ---- 写回目标值：位模式与工程量文本互转 ----
	   type 为 sit_var_type_t；width 是该类型的字节宽度（用于范围检查）。
	   两者都只处理"能表达的值"——dcWriteTypeSupported 为 false 时直接返回 false，
	   与校验器 DC_E_WRITE_TYPE_UNSUPPORTED 同一口径。 */

	/* 位模式 → 工程量文本。成功时 text 为 "1.5" / "-3" / "true" / "0x..."（NaN/Inf 用位模式）。 */
	static bool writeValueToText(uint8_t type, uint8_t width, uint32_t bits, std::string &text);

	/* 工程量文本 → 位模式。失败返回 false（超范围、非法字符、类型不支持）。
	   接受十进制整数/小数、true/false，以及 "0x" 前缀的直接位模式。 */
	static bool writeTextToValue(uint8_t type, uint8_t width, const std::string &text, uint32_t &bits);

	/* 该类型能否作为写回目标（= DebugConfig.h 的 dcWriteTypeSupported，为方便调用再导出一份） */
	static bool writeTypeSupported(uint8_t type);

	/* ---- 波形幅值：Q16.16 位模式与工程量文本互转 ----
	   Q16.16（65536 = 1.0）：界面显示与输入工程量（如 "10" / "1.5" / "-5"），
	   内部与字节流存有符号 32 位定点 Q16.16（范围 -32768 ~ 32767.99998）。
	   "0x" 前缀仍按原始 32 位 Q16.16 位模式解析（兼容高级用法）。 */
	static std::string waveAmpToText(uint32_t ampQ16);
	static bool waveTextToAmp(const std::string &text, uint32_t &ampQ16);

	/* ---- 回传槽位 → 数值（S02 绘图 / 动态分析表用） ----
	   bits 是回传帧里的原始 4 字节（解析层已经大端转主机序），type 为 sit_var_type_t。
	   只处理单槽（宽度 ≤ 4）的类型；f64 占 2 槽，走 multiSlotValueToDouble()。
	   与 writeValueToText 的区别：那个是"位模式 → 给人看的文本"，这个是"位模式 → 给曲线用的 double"，
	   所以不做规范性检查（回传数据不保证是规范形式，越界值按类型截断即可）。 */
	static bool slotValueToDouble(uint32_t bits, uint8_t type, double &out);

	/* ---- 多槽 → 数值（P1-2：f64 占 2 槽） ----
	   slotWords 是回传帧里**连续的** slotCount 个槽（解析层已按大端解成 u32，顺序 = 地址升序），
	   slotCount = ceil(width/4)。
	     · f64：两槽按大端拼成 8 字节（低地址槽为高 32 位）→ memcpy 成 double
	     · 宽度 ≤4 的类型：等价于 slotValueToDouble(slotWords[0])
	     · array / struct：仍返回 false。配置里只有 type + width、**没有元素类型**，
	       "取第 0 元素"无从定义；要看数组请按元素分别采集（DebugConfigUI 的切片）。
	   why 非空时写入失败原因，供界面提示（调用方可传 nullptr 忽略）。 */
	static bool multiSlotValueToDouble(const uint32_t *slotWords, int slotCount,
									   uint8_t type, double &out,
									   std::string *why = nullptr);
};
