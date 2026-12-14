#include "TsSelfTest.h"
#include "TsProtocol.h"

#include "../../shared/proto/proto_def.h"

#include <stdio.h>
#include <string.h>

namespace ts
{

namespace
{

int g_total = 0;
int g_failed = 0;
bool g_verbose = true;

void check(bool ok, const char *name)
{
	++g_total;
	if (!ok)
	{
		++g_failed;
	}
	if (g_verbose || !ok)
	{
		printf("[%s] %s\n", ok ? " OK " : "FAIL", name);
	}
}

/* 把 "44 aa 00 ..." 解析成字节；忽略空格/换行，其它非十六进制字符也跳过 */
size_t hexToBytes(const char *hex, uint8_t *out, size_t cap)
{
	size_t n = 0;
	int hi = -1;
	for (const char *p = hex; *p != '\0'; ++p)
	{
		const char c = *p;
		int v = -1;
		if (c >= '0' && c <= '9')      v = c - '0';
		else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
		else continue;

		if (hi < 0)
		{
			hi = v;
		}
		else
		{
			if (n < cap)
			{
				out[n++] = (uint8_t)((hi << 4) | v);
			}
			hi = -1;
		}
	}
	return n;
}

bool equalsHex(const uint8_t *data, size_t len, const char *hex)
{
	uint8_t ref[128];
	const size_t n = hexToBytes(hex, ref, sizeof(ref));
	if (n != len)
	{
		return false;
	}
	return memcmp(data, ref, len) == 0;
}

} /* namespace */

int runProtocolSelfTest(bool verbose)
{
	g_total = 0;
	g_failed = 0;
	g_verbose = verbose;

	/* ------------------------------------------------------------------
	 * 参考帧：由 docs/上位机实施记录/tools/fake_target.py --dryrun 生成，
	 * 与上位机 ConfigInfo/ConfigTxAdapter/TxFrameReceiver 同口径。
	 * 注意：以下 hex 按 SIT_PROTO_FIELD_WIDTH_1BYTE=1 生成；若切 2 字节，
	 *       必须重跑工具并更新这三组参考帧。
	 * ------------------------------------------------------------------ */
	const char *kRefCfgAck =
		"44 aa 00 00 00 26 13 00 00 00 00 00 00 00 00 00 00 00 00 00 "
		"4b 41 00 00 00 02 00 00 00 01 00 00 00 00 00 09 55 aa";

	const char *kRefTxFrame =
		"ff ff 00 01 00 01 00 00 00 05 00 00 09 aa "
		"00 01 00 07 00 01 00 08 00 01 00 09 00 01 00 0a "
		"00 01 00 0b 00 01 00 0c 00 01 00 0d 00 01 00 0e "
		"00 01 00 0f 00 01 00 10 00 01 00 11 00 01 00 12 00 b2";

	const char *kRefDbgFrame =
		"44 aa 00 00 00 37 14 02 00 00 00 00 00 00 00 01 00 00 00 00 "
		"44 53 01 02 02 01 01 05 08 00 00 00 00 00 00 00 11 00 01 a2 b3 "
		"00 01 e2 40 00 03 ab 47 00 00 00 56 55 aa";

	/* ---- 1. 尺寸常量 ---- */
	check(kCmdFrameFixed == 26 && kCfgAckLen == 12 && kDbgStatusLen == 29 &&
		  kFragHeaderLen == 16 && kTxSlotsPerPkt == 14,
		  "sizes: frame=26, ack=12, status=29, frag=16, slots=14");

	/* ---- 2. CfgAck 组帧与参考帧逐字节一致 ---- */
	uint8_t buf[2048];
	size_t n = buildCfgAck(buf, sizeof(buf), 0, 0, 2, 1);
	check(n == 38, "CfgAck frame length = 38");
	check(equalsHex(buf, n, kRefCfgAck), "CfgAck bytes == fake_target.py dryrun");

	/* ---- 3. CfgAck 解析 ----
	   注意：负载起始是 SIT_OFF_PAYLOAD(20)，不是固定总开销 26；
	   26 是"整帧固定开销"（含 4B 校验 + 2B 帧尾）。 */
	{
		CfgAck ack;
		ParseResult pr = parseCfgAck(buf + SIT_OFF_PAYLOAD, n - SIT_CMD_FRAME_FIXED, ack);
		check(pr == ParseOk && ack.cpuId == 0 && ack.result == 0 &&
			  ack.fragIdx == 2 && ack.seq == 1,
			  "parseCfgAck: cpu=0 result=0 frag=2 seq=1");
	}

	/* ---- 4. 命令帧解析（CfgAck 回读） ---- */
	{
		CmdFrame f;
		ParseResult pr = parseCmdFrame(buf, n, f);
		check(pr == ParseOk && f.head == SIT_HEAD_CMD_ACK && f.cmd == SIT_CMD_CFG_ACK &&
			  f.cpuId == 0 && f.payloadLen == 12,
			  "parseCmdFrame: head=0x44AA cmd=0x13 cpu=0 payload=12");
	}

	/* ---- 5~9. 命令帧异常分级 ---- */
	{
		CmdFrame f;
		uint8_t bad[128];

		memcpy(bad, buf, n);
		bad[SIT_OFF_PAYLOAD] ^= 0xFF;
		check(parseCmdFrame(bad, n, f) == ParseBadChecksum, "corrupt payload -> ParseBadChecksum");

		memcpy(bad, buf, n);
		bad[n - 1] ^= 0xFF;
		check(parseCmdFrame(bad, n, f) == ParseBadTail, "corrupt tail -> ParseBadTail");

		check(parseCmdFrame(buf, 20, f) == ParseTooShort, "truncated -> ParseTooShort");

		memcpy(bad, buf, n);
		bad[0] = 0x12;
		bad[1] = 0x34;
		check(parseCmdFrame(bad, n, f) == ParseBadHead, "wrong head -> ParseBadHead");

		memcpy(bad, buf, n);
		bad[3] ^= 0x01;
		check(parseCmdFrame(bad, n, f) == ParseBadLength, "wrong length -> ParseBadLength");
	}

	/* ---- 10~13. TxFrame 组帧、解析、异常 ---- */
	{
		uint32_t slots[kTxSlotsPerPkt];
		slots[0] = 5;
		slots[1] = 0x09AA;
		for (int i = 2; i < kTxSlotsPerPkt; ++i)
		{
			slots[i] = 0x00010000u + (uint32_t)(5 + i);
		}

		uint8_t tx[kTxFrameMaxLen];
		const size_t tn = buildTxFrame(tx, sizeof(tx), 1, 0, 0x01, slots, kTxSlotsPerPkt);
		check(tn == 64, "TxFrame length = 64");
		check(equalsHex(tx, tn, kRefTxFrame), "TxFrame bytes == fake_target.py dryrun");

		TxFrame f;
		ParseResult pr = parseTxFrame(tx, tn, f);
		check(pr == ParseOk && f.head == SIT_HEAD_TX_FRAME && f.pktSeq == 1 &&
			  f.groupId == 0 && f.flags == 0x01 && f.payloadLen == 56,
			  "parseTxFrame: seq=1 group=0 flags=1 payload=56");

		check(pr == ParseOk && readBE32(f.payload + 0) == 5 &&
			  readBE32(f.payload + 4) == 0x09AA &&
			  readBE32(f.payload + 52) == 0x00010012,
			  "parseTxFrame: slot0=5 slot1=0x09AA slot13=0x00010012");

		tx[tn - 1] ^= 0xFF;
		check(parseTxFrame(tx, tn, f) == ParseBadChecksum, "TxFrame corrupt checksum -> ParseBadChecksum");
	}

	/* ---- 14~20. DebugStatus 组帧、解析、异常 ---- */
	{
		DbgStatus st;
		st.ver = 1;
		st.cpuId = 2;
		st.state = SIT_DBG_STATE_RUN;
		st.flags = SIT_DBG_FLAG_CONFIG_VALID;
		st.goState = 1;
		st.bpUsed = 5;
		st.bpLimit = 8;
		st.unregMask = 0;
		st.missMask = 0;
		st.bootSeq = 17;
		st.configSeq = 0x0001A2B3u;
		st.cycleCounter = 123456;
		st.txDrop = 3;

		uint8_t payload[kDbgStatusLen];
		check(buildDbgStatus(payload, sizeof(payload), st) == 29, "buildDbgStatus length = 29");

		uint8_t frame[64];
		const size_t fn2 = buildCmdFrameEx(frame, sizeof(frame), SIT_HEAD_CMD_ACK,
										   SIT_CMD_DEBUG_STATUS, 2, 0, 1, 0,
										   payload, sizeof(payload));
		check(fn2 == 55, "0x14 frame length = 55");
		check(equalsHex(frame, fn2, kRefDbgFrame), "0x14 frame bytes == fake_target.py dryrun");

		DbgStatus out;
		check(parseDbgStatus(payload, sizeof(payload), out) == ParseOk &&
			  out.bootSeq == 17, "parseDbgStatus: bootSeq = 17");
		check(out.configSeq == 0x0001A2B3u, "parseDbgStatus: configSeq = 0x0001A2B3");
		check(out.cycleCounter == 123456 && out.txDrop == 3,
			  "parseDbgStatus: cycle=123456 txDrop=3");

		uint8_t bad[kDbgStatusLen];
		memcpy(bad, payload, sizeof(bad));
		bad[27] ^= 0xFF;
		check(parseDbgStatus(bad, sizeof(bad), out) == ParseBadCrc, "status corrupt CRC -> ParseBadCrc");

		memcpy(bad, payload, sizeof(bad));
		bad[0] ^= 0xFF;
		check(parseDbgStatus(bad, sizeof(bad), out) == ParseBadMagic, "status wrong magic -> ParseBadMagic");

		memcpy(bad, payload, sizeof(bad));
		bad[2] = 2;
		check(parseDbgStatus(bad, sizeof(bad), out) == ParseBadVersion, "status wrong version -> ParseBadVersion");
	}

	/* ---- 21~22. FragHeader ---- */
	{
		uint8_t h[kFragHeaderLen];
		writeBE16(h + 0, SIT_FRAG_MAGIC);
		writeBE32(h + 2, 1000);
		writeBE16(h + 6, 2);
		writeBE16(h + 8, 5);
		writeBE32(h + 10, 2800);
		writeBE16(h + 14, 0x1234);

		FragHeader fh;
		check(parseFragHeader(h, sizeof(h), fh) == ParseOk &&
			  fh.magic == SIT_FRAG_MAGIC && fh.totalLen == 1000 &&
			  fh.fragIdx == 2 && fh.fragCnt == 5 &&
			  fh.fragOff == 2800 && fh.fragCrc == 0x1234,
			  "parseFragHeader: total=1000 idx=2 cnt=5 off=2800 crc=0x1234");

		h[0] ^= 0xFF;
		check(parseFragHeader(h, sizeof(h), fh) == ParseBadMagic, "FragHeader wrong magic -> ParseBadMagic");
	}

	/* ---- 23. 0x12 最大分片：1416 B 负载必须能组能解（坑，见 00 号文 §2.4） ---- */
	{
		uint8_t big[kCmdFrameMaxFragPayload];
		for (size_t i = 0; i < sizeof(big); ++i)
		{
			big[i] = (uint8_t)(i & 0xFF);
		}

		uint8_t frame[1600];
		const size_t fn3 = buildCmdFrameEx(frame, sizeof(frame), SIT_HEAD_CMD_REQ,
										   SIT_CMD_CFG_DOWNLOAD, 3, 0, 1, 0,
										   big, sizeof(big));
		check(fn3 == 1442, "0x12 max fragment frame length = 1442");

		CmdFrame f;
		check(parseCmdFrame(frame, fn3, f) == ParseOk &&
			  f.head == SIT_HEAD_CMD_REQ && f.cmd == SIT_CMD_CFG_DOWNLOAD &&
			  f.cpuId == 3 && f.payloadLen == 1416,
			  "0x12 max fragment: payload 1416 accepted (not 1400-limited)");
	}

	/* ---- 24~25. 入参边界 ---- */
	{
		uint8_t small[37];
		check(buildCfgAck(small, sizeof(small), 0, 0, 0, 0) == 0,
			  "buildCfgAck cap=37 -> 0 (needs 38)");

		uint32_t slots[kTxSlotsPerPkt + 1];
		for (int i = 0; i < kTxSlotsPerPkt + 1; ++i) slots[i] = 0;
		uint8_t tx[kTxFrameMaxLen + 8];
		check(buildTxFrame(tx, sizeof(tx), 0, 0, 0, slots, kTxSlotsPerPkt + 1) == 0,
			  "buildTxFrame slotCount=15 -> 0 (max 14)");
	}

	printf("\nTS02 protocol selftest: %d/%d passed, %d failed\n",
		   g_total - g_failed, g_total, g_failed);
	return g_failed;
}

} /* namespace ts */
