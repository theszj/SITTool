#include "TsProtocol.h"

#include "../../shared/proto/proto_def.h"
#include "../../shared/proto/crc16.h"

#include <string.h>

namespace ts
{

/* ------------------------------------------------------------------
 * 与 proto_def.h 对齐（改协议常量时，这里先炸，避免静默错位）
 * ------------------------------------------------------------------ */
static_assert(SIT_CMD_FRAME_FIXED == kCmdFrameFixed, "cmd frame fixed size mismatch");
static_assert(SIT_CFG_ACK_LEN == kCfgAckLen, "CfgAck length mismatch");
static_assert(SIT_DBG_STATUS_LEN == kDbgStatusLen, "DebugStatus length mismatch");
static_assert(SIT_FRAG_PAYLOAD_MAX + 16 == kCmdFrameMaxFragPayload, "0x12 frag payload mismatch");
static_assert(SIT_TX_PAYLOAD_MAX == kTxFrameMaxPayload, "TxFrame payload mismatch");
static_assert(SIT_TX_SLOTS_PER_PKT == kTxSlotsPerPkt, "TxFrame slots mismatch");
static_assert(sizeof(sit_frag_header_t) == kFragHeaderLen, "FragHeader length mismatch");

/* ------------------------------------------------------------------
 * 内部工具
 * ------------------------------------------------------------------ */

/* 负载逐字节异或；命令帧的 4 B 校验字段里只放 0..255 */
static uint32_t xorChecksum(const uint8_t *p, size_t n)
{
	uint32_t v = 0;
	for (size_t i = 0; i < n; ++i)
	{
		v ^= (uint32_t)p[i];
	}
	return v;
}

/* 命令类型字段：宽度由 proto_def.h 的开关决定，默认 1 字节 */
static void writeCmdField(uint8_t *p, uint16_t v)
{
#if SIT_W_CMD_TYPE == 1
	p[0] = (uint8_t)(v & 0xFFu);
#else
	writeBE16(p, v);
#endif
}

static uint16_t readCmdField(const uint8_t *p)
{
#if SIT_W_CMD_TYPE == 1
	return (uint16_t)p[0];
#else
	return readBE16(p);
#endif
}

/* 目标 CPU 号字段：同上 */
static void writeCpuField(uint8_t *p, uint16_t v)
{
#if SIT_W_CPU_ID == 1
	p[0] = (uint8_t)(v & 0xFFu);
#else
	writeBE16(p, v);
#endif
}

static uint16_t readCpuField(const uint8_t *p)
{
#if SIT_W_CPU_ID == 1
	return (uint16_t)p[0];
#else
	return readBE16(p);
#endif
}

/* ------------------------------------------------------------------
 * 命令帧
 * ------------------------------------------------------------------ */

ParseResult parseCmdFrame(const uint8_t *data, size_t len, CmdFrame &out)
{
	if (data == NULL || len < (size_t)SIT_CMD_FRAME_FIXED)
	{
		return ParseTooShort;
	}

	const uint16_t head = readBE16(data + SIT_OFF_HEAD);
	if (head != (uint16_t)SIT_HEAD_CMD_REQ && head != (uint16_t)SIT_HEAD_CMD_ACK)
	{
		return ParseBadHead;
	}

	const uint32_t frameLen = readBE32(data + SIT_OFF_LEN);
	if (frameLen != (uint32_t)len || frameLen < (uint32_t)SIT_CMD_FRAME_FIXED)
	{
		return ParseBadLength;
	}

	const size_t payloadLen = (size_t)frameLen - (size_t)SIT_CMD_FRAME_FIXED;
	if (payloadLen > (size_t)kCmdFrameMaxFragPayload)
	{
		return ParseBadPayload;
	}

	if (readBE16(data + frameLen - 2) != (uint16_t)SIT_TAIL_CMD)
	{
		return ParseBadTail;
	}

	const uint32_t checksum = readBE32(data + SIT_OFF_PAYLOAD + payloadLen);
	if (checksum != xorChecksum(data + SIT_OFF_PAYLOAD, payloadLen))
	{
		return ParseBadChecksum;
	}

	out.head = head;
	out.frameLen = frameLen;
	out.cmd = readCmdField(data + SIT_OFF_CMD);
	out.cpuId = readCpuField(data + SIT_OFF_CPU);
	out.pktNo = readBE32(data + SIT_OFF_PKT_NO);
	out.pktTotal = readBE32(data + SIT_OFF_PKT_TOTAL);
	out.addr = readBE32(data + SIT_OFF_ADDR);
	out.payload = data + SIT_OFF_PAYLOAD;
	out.payloadLen = (uint16_t)payloadLen;
	out.checksum = checksum;
	return ParseOk;
}

size_t buildCmdFrameEx(uint8_t *out, size_t cap, uint16_t head,
					   uint16_t cmd, uint16_t cpuId,
					   uint32_t pktNo, uint32_t pktTotal, uint32_t addr,
					   const uint8_t *payload, size_t payloadLen)
{
	if (out == NULL)
	{
		return 0;
	}
	if (payloadLen > (size_t)kCmdFrameMaxFragPayload)
	{
		return 0;
	}
	if (payloadLen > 0 && payload == NULL)
	{
		return 0;
	}

	const size_t total = (size_t)SIT_CMD_FRAME_FIXED + payloadLen;
	if (cap < total)
	{
		return 0;
	}

	writeBE16(out + SIT_OFF_HEAD, head);
	writeBE32(out + SIT_OFF_LEN, (uint32_t)total);
	writeCmdField(out + SIT_OFF_CMD, cmd);
	writeCpuField(out + SIT_OFF_CPU, cpuId);
	writeBE32(out + SIT_OFF_PKT_NO, pktNo);
	writeBE32(out + SIT_OFF_PKT_TOTAL, pktTotal);
	writeBE32(out + SIT_OFF_ADDR, addr);

	if (payloadLen > 0)
	{
		memcpy(out + SIT_OFF_PAYLOAD, payload, payloadLen);	/* 字节缓冲，不是结构体 */
	}

	writeBE32(out + SIT_OFF_PAYLOAD + payloadLen,
			  xorChecksum(out + SIT_OFF_PAYLOAD, payloadLen));
	writeBE16(out + total - 2, (uint16_t)SIT_TAIL_CMD);
	return total;
}

size_t buildCmdFrame(uint8_t *out, size_t cap, uint16_t cmd, uint16_t cpuId,
					 uint32_t pktNo, uint32_t pktTotal, uint32_t addr,
					 const uint8_t *payload, size_t payloadLen)
{
	return buildCmdFrameEx(out, cap, (uint16_t)SIT_HEAD_CMD_ACK,
						   cmd, cpuId, pktNo, pktTotal, addr, payload, payloadLen);
}

/* ------------------------------------------------------------------
 * CfgAck
 * ------------------------------------------------------------------ */

size_t buildCfgAck(uint8_t *out, size_t cap, uint8_t cpuId, uint8_t result,
				   uint16_t fragIdx, uint32_t seq)
{
	uint8_t payload[kCfgAckLen];
	writeBE16(payload + 0, (uint16_t)SIT_CFG_ACK_MAGIC);
	payload[2] = cpuId;
	payload[3] = result;
	writeBE16(payload + 4, fragIdx);
	writeBE32(payload + 6, seq);
	writeBE16(payload + 10, 0);		/* crc 字段当前不用，固定 0（与上位机一致） */

	return buildCmdFrame(out, cap, (uint16_t)SIT_CMD_CFG_ACK, (uint16_t)cpuId,
						 0, 0, 0, payload, sizeof(payload));
}

ParseResult parseCfgAck(const uint8_t *data, size_t len, CfgAck &out)
{
	if (data == NULL || len < (size_t)kCfgAckLen)
	{
		return ParseTooShort;
	}
	if (readBE16(data + 0) != (uint16_t)SIT_CFG_ACK_MAGIC)
	{
		return ParseBadMagic;
	}

	out.cpuId = data[2];
	out.result = data[3];
	out.fragIdx = readBE16(data + 4);
	out.seq = readBE32(data + 6);
	out.crc = readBE16(data + 10);
	return ParseOk;
}

/* ------------------------------------------------------------------
 * DebugStatus
 * ------------------------------------------------------------------ */

size_t buildDbgStatus(uint8_t *out, size_t cap, const DbgStatus &st)
{
	if (out == NULL || cap < (size_t)kDbgStatusLen)
	{
		return 0;
	}

	writeBE16(out + 0, (uint16_t)SIT_DBG_STATUS_MAGIC);
	out[2] = (uint8_t)SIT_DBG_STATUS_VER;
	out[3] = st.cpuId;
	out[4] = st.state;
	out[5] = st.flags;
	out[6] = st.goState;
	out[7] = st.bpUsed;
	out[8] = st.bpLimit;
	writeBE16(out + 9, st.unregMask);
	writeBE16(out + 11, st.missMask);
	writeBE32(out + 13, st.bootSeq);
	writeBE32(out + 17, st.configSeq);
	writeBE32(out + 21, st.cycleCounter);
	writeBE16(out + 25, st.txDrop);
	writeBE16(out + 27, crc16_ccitt(out, 27));	/* CRC 覆盖前 27 B */
	return (size_t)kDbgStatusLen;
}

ParseResult parseDbgStatus(const uint8_t *data, size_t len, DbgStatus &out)
{
	if (data == NULL || len < (size_t)kDbgStatusLen)
	{
		return ParseTooShort;
	}
	if (readBE16(data + 0) != (uint16_t)SIT_DBG_STATUS_MAGIC)
	{
		return ParseBadMagic;
	}
	if (data[2] != (uint8_t)SIT_DBG_STATUS_VER)
	{
		return ParseBadVersion;
	}
	if (len != (size_t)kDbgStatusLen)
	{
		return ParseBadLength;
	}
	if (readBE16(data + 27) != crc16_ccitt(data, 27))
	{
		return ParseBadCrc;
	}

	out.ver = data[2];
	out.cpuId = data[3];
	out.state = data[4];
	out.flags = data[5];
	out.goState = data[6];
	out.bpUsed = data[7];
	out.bpLimit = data[8];
	out.unregMask = readBE16(data + 9);
	out.missMask = readBE16(data + 11);
	out.bootSeq = readBE32(data + 13);
	out.configSeq = readBE32(data + 17);
	out.cycleCounter = readBE32(data + 21);
	out.txDrop = readBE16(data + 25);
	return ParseOk;
}

/* ------------------------------------------------------------------
 * TxFrame
 * ------------------------------------------------------------------ */

size_t buildTxFrame(uint8_t *out, size_t cap, uint16_t pktSeq, uint8_t groupId,
					uint8_t flags, const uint32_t *slots, uint8_t slotCount)
{
	if (out == NULL || slotCount > (uint8_t)kTxSlotsPerPkt)
	{
		return 0;
	}
	if (slotCount > 0 && slots == NULL)
	{
		return 0;
	}

	const size_t payloadLen = (size_t)slotCount * 4u;
	const size_t total = (size_t)kTxFrameHeaderLen + payloadLen + 2u;
	if (cap < total)
	{
		return 0;
	}

	writeBE16(out + 0, (uint16_t)SIT_HEAD_TX_FRAME);
	writeBE16(out + 2, pktSeq);
	out[4] = groupId;
	out[5] = flags;

	for (uint8_t i = 0; i < slotCount; ++i)
	{
		writeBE32(out + kTxFrameHeaderLen + (size_t)i * 4u, slots[i]);
	}

	writeBE16(out + kTxFrameHeaderLen + payloadLen,
			  (uint16_t)xorChecksum(out + kTxFrameHeaderLen, payloadLen));
	return total;
}

ParseResult parseTxFrame(const uint8_t *data, size_t len, TxFrame &out)
{
	if (data == NULL || len < (size_t)kTxFrameHeaderLen + 2u)
	{
		return ParseTooShort;
	}

	const uint16_t head = readBE16(data + 0);
	if (head != (uint16_t)SIT_HEAD_TX_FRAME)
	{
		return ParseBadHead;
	}

	const size_t payloadLen = len - (size_t)kTxFrameHeaderLen - 2u;
	if (payloadLen > (size_t)kTxFrameMaxPayload)
	{
		return ParseBadPayload;
	}

	const uint16_t checksum = readBE16(data + len - 2);
	if (checksum != (uint16_t)xorChecksum(data + kTxFrameHeaderLen, payloadLen))
	{
		return ParseBadChecksum;
	}

	out.head = head;
	out.pktSeq = readBE16(data + 2);
	out.groupId = data[4];
	out.flags = data[5];
	out.payload = data + kTxFrameHeaderLen;
	out.payloadLen = (uint16_t)payloadLen;
	out.checksum = checksum;
	return ParseOk;
}

/* ------------------------------------------------------------------
 * FragHeader
 * ------------------------------------------------------------------ */

ParseResult parseFragHeader(const uint8_t *data, size_t len, FragHeader &out)
{
	if (data == NULL || len < (size_t)kFragHeaderLen)
	{
		return ParseTooShort;
	}
	if (readBE16(data + 0) != (uint16_t)SIT_FRAG_MAGIC)
	{
		return ParseBadMagic;
	}

	out.magic = readBE16(data + 0);
	out.totalLen = readBE32(data + 2);
	out.fragIdx = readBE16(data + 6);
	out.fragCnt = readBE16(data + 8);
	out.fragOff = readBE32(data + 10);
	out.fragCrc = readBE16(data + 14);
	return ParseOk;
}

} /* namespace ts */
