#ifndef TS_TYPES_H
#define TS_TYPES_H

/*
 * TsTypes.h —— 目标机仿真程序的基础类型与大端读写
 *
 * 约束：
 *  1) 本文件**不含 Qt、不含 proto_def.h**。它会被带 Q_OBJECT 的头包含，
 *     而本工程的 moc 命令行没有 ..\shared\proto 的 include 路径（04 号文 D3）。
 *     协议常量只在 .cpp 里引用。
 *  2) 线上与目标机内存模型统一大端；读写只走这里的 helper，
 *     **禁止 memcpy 结构体**（x86 小端会静默反字节序，U09 教训）。
 */

#include <stdint.h>
#include <stddef.h>

namespace ts
{

/* ------------------------------------------------------------------
 * 大端读
 * ------------------------------------------------------------------ */

inline uint8_t readU8(const uint8_t *p)
{
	return p[0];
}

inline uint16_t readBE16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

inline uint32_t readBE32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

inline uint64_t readBE64(const uint8_t *p)
{
	return ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) |
	       ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
	       ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) |
	       ((uint64_t)p[6] << 8)  |  (uint64_t)p[7];
}

/* ------------------------------------------------------------------
 * 大端写
 * ------------------------------------------------------------------ */

inline void writeU8(uint8_t *p, uint8_t v)
{
	p[0] = v;
}

inline void writeBE16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)((v >> 8) & 0xFFu);
	p[1] = (uint8_t)(v & 0xFFu);
}

inline void writeBE32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)((v >> 24) & 0xFFu);
	p[1] = (uint8_t)((v >> 16) & 0xFFu);
	p[2] = (uint8_t)((v >> 8) & 0xFFu);
	p[3] = (uint8_t)(v & 0xFFu);
}

inline void writeBE64(uint8_t *p, uint64_t v)
{
	p[0] = (uint8_t)((v >> 56) & 0xFFu);
	p[1] = (uint8_t)((v >> 48) & 0xFFu);
	p[2] = (uint8_t)((v >> 40) & 0xFFu);
	p[3] = (uint8_t)((v >> 32) & 0xFFu);
	p[4] = (uint8_t)((v >> 24) & 0xFFu);
	p[5] = (uint8_t)((v >> 16) & 0xFFu);
	p[6] = (uint8_t)((v >> 8) & 0xFFu);
	p[7] = (uint8_t)(v & 0xFFu);
}

/* ------------------------------------------------------------------
 * 解析结果：分级，不合并成 bool
 *   —— 帧头错/长度错/校验错/帧尾错必须能分开，否则现场只能看到"丢包"。
 * ------------------------------------------------------------------ */

enum ParseResult
{
	ParseOk = 0,
	ParseTooShort,		/* 不足最小帧长 */
	ParseBadHead,		/* 帧头不是期望值 */
	ParseBadLength,		/* 长度字段与实收字节数不符 */
	ParseBadChecksum,	/* 负载异或校验不符（命令帧） */
	ParseBadCrc,		/* CRC16 不符（配置块/分片/状态帧） */
	ParseBadTail,		/* 帧尾不是 0x55AA */
	ParseBadPayload,	/* 负载长度/内容越界 */
	ParseBadMagic,		/* magic 不符 */
	ParseBadVersion,	/* 版本不支持 */
	ParseBadRange		/* offset/len 越界（用减法判定的那些） */
};

inline const char *parseResultText(ParseResult r)
{
	switch (r)
	{
	case ParseOk:          return "ok";
	case ParseTooShort:    return "too_short";
	case ParseBadHead:     return "bad_head";
	case ParseBadLength:   return "bad_length";
	case ParseBadChecksum: return "bad_checksum";
	case ParseBadCrc:      return "bad_crc";
	case ParseBadTail:     return "bad_tail";
	case ParseBadPayload:  return "bad_payload";
	case ParseBadMagic:    return "bad_magic";
	case ParseBadVersion:  return "bad_version";
	case ParseBadRange:    return "bad_range";
	default:               return "unknown";
	}
}

/* ------------------------------------------------------------------
 * 通用返回
 * ------------------------------------------------------------------ */

enum Result
{
	Ok = 0,
	ErrParam,		/* 入参非法 */
	ErrRange,		/* 越界/装不下 */
	ErrState,		/* 状态机不允许 */
	ErrIo,			/* 文件/NVM 读写失败 */
	ErrUnsupported	/* 未实现或已停用 */
};

inline const char *resultText(Result r)
{
	switch (r)
	{
	case Ok:             return "ok";
	case ErrParam:       return "err_param";
	case ErrRange:       return "err_range";
	case ErrState:       return "err_state";
	case ErrIo:          return "err_io";
	case ErrUnsupported: return "err_unsupported";
	default:             return "unknown";
	}
}

} /* namespace ts */

#endif /* TS_TYPES_H */
