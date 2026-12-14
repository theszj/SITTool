/*
 * ts12_test.cpp —— TS12 状态帧 0x14 与状态机离线验证（g++ 真编译真跑）
 *
 * 覆盖 00 号文 §7 TS12 的判据：
 *   A flags 组合（CONFIG_VALID / DEGRADED / SAFE_MODE / NVM_ERR / GO_ACTIVE）且不出现矛盾组合
 *   B state 优先级 SAFE_MODE > DEGRADED > RUN > READY
 *   C 持续漏命中：连续 8 拍缺同一位 → 降级（单向）、missMask 只报一次
 *   D 29 B 状态帧 → 55 B 命令帧：字段往返一致，configSeq 报 active
 *   E CRC 覆盖前 27 B：改一字节即解析失败
 *   F 状态机串联：RUN → 漏点降级 → DEGRADED（flags/state/unregMask 同步）
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts12_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts12_test.cpp" \
 *     UMSim_Convert/TargetSim/TsStatus.cpp \
 *     UMSim_Convert/TargetSim/TsProtocol.cpp \
 *     shared/proto/crc16.c \
 *     -IUMSim_Convert/TargetSim -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "TsStatus.h"
#include "TsProtocol.h"
#include "TsTypes.h"

#include "../../../shared/proto/proto_def.h"

using namespace ts;

static int g_fail = 0;
static int g_total = 0;

static void check(const char *name, bool ok, const std::string &detail = "")
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s%s\n", ok ? "PASS" : "FAIL", name,
		   detail.empty() ? "" : ("  " + detail).c_str());
}

static std::string hex8(uint8_t v)
{
	char b[16];
	snprintf(b, sizeof(b), "0x%02X", v);
	return std::string(b);
}

static std::string hex16(uint16_t v)
{
	char b[16];
	snprintf(b, sizeof(b), "0x%04X", v);
	return std::string(b);
}

int main()
{
	/* ==============================================================
	 * A flags 组合
	 * ============================================================== */
	{
		const uint8_t runFlags = statusFlags(true, 0, true, true);
		check("A1 已加载+无未登记+GO → 0x41",
			  runFlags == (kFlagConfigValid | kFlagGoActive), hex8(runFlags));

		const uint8_t degFlags = statusFlags(true, 0x0008, true, true);
		check("A2 有未登记点 → 加 DEGRADED", degFlags == 0x43, hex8(degFlags));

		const uint8_t readyFlags = statusFlags(true, 0, false, true);
		check("A3 未放行 → 只有 CONFIG_VALID", readyFlags == 0x01, hex8(readyFlags));

		const uint8_t safeFlags = statusFlags(false, 0, false, true);
		check("A4 未加载 → SAFE_MODE，且不带 CONFIG_VALID/GO",
			  safeFlags == kFlagSafeMode, hex8(safeFlags));

		const uint8_t nvmFlags = statusFlags(true, 0, false, false);
		check("A5 NVM 不可用 → 加 NVM_ERR", nvmFlags == 0x09, hex8(nvmFlags));

		check("A6 矛盾组合检查（SAFE_MODE 与 CONFIG_VALID 互斥）",
			  (statusFlags(false, 0xFFFF, true, true) & kFlagConfigValid) == 0);
		check("A7 SAFE_MODE 时不带 GO_ACTIVE",
			  (statusFlags(false, 0, true, true) & kFlagGoActive) == 0);
	}

	/* ==============================================================
	 * B state 优先级
	 * ============================================================== */
	{
		check("B1 未加载 → SAFE_MODE", statusState(false, 0, true) == kStateSafeMode);
		check("B2 有未登记 → DEGRADED", statusState(true, 0x0002, true) == kStateDegraded);
		check("B3 已放行 → RUN", statusState(true, 0, true) == kStateRun);
		check("B4 未放行 → READY", statusState(true, 0, false) == kStateReady);
	}

	/* ==============================================================
	 * C 持续漏命中
	 * ============================================================== */
	{
		MissWatch mw;
		mw.configure(0x000A, 8);			/* pp1、pp3 */

		uint16_t miss = 0;
		uint16_t newly = 0;

		mw.onPointHit(1);
		mw.endCycle(miss, newly);
		check("C1 漏 pp3 只报一位", miss == 0x0008 && newly == 0, hex16(miss));
		check("C2 计数 +1", mw.missCount(3) == 1);

		mw.onPointHit(1);
		mw.onPointHit(3);
		mw.endCycle(miss, newly);
		check("C3 命中后清零", miss == 0 && mw.missCount(3) == 0);

		/* 连续 7 拍只漏 pp3：不降级 */
		for (int i = 0; i < 7; ++i)
		{
			mw.onPointHit(1);
			mw.endCycle(miss, newly);
		}
		check("C4 7 拍未达阈值不降级",
			  newly == 0 && (mw.expectedMask() & 0x0008) != 0 && mw.missCount(3) == 7,
			  "cnt=" + std::to_string((int)mw.missCount(3)));

		/* 第 8 拍：达到阈值，降级 */
		mw.onPointHit(1);
		mw.endCycle(miss, newly);
		check("C5 第 8 拍降级", newly == 0x0008, hex16(newly));
		check("C6 降级后移出 expected", (mw.expectedMask() & 0x0008) == 0);
		check("C7 本拍 missMask 仍含该点", (miss & 0x0008) != 0);

		/* 下一拍起不再报该点 */
		mw.onPointHit(1);
		mw.endCycle(miss, newly);
		check("C8 降级后不再计漏", miss == 0 && newly == 0);

		/* 阈值可配：3 拍 */
		MissWatch mw2;
		mw2.configure(0x0002, 3);
		uint16_t n2 = 0;
		for (int i = 0; i < 3; ++i)
		{
			mw2.endCycle(miss, n2);
		}
		check("C9 阈值 3 生效", n2 == 0x0002, hex16(n2));

		/* 复位计数但保留已降级 */
		mw.resetCounters();
		mw.onPointHit(1);
		mw.endCycle(miss, newly);
		check("C10 resetCounters 不恢复已降级点",
			  (mw.expectedMask() & 0x0008) == 0 && miss == 0);
	}

	/* ==============================================================
	 * D 29 B 状态帧 → 55 B 命令帧
	 * ============================================================== */
	{
		DbgStatus st;
		memset(&st, 0, sizeof(st));
		st.cpuId = 2;
		st.state = (uint8_t)kStateRun;
		st.flags = (uint8_t)(kFlagConfigValid | kFlagGoActive);
		st.goState = (uint8_t)SIT_DBG_GO_MANUAL;
		st.bpUsed = 2;
		st.bpLimit = 8;
		st.unregMask = 0x0004;
		st.missMask = 0x0008;
		st.bootSeq = 3;
		st.configSeq = 201;			/* 必须报 active，不是 pending 202 */
		st.cycleCounter = 1234;
		st.txDrop = 7;

		uint8_t payload[kDbgStatusLen];
		const size_t plen = buildDbgStatus(payload, sizeof(payload), st);
		check("D1 状态负载 29 B", plen == 29u, std::to_string(plen));

		DbgStatus rt;
		const ParseResult pr = parseDbgStatus(payload, plen, rt);
		check("D2 负载往返解析", pr == ParseOk);
		check("D3 字段一致",
			  rt.cpuId == 2 && rt.state == (uint8_t)kStateRun
			  && rt.flags == st.flags && rt.goState == st.goState
			  && rt.bpUsed == 2 && rt.bpLimit == 8
			  && rt.unregMask == 0x0004 && rt.missMask == 0x0008
			  && rt.bootSeq == 3 && rt.configSeq == 201
			  && rt.cycleCounter == 1234 && rt.txDrop == 7);

		uint8_t frame[64];
		const size_t flen = buildCmdFrame(frame, sizeof(frame),
										  (uint16_t)SIT_CMD_DEBUG_STATUS, 2,
										  0, 1, 0, payload, plen);
		check("D4 整帧 55 B", flen == 55u, std::to_string(flen));

		CmdFrame cf;
		const ParseResult pr2 = parseCmdFrame(frame, flen, cf);
		check("D5 整帧解析", pr2 == ParseOk && cf.head == SIT_HEAD_CMD_ACK
			  && cf.cmd == SIT_CMD_DEBUG_STATUS && cf.cpuId == 2
			  && cf.payloadLen == 29);

		/* 负载里的 configSeq 偏移 17、CRC 在 27 */
		const uint32_t seqInPayload = ((uint32_t)payload[17] << 24)
			| ((uint32_t)payload[18] << 16)
			| ((uint32_t)payload[19] << 8)
			| (uint32_t)payload[20];
		check("D6 线上 configSeq 位置正确", seqInPayload == 201u,
			  std::to_string(seqInPayload));
	}

	/* ==============================================================
	 * E CRC 覆盖前 27 B
	 * ============================================================== */
	{
		DbgStatus st;
		memset(&st, 0, sizeof(st));
		st.cpuId = 0;
		st.state = (uint8_t)kStateReady;
		st.flags = (uint8_t)kFlagConfigValid;
		st.bpLimit = 8;

		uint8_t payload[kDbgStatusLen];
		buildDbgStatus(payload, sizeof(payload), st);

		DbgStatus rt;
		check("E1 原始负载可解析", parseDbgStatus(payload, sizeof(payload), rt) == ParseOk);

		payload[4] = (uint8_t)(payload[4] ^ 0xFFu);		/* state 字节 */
		check("E2 改一字节 → CRC 失败",
			  parseDbgStatus(payload, sizeof(payload), rt) == ParseBadCrc);

		/* 长度不符 → BadLength（不猜） */
		payload[4] = (uint8_t)(payload[4] ^ 0xFFu);
		check("E3 长度 28 → TooShort（不猜）",
			  parseDbgStatus(payload, 28, rt) == ParseTooShort);
	}

	/* ==============================================================
	 * F 状态机串联：RUN → 漏点降级 → DEGRADED
	 * ============================================================== */
	{
		bool loaded = true;
		uint16_t unreg = 0;
		bool go = true;
		bool nvm = true;

		check("F1 初始 RUN", statusState(loaded, unreg, go) == kStateRun
			  && statusFlags(loaded, unreg, go, nvm) == 0x41);

		MissWatch mw;
		mw.configure(0x0006, 8);			/* pp1、pp2 */

		uint16_t miss = 0;
		uint16_t newly = 0;
		for (int i = 0; i < 8; ++i)
		{
			mw.onPointHit(1);				/* pp2 一直不命中 */
			mw.endCycle(miss, newly);
			unreg = (uint16_t)(unreg | newly);
		}

		check("F2 降级后 unregMask=0x0004", unreg == 0x0004, hex16(unreg));
		check("F3 状态转 DEGRADED", statusState(loaded, unreg, go) == kStateDegraded);
		check("F4 flags 带 DEGRADED", statusFlags(loaded, unreg, go, nvm) == 0x43);

		DbgStatus st;
		memset(&st, 0, sizeof(st));
		st.state = statusState(loaded, unreg, go);
		st.flags = statusFlags(loaded, unreg, go, nvm);
		st.unregMask = unreg;
		st.missMask = 0;
		st.bpUsed = 1;
		st.bpLimit = 8;

		uint8_t payload[kDbgStatusLen];
		buildDbgStatus(payload, sizeof(payload), st);
		DbgStatus rt;
		parseDbgStatus(payload, sizeof(payload), rt);
		check("F5 帧里能看到降级与断点计数",
			  rt.state == (uint8_t)kStateDegraded && (rt.flags & kFlagDegraded) != 0
			  && rt.unregMask == 0x0004 && rt.bpUsed == 1 && rt.bpLimit == 8);
	}

	printf("\nTS12 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
