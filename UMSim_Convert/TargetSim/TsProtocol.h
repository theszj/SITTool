#ifndef TS_PROTOCOL_H
#define TS_PROTOCOL_H

/*
 * TsProtocol.h —— 目标机仿真程序的帧编解码（纯 C++，无 Qt）
 *
 * 约束：
 *  1) 本文件**不 include proto_def.h / crc16.h**：它会被带 Q_OBJECT 的
 *     TsInstance.h 包含，而本工程的 moc 命令行没有 ..\shared\proto 的
 *     include 路径（04 号文 D3）。协议常量只在 TsProtocol.cpp 里引用，
 *     并用 static_assert 与 proto_def.h 对齐。
 *  2) 线上统一大端；所有读写走 TsTypes.h 的 helper，**禁止 memcpy 结构体**。
 *  3) 本层只做「字节 <-> 结构」的转换，不做状态机、不碰 socket。
 *
 * 帧格式出处：
 *   · 命令帧：ConfigInfo.cpp:515-661；proto_def.h §3（固定开销 26 B）
 *   · CfgAck：proto_def.h §11（12 B）
 *   · DebugStatus：proto_def.h §12（29 B）
 *   · TxFrame：proto_def.h §5（6 + N*4 + 2）
 *   · FragHeader：proto_def.h §6（16 B）
 */

#include <stdint.h>
#include <stddef.h>

#include "TsTypes.h"

namespace ts
{

/* ------------------------------------------------------------------
 * 尺寸常量（与 proto_def.h 同值；TsProtocol.cpp 里有 static_assert 兜底）
 * ------------------------------------------------------------------ */
enum
{
	kCmdFrameFixed = 26,			/* 1 字节命令/CPU 的默认总开销；
									   切 2 字节时 TsProtocol.cpp 的 static_assert 会先报错，
									   提醒同步改这里与自检参考帧 */
	kCmdFrameMaxPayload = 1400,		/* 普通命令帧负载上限 */
	kCmdFrameMaxFragPayload = 1416,	/* 0x12 分片：16 B FragHeader + 1400 B 数据（坑，见 00 号文 §2.4） */

	kCfgAckLen = 12,
	kDbgStatusLen = 29,
	kFragHeaderLen = 16,

	kTxFrameHeaderLen = 6,
	kTxFrameMaxPayload = 56,
	kTxSlotsPerPkt = 14,
	kTxFrameMaxLen = 64
};

/* ------------------------------------------------------------------
 * 命令帧视图（不拥有内存；payload 指向调用方缓冲）
 * ------------------------------------------------------------------ */
struct CmdFrame
{
	uint16_t head;			/* 0x33AA 请求 / 0x44AA 应答 */
	uint32_t frameLen;		/* 整帧字节数（含头尾） */
	uint16_t cmd;			/* 宽度由 SIT_W_CMD_TYPE 决定，默认 1 字节 */
	uint16_t cpuId;			/* 宽度由 SIT_W_CPU_ID 决定，默认 1 字节 */
	uint32_t pktNo;
	uint32_t pktTotal;
	uint32_t addr;
	const uint8_t *payload;
	uint16_t payloadLen;
	uint32_t checksum;		/* 负载逐字节异或（4 B 字段，值 0..255） */
};

/* ------------------------------------------------------------------
 * CfgAck（12 B，见 proto_def.h §11）
 *   magic(2) cpu(1) result(1) fragIdx(2) seq(4) crc(2)
 * ------------------------------------------------------------------ */
struct CfgAck
{
	uint8_t cpuId;
	uint8_t result;
	uint16_t fragIdx;
	uint32_t seq;
	uint16_t crc;
};

/* ------------------------------------------------------------------
 * DebugStatus（29 B，见 proto_def.h §12）
 * ------------------------------------------------------------------ */
struct DbgStatus
{
	uint8_t ver;
	uint8_t cpuId;
	uint8_t state;
	uint8_t flags;
	uint8_t goState;
	uint8_t bpUsed;
	uint8_t bpLimit;
	uint16_t unregMask;
	uint16_t missMask;
	uint32_t bootSeq;
	uint32_t configSeq;
	uint32_t cycleCounter;
	uint16_t txDrop;
};

/* ------------------------------------------------------------------
 * FragHeader（16 B，见 proto_def.h §6）
 * ------------------------------------------------------------------ */
struct FragHeader
{
	uint16_t magic;
	uint32_t totalLen;
	uint16_t fragIdx;
	uint16_t fragCnt;
	uint32_t fragOff;
	uint16_t fragCrc;
};

/* ------------------------------------------------------------------
 * TxFrame 视图（6 + N*4 + 2）
 * ------------------------------------------------------------------ */
struct TxFrame
{
	uint16_t head;
	uint16_t pktSeq;
	uint8_t groupId;
	uint8_t flags;
	const uint8_t *payload;
	uint16_t payloadLen;
	uint16_t checksum;
};

/* ------------------------------------------------------------------
 * 命令帧
 * ------------------------------------------------------------------ */

/* 解析。head 允许 0x33AA 或 0x44AA（自检要能回读应答帧）；
 * 业务侧应再判 head == 0x33AA 才执行。 */
ParseResult parseCmdFrame(const uint8_t *data, size_t len, CmdFrame &out);

/* 组应答帧（head=0x44AA）。返回帧字节数；0 = 入参非法/缓冲不足。 */
size_t buildCmdFrame(uint8_t *out, size_t cap, uint16_t cmd, uint16_t cpuId,
					 uint32_t pktNo, uint32_t pktTotal, uint32_t addr,
					 const uint8_t *payload, size_t payloadLen);

/* 组任意方向的命令帧（自检/请求用）。head 传 0x33AA 或 0x44AA。 */
size_t buildCmdFrameEx(uint8_t *out, size_t cap, uint16_t head,
					   uint16_t cmd, uint16_t cpuId,
					   uint32_t pktNo, uint32_t pktTotal, uint32_t addr,
					   const uint8_t *payload, size_t payloadLen);

/* ------------------------------------------------------------------
 * CfgAck / DebugStatus
 * ------------------------------------------------------------------ */

size_t buildCfgAck(uint8_t *out, size_t cap, uint8_t cpuId, uint8_t result,
				   uint16_t fragIdx, uint32_t seq);
ParseResult parseCfgAck(const uint8_t *data, size_t len, CfgAck &out);

size_t buildDbgStatus(uint8_t *out, size_t cap, const DbgStatus &st);
ParseResult parseDbgStatus(const uint8_t *data, size_t len, DbgStatus &out);

/* ------------------------------------------------------------------
 * TxFrame / FragHeader
 * ------------------------------------------------------------------ */

size_t buildTxFrame(uint8_t *out, size_t cap, uint16_t pktSeq, uint8_t groupId,
					uint8_t flags, const uint32_t *slots, uint8_t slotCount);
ParseResult parseTxFrame(const uint8_t *data, size_t len, TxFrame &out);

ParseResult parseFragHeader(const uint8_t *data, size_t len, FragHeader &out);

} /* namespace ts */

#endif /* TS_PROTOCOL_H */
