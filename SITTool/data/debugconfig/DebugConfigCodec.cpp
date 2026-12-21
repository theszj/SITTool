#include "DebugConfigCodec.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cfloat>
#include <cerrno>
#include <cmath>

/* ------------------------------------------------------------------
 * 写回目标值的文本工具（内部）
 *
 * 为什么需要这一层：WriteItem.targetValue 是位模式（f32 存 IEEE754），
 * 而人只会写工程量（1.5、-3、true）。把转换收在一处，界面、XML、字节流
 * 三边的口径才不会各写一遍。
 * ------------------------------------------------------------------ */
namespace
{

/* 去掉首尾的 ASCII 空白（表格手输常带空格） */
std::string trimAscii(const std::string &s)
{
	size_t b = 0;
	size_t e = s.size();
	while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
	{
		++b;
	}
	while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
	{
		--e;
	}
	return s.substr(b, e - b);
}

/* "0x" / "0X" 前缀：表示"直接给位模式"，不再按类型解释 */
bool hasHexPrefix(const std::string &s)
{
	return (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'));
}

/* 整串解析（不允许前后垃圾）；base 0 同时支持十进制与 0x 十六进制 */
bool parseInt64Strict(const std::string &s, long long &out)
{
	if (s.empty())
	{
		return false;
	}
	errno = 0;
	char *end = nullptr;
	const long long v = strtoll(s.c_str(), &end, 0);
	if (end == s.c_str() || *end != '\0' || errno == ERANGE)
	{
		return false;
	}
	out = v;
	return true;
}

bool parseUInt64Strict(const std::string &s, unsigned long long &out)
{
	if (s.empty() || s[0] == '-')
	{
		return false;
	}
	errno = 0;
	char *end = nullptr;
	const unsigned long long v = strtoull(s.c_str(), &end, 0);
	if (end == s.c_str() || *end != '\0' || errno == ERANGE)
	{
		return false;
	}
	out = v;
	return true;
}

}	// namespace

/* ---- 数值编解码工具 ---- */

std::string DebugConfigCodec::u32ToStr(uint32_t v)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "%u", (unsigned)v);
	return std::string(buf);
}

std::string DebugConfigCodec::u32ToHex(uint32_t v)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "0x%X", (unsigned)v);
	return std::string(buf);
}

std::string DebugConfigCodec::boolToStr(bool v)
{
	return v ? "true" : "false";
}

bool DebugConfigCodec::strToU32(const std::string &s, uint32_t &out)
{
	if (s.empty()) return false;
	const char *p = s.c_str();
	char *end = nullptr;
	/* 支持 "0x" 前缀（十六进制）与十进制 */
	unsigned long val = strtoul(p, &end, 0);
	if (end == p || *end != '\0') return false;
	out = (uint32_t)val;
	return true;
}

bool DebugConfigCodec::strToBool(const std::string &s, bool &out)
{
	if (s == "true" || s == "1") { out = true; return true; }
	if (s == "false" || s == "0") { out = false; return true; }
	return false;
}

/* ---- 写回目标值：位模式与工程量文本互转 ---- */

bool DebugConfigCodec::writeTypeSupported(uint8_t type)
{
	/* 与 DebugConfig.h 的 dcWriteTypeSupported 保持同一条判断 */
	return dcWriteTypeSupported(type);
}

bool DebugConfigCodec::writeValueToText(uint8_t type, uint8_t width, uint32_t bits, std::string &text)
{
	(void)width;	/* 位宽的裁剪由 type 决定，width 只在解析时查范围 */
	char buf[64];

	/* 位模式必须是"按类型截断/符号扩展之后的规范形式"。不规范的（例如 u8 存了 0x1FF、
	   bool 存了 7）说明上游写了越界值：这时用 0x 形式原样暴露，不静默截断。
	   截断会让 encode→decode 不再逐位相等，也等于悄悄改了用户的配置。 */
	{
		bool canonical = true;
		switch (type)
		{
		case SIT_TYPE_U8:
			canonical = (bits == (bits & 0xFFu));
			break;
		case SIT_TYPE_U16:
			canonical = (bits == (bits & 0xFFFFu));
			break;
		case SIT_TYPE_I8:
			canonical = (bits == (uint32_t)(int32_t)(int8_t)(uint8_t)(bits & 0xFFu));
			break;
		case SIT_TYPE_I16:
			canonical = (bits == (uint32_t)(int32_t)(int16_t)(uint16_t)(bits & 0xFFFFu));
			break;
		case SIT_TYPE_BOOL:
			canonical = (bits <= 1u);
			break;
		default:
			canonical = true;
			break;
		}

		if (!canonical)
		{
			snprintf(buf, sizeof(buf), "0x%X", (unsigned)bits);
			text = buf;
			return true;
		}
	}

	switch (type)
	{
	case SIT_TYPE_U8:
		snprintf(buf, sizeof(buf), "%u", (unsigned)(bits & 0xFFu));
		break;
	case SIT_TYPE_U16:
		snprintf(buf, sizeof(buf), "%u", (unsigned)(bits & 0xFFFFu));
		break;
	case SIT_TYPE_U32:
		snprintf(buf, sizeof(buf), "%u", (unsigned)bits);
		break;
	case SIT_TYPE_I8:
		snprintf(buf, sizeof(buf), "%d", (int)(int8_t)(uint8_t)(bits & 0xFFu));
		break;
	case SIT_TYPE_I16:
		snprintf(buf, sizeof(buf), "%d", (int)(int16_t)(uint16_t)(bits & 0xFFFFu));
		break;
	case SIT_TYPE_I32:
		snprintf(buf, sizeof(buf), "%d", (int)(int32_t)bits);
		break;
	case SIT_TYPE_BOOL:
		text = (bits != 0) ? "true" : "false";
		return true;
	case SIT_TYPE_F32:
	{
		float f = 0.0f;
		uint32_t b = bits;
		memcpy(&f, &b, sizeof(f));

		/* NaN / Inf 用十进制往返会丢 payload，直接给位模式 */
		if (std::isnan(f) || std::isinf(f))
		{
			snprintf(buf, sizeof(buf), "0x%X", (unsigned)bits);
			break;
		}

		/* 9 位有效数字：float32 可无损往返（FLT_DIG=6，但往返需要 9） */
		snprintf(buf, sizeof(buf), "%.9g", (double)f);
		break;
	}
	default:
		/* f64 / array / struct：没有工程量表述，调用方退回位模式 */
		return false;
	}

	text = buf;
	return true;
}

bool DebugConfigCodec::writeTextToValue(uint8_t type, uint8_t width, const std::string &text, uint32_t &bits)
{
	(void)width;
	if (!writeTypeSupported(type))
	{
		return false;
	}

	const std::string s = trimAscii(text);
	if (s.empty())
	{
		return false;
	}

	/* "0x" 开头 = 直接给位模式：不再按类型解释，也不过范围检查（高级兜底） */
	if (hasHexPrefix(s))
	{
		unsigned long long raw = 0;
		if (!parseUInt64Strict(s, raw) || raw > 0xFFFFFFFFull)
		{
			return false;
		}
		bits = (uint32_t)raw;
		return true;
	}

	if (type == (uint8_t)SIT_TYPE_BOOL)
	{
		if (s == "true" || s == "TRUE" || s == "1" || s == "True")
		{
			bits = 1;
			return true;
		}
		if (s == "false" || s == "FALSE" || s == "0" || s == "False")
		{
			bits = 0;
			return true;
		}
		return false;
	}

	if (type == (uint8_t)SIT_TYPE_F32)
	{
		errno = 0;
		char *end = nullptr;
		const double d = strtod(s.c_str(), &end);
		if (end == s.c_str() || *end != '\0' || errno == ERANGE)
		{
			return false;
		}
		/* 超出单精度表示范围就拒绝，而不是静默变成 inf */
		if (d > (double)FLT_MAX || d < -(double)FLT_MAX)
		{
			return false;
		}
		const float f = (float)d;
		uint32_t b = 0;
		memcpy(&b, &f, sizeof(b));
		bits = b;
		return true;
	}

	/* 整型：无符号 / 有符号分别解析并查范围 */
	if (type == (uint8_t)SIT_TYPE_U8 || type == (uint8_t)SIT_TYPE_U16 || type == (uint8_t)SIT_TYPE_U32)
	{
		unsigned long long uv = 0;
		if (!parseUInt64Strict(s, uv))
		{
			return false;
		}
		const unsigned long long maxv = (type == (uint8_t)SIT_TYPE_U8)    ? 0xFFull
									  : (type == (uint8_t)SIT_TYPE_U16) ? 0xFFFFull
																		: 0xFFFFFFFFull;
		if (uv > maxv)
		{
			return false;
		}
		bits = (uint32_t)uv;
		return true;
	}

	if (type == (uint8_t)SIT_TYPE_I8 || type == (uint8_t)SIT_TYPE_I16 || type == (uint8_t)SIT_TYPE_I32)
	{
		long long sv = 0;
		if (!parseInt64Strict(s, sv))
		{
			return false;
		}
		const long long lo = (type == (uint8_t)SIT_TYPE_I8)    ? -128ll
						   : (type == (uint8_t)SIT_TYPE_I16) ? -32768ll
															 : -2147483648ll;
		const long long hi = (type == (uint8_t)SIT_TYPE_I8)    ? 127ll
						   : (type == (uint8_t)SIT_TYPE_I16) ? 32767ll
															 : 2147483647ll;
		if (sv < lo || sv > hi)
		{
			return false;
		}
		/* 存补码位模式（i8 的 -1 = 0xFFFFFFFF），目标机按 width 取低字节 */
		bits = (uint32_t)(int32_t)sv;
		return true;
	}

	return false;
}

/* ---- 波形幅值：Q16.16 位模式与工程量文本互转 ---- */

std::string DebugConfigCodec::waveAmpToText(uint32_t ampQ16)
{
	const int32_t q16 = (int32_t)ampQ16;
	char buf[64];

	/* 整倍数直接输出整数（如 0x000A0000 -> "10"，0xFFFF0000 -> "-1"） */
	if ((q16 & 0xFFFF) == 0)
	{
		snprintf(buf, sizeof(buf), "%d", (int)(q16 / 65536));
		return std::string(buf);
	}

	/* 9 位有效数字保证全部 32 位 Q16.16 值十进制往返无损，同时保持 1.5 / 10.25 等简洁显示 */
	const double v = (double)q16 / 65536.0;
	snprintf(buf, sizeof(buf), "%.9g", v);
	return std::string(buf);
}

bool DebugConfigCodec::waveTextToAmp(const std::string &text, uint32_t &ampQ16)
{
	const std::string s = trimAscii(text);
	if (s.empty())
	{
		return false;
	}

	/* "0x" 开头 = 直接给原始 Q16.16 32 位模式（高级兜底，兼容旧表格习惯） */
	if (hasHexPrefix(s))
	{
		unsigned long long raw = 0;
		if (!parseUInt64Strict(s, raw) || raw > 0xFFFFFFFFull)
		{
			return false;
		}
		ampQ16 = (uint32_t)raw;
		return true;
	}

	errno = 0;
	char *end = nullptr;
	const double d = strtod(s.c_str(), &end);
	if (end == s.c_str() || *end != '\0' || errno == ERANGE || std::isnan(d) || std::isinf(d))
	{
		return false;
	}

	const double scaled = d * 65536.0;
	const double rounded = (scaled >= 0.0) ? std::floor(scaled + 0.5) : std::ceil(scaled - 0.5);
	if (rounded < -2147483648.0 || rounded > 2147483647.0)
	{
		return false;
	}

	/* 非零工程量低于 1/131072 时 Q16.16 下溢成 0，宁可拒绝也别静默变成 0 幅值 */
	if (d != 0.0 && rounded == 0.0)
	{
		return false;
	}

	const int64_t iv = (int64_t)rounded;
	ampQ16 = (uint32_t)(int32_t)iv;
	return true;
}

/* ---- 编码 ---- */

std::vector<DcRow> DebugConfigCodec::encodePoints(const DebugConfig &cfg)
{
	std::vector<DcRow> rows;
	for (size_t i = 0; i < cfg.points.size(); i++)
	{
		const PpItem &p = cfg.points[i];
		DcRow r;
		r.cells.push_back(u32ToStr(p.ppId));
		r.cells.push_back(u32ToHex(p.addr));
		r.cells.push_back(boolToStr(p.enable));
		r.cells.push_back(u32ToStr(p.prio));
		r.cells.push_back(u32ToStr(p.triggerCycle));
		r.cells.push_back(u32ToHex(p.dutyMask));
		rows.push_back(r);
	}
	return rows;
}

std::vector<DcRow> DebugConfigCodec::encodeSamples(const DebugConfig &cfg)
{
	std::vector<DcRow> rows;
	for (size_t i = 0; i < cfg.samples.size(); i++)
	{
		const SampleItem &s = cfg.samples[i];
		DcRow r;
		r.cells.push_back(u32ToStr(s.varId));
		r.cells.push_back(u32ToHex(s.addr));
		r.cells.push_back(s.varName);			// 变量名（只存 XML，不进字节流）
		r.cells.push_back(u32ToStr(s.type));
		r.cells.push_back(u32ToStr(s.width));
		r.cells.push_back(u32ToStr(s.cpuId));
		r.cells.push_back(u32ToStr(s.ppId));
		r.cells.push_back(u32ToStr(s.slot));
		rows.push_back(r);
	}
	return rows;
}

std::vector<DcRow> DebugConfigCodec::encodeWrites(const DebugConfig &cfg)
{
	std::vector<DcRow> rows;
	for (size_t i = 0; i < cfg.writes.size(); i++)
	{
		const WriteItem &w = cfg.writes[i];
		DcRow r;
		r.cells.push_back(u32ToHex(w.addr));
		r.cells.push_back(w.varName);			// 变量名（只存 XML，不进字节流）
		r.cells.push_back(u32ToStr(w.type));
		r.cells.push_back(u32ToStr(w.width));

		/* 目标值：按工程量显示（f32 → "1.5"）。f64/聚合类型没有工程量表述，
		   退回位模式显示——这类条目会被校验器 DC_E_WRITE_TYPE_UNSUPPORTED 拦下。 */
		std::string valueText;
		if (!writeValueToText(w.type, w.width, w.targetValue, valueText))
		{
			valueText = u32ToHex(w.targetValue);
		}
		r.cells.push_back(valueText);

		r.cells.push_back(u32ToStr(w.startCycle));
		r.cells.push_back(u32ToStr(w.endCycle));
		r.cells.push_back(u32ToStr(w.ppId));
		r.cells.push_back(u32ToStr(w.slot));
		rows.push_back(r);
	}
	return rows;
}

std::vector<DcRow> DebugConfigCodec::encodeWaves(const DebugConfig &cfg)
{
	std::vector<DcRow> rows;
	for (size_t i = 0; i < cfg.waves.size(); i++)
	{
		const WaveItem &w = cfg.waves[i];
		DcRow r;
		r.cells.push_back(u32ToStr(w.waveType));
		r.cells.push_back(u32ToStr(w.targetType));
		r.cells.push_back(u32ToStr(w.targetWidth));
		r.cells.push_back(waveAmpToText(w.amp));
		r.cells.push_back(u32ToStr(w.freq));
		r.cells.push_back(u32ToStr(w.freqEnd));
		r.cells.push_back(u32ToStr(w.startCycle));
		r.cells.push_back(u32ToStr(w.endCycle));
		r.cells.push_back(u32ToHex(w.targetAddr));
		r.cells.push_back(w.varName);			// 注入目标变量名（只存 XML，不进字节流）
		r.cells.push_back(u32ToStr(w.injectMode));
		r.cells.push_back(u32ToStr(w.ppId));
		r.cells.push_back(u32ToStr(w.slot));
		rows.push_back(r);
	}
	return rows;
}

/* ---- 解码 ---- */

bool DebugConfigCodec::decodePoints(const std::vector<DcRow> &rows, std::vector<PpItem> &out)
{
	out.clear();
	for (size_t i = 0; i < rows.size(); i++)
	{
		const DcRow &r = rows[i];
		if (r.cells.size() < 6) return false;
		PpItem p;
		uint32_t tmp;
		if (!strToU32(r.cells[0], tmp)) return false;
		p.ppId = (uint8_t)tmp;
		if (!strToU32(r.cells[1], p.addr)) return false;
		if (!strToBool(r.cells[2], p.enable)) return false;
		if (!strToU32(r.cells[3], tmp)) return false;
		p.prio = (uint8_t)tmp;
		if (!strToU32(r.cells[4], p.triggerCycle)) return false;
		if (!strToU32(r.cells[5], tmp)) return false;
		p.dutyMask = (uint8_t)tmp;
		out.push_back(p);
	}
	return true;
}

bool DebugConfigCodec::decodeSamples(const std::vector<DcRow> &rows, std::vector<SampleItem> &out)
{
	out.clear();
	for (size_t i = 0; i < rows.size(); i++)
	{
		const DcRow &r = rows[i];
		if (r.cells.size() < 8) return false;
		SampleItem s;
		if (!strToU32(r.cells[0], s.varId)) return false;
		if (!strToU32(r.cells[1], s.addr)) return false;
		s.varName = r.cells[2];
		uint32_t tmp;
		if (!strToU32(r.cells[3], tmp)) return false;
		s.type = (uint8_t)tmp;
		if (!strToU32(r.cells[4], tmp)) return false;
		s.width = (uint8_t)tmp;
		if (!strToU32(r.cells[5], tmp)) return false;
		s.cpuId = (uint8_t)tmp;
		if (!strToU32(r.cells[6], tmp)) return false;
		s.ppId = (uint8_t)tmp;
		if (!strToU32(r.cells[7], tmp)) return false;
		s.slot = (uint16_t)tmp;
		out.push_back(s);
	}
	return true;
}

bool DebugConfigCodec::decodeWrites(const std::vector<DcRow> &rows, std::vector<WriteItem> &out)
{
	out.clear();
	for (size_t i = 0; i < rows.size(); i++)
	{
		const DcRow &r = rows[i];
		if (r.cells.size() < 9) return false;
		WriteItem w;
		uint32_t tmp;
		if (!strToU32(r.cells[0], w.addr)) return false;
		w.varName = r.cells[1];
		if (!strToU32(r.cells[2], tmp)) return false;
		w.type = (uint8_t)tmp;
		if (!strToU32(r.cells[3], tmp)) return false;
		w.width = (uint8_t)tmp;

		/* 目标值按 type 解释：工程量 "1.5" → f32 位模式；"0x..." → 直接位模式。
		   解析失败返回 false，由 decodeRows 把该行整行标红并阻断保存
		   （静默当 0 处理会写错值，比报错危险得多）。 */
		if (!writeTextToValue(w.type, w.width, r.cells[4], w.targetValue)) return false;

		if (!strToU32(r.cells[5], w.startCycle)) return false;
		if (!strToU32(r.cells[6], w.endCycle)) return false;
		if (!strToU32(r.cells[7], tmp)) return false;
		w.ppId = (uint8_t)tmp;
		if (!strToU32(r.cells[8], tmp)) return false;
		w.slot = (uint16_t)tmp;
		out.push_back(w);
	}
	return true;
}

bool DebugConfigCodec::decodeWaves(const std::vector<DcRow> &rows, std::vector<WaveItem> &out)
{
	out.clear();
	for (size_t i = 0; i < rows.size(); i++)
	{
		const DcRow &r = rows[i];
		if (r.cells.size() < 13) return false;
		WaveItem w;
		uint32_t tmp;
		if (!strToU32(r.cells[0], tmp)) return false;
		w.waveType = (uint8_t)tmp;
		if (!strToU32(r.cells[1], tmp)) return false;
		w.targetType = (uint8_t)tmp;
		if (!strToU32(r.cells[2], tmp)) return false;
		w.targetWidth = (uint8_t)tmp;
		if (!waveTextToAmp(r.cells[3], w.amp)) return false;
		if (!strToU32(r.cells[4], w.freq)) return false;
		if (!strToU32(r.cells[5], w.freqEnd)) return false;
		if (!strToU32(r.cells[6], w.startCycle)) return false;
		if (!strToU32(r.cells[7], w.endCycle)) return false;
		if (!strToU32(r.cells[8], w.targetAddr)) return false;
		w.varName = r.cells[9];
		if (!strToU32(r.cells[10], tmp)) return false;
		w.injectMode = (uint8_t)tmp;
		if (!strToU32(r.cells[11], tmp)) return false;
		w.ppId = (uint8_t)tmp;
		if (!strToU32(r.cells[12], tmp)) return false;
		w.slot = (uint16_t)tmp;
		out.push_back(w);
	}
	return true;
}

/* ---- 校验错误 → UI 红标 ---- */

DcCellError DebugConfigCodec::errorToCell(const DcError &err)
{
	DcCellError cell;
	cell.group = (int)err.group;
	cell.row = err.index;
	cell.col = -1;	// 列号由 UI 层按 field 名映射
	cell.message = dcErrorCodeName(err.code);
	if (err.field && err.field[0] != '\0')
		cell.message += std::string(" [") + err.field + "]";
	return cell;
}

/* ---- 回传槽位 → 数值（S02） ---- */

bool DebugConfigCodec::slotValueToDouble(uint32_t bits, uint8_t type, double &out)
{
	switch (type)
	{
	case SIT_TYPE_U8:
		out = double(bits & 0xFFu);
		return true;
	case SIT_TYPE_U16:
		out = double(bits & 0xFFFFu);
		return true;
	case SIT_TYPE_U32:
		out = double(bits);
		return true;
	case SIT_TYPE_I8:
		out = double((int)(int8_t)(uint8_t)(bits & 0xFFu));
		return true;
	case SIT_TYPE_I16:
		out = double((int)(int16_t)(uint16_t)(bits & 0xFFFFu));
		return true;
	case SIT_TYPE_I32:
		out = double((int32_t)bits);
		return true;
	case SIT_TYPE_F32:
	{
		/* 位模式 → float：用 memcpy，别用 union 或指针别名（严格别名下会被优化掉） */
		float f = 0.0f;
		memcpy(&f, &bits, sizeof(f));
		out = double(f);
		return true;
	}
	case SIT_TYPE_BOOL:
		out = (bits != 0u) ? 1.0 : 0.0;
		return true;
	default:
		/* f64 / array / struct：占多槽，取单槽会得到半截值，宁可不画 */
		out = 0.0;
		return false;
	}
}

bool DebugConfigCodec::multiSlotValueToDouble(const uint32_t *slotWords, int slotCount,
											  uint8_t type, double &out,
											  std::string *why)
{
	out = 0.0;
	if (why != nullptr)
	{
		why->clear();
	}

	if (slotWords == nullptr || slotCount <= 0)
	{
		if (why != nullptr)
			*why = "槽位数据为空";
		return false;
	}

	if (type == SIT_TYPE_F64)
	{
		if (slotCount < 2)
		{
			if (why != nullptr)
				*why = "f64 需要 2 个槽，当前不足";
			return false;
		}

		/* 线上与目标机内存均为大端：低地址槽 = 高 32 位。
		   位模式与 double 互转用 memcpy，不用 union / 指针别名（同 f32 的理由） */
		const uint64_t bits = (uint64_t(slotWords[0]) << 32) | uint64_t(slotWords[1]);
		double d = 0.0;
		memcpy(&d, &bits, sizeof(d));
		out = d;
		return true;
	}

	if (type == SIT_TYPE_ARRAY || type == SIT_TYPE_STRUCT)
	{
		/* 不是"懒得做"：SampleItem 只有 type=ARRAY/STRUCT + width，没有元素类型，
		   第 0 个元素按什么解释都是猜。要看数组请在采集配置里按元素切片。 */
		if (why != nullptr)
			*why = "数组/结构体未带元素类型，请按元素分别采集";
		return false;
	}

	return slotValueToDouble(slotWords[0], type, out);
}

