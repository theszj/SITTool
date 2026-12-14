/*
 * ts11_test.cpp —— TS11 回传组帧离线验证（g++ 真编译真跑，不依赖 Qt）
 *
 * 覆盖 00 号文 §7 TS11 的判据：
 *   A 组号 0..N-1 循环、包号递增、帧长随组内槽数变化
 *   B flags.bit7 = 生效配置 seq 最低位（奇=1/偶=0）
 *   C degraded → 0x02；槽位不足 → 0x01
 *   D 帧内槽值与 slotValue[] 一致（逐槽比对）
 *   E 校验和覆盖负载，改一个字节即解析失败
 *   F 包号回绕后组轮转仍连续
 *   G 无组表 → 不发帧
 *   H 缓冲不足 → 组帧失败、不推进包号
 *   I 串联：配置块 → 控制律 3 拍 → 采样槽位 → TxFrame，与内存一致
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts11_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts11_test.cpp" \
 *     UMSim_Convert/TargetSim/TsTxStream.cpp \
 *     UMSim_Convert/TargetSim/TsProtocol.cpp \
 *     UMSim_Convert/TargetSim/TsSampling.cpp \
 *     UMSim_Convert/TargetSim/TsWave.cpp \
 *     UMSim_Convert/TargetSim/TsWriteback.cpp \
 *     UMSim_Convert/TargetSim/TsControlLaw.cpp \
 *     UMSim_Convert/TargetSim/TsMemory.cpp \
 *     UMSim_Convert/TargetSim/TsRuntimeConfig.cpp \
 *     shared/proto/crc16.c \
 *     -IUMSim_Convert/TargetSim -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "TsTxStream.h"
#include "TsProtocol.h"
#include "TsSampling.h"
#include "TsWave.h"
#include "TsWriteback.h"
#include "TsControlLaw.h"
#include "TsMemory.h"
#include "TsTypes.h"

#include "../../../shared/proto/proto_def.h"
#include "../../../shared/proto/crc16.h"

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

static std::string hex32(uint32_t v)
{
	char b[32];
	snprintf(b, sizeof(b), "0x%08X", v);
	return std::string(b);
}

static RtSample mkSample(uint32_t addr, uint8_t type, uint8_t width,
						 uint8_t cpuId, uint8_t ppId, uint16_t slot)
{
	RtSample s;
	s.addr = addr;
	s.type = type;
	s.width = width;
	s.cpuId = cpuId;
	s.ppId = ppId;
	s.slot = slot;
	return s;
}

static void putU16(std::vector<uint8_t> &v, uint16_t x)
{
	uint8_t b[2];
	writeBE16(b, x);
	v.insert(v.end(), b, b + 2);
}

static void putU32(std::vector<uint8_t> &v, uint32_t x)
{
	uint8_t b[4];
	writeBE32(b, x);
	v.insert(v.end(), b, b + 4);
}

int main()
{
	/* 组表：slots 0/4/8/12/16/20/24/28 各 4 B → maxEnd=32 → 3 组（14/14/4） */
	std::vector<RtSample> samples;
	for (int i = 0; i < 8; ++i)
	{
		samples.push_back(mkSample(0x00401000u + (uint32_t)i * 4u,
								   (uint8_t)SIT_TYPE_U32, 4, 0, 1,
								   (uint16_t)(i * 4)));
	}
	const SlotPlan plan = buildSlotPlan(samples, 0);

	/* 槽位值：slot i = 0x1000 + i */
	uint32_t slots[32];
	for (uint32_t i = 0; i < 32; ++i)
	{
		slots[i] = 0x1000u + i;
	}

	/* ==============================================================
	 * A 组轮转 / 包号 / 帧长
	 * ============================================================== */
	{
		TxStream tx;
		tx.configure(plan, 1);			/* activeSeq 奇 → bit7=1 */

		uint8_t buf[kTxFrameMaxLen];
		const uint16_t expectGroup[7] = { 0, 1, 2, 0, 1, 2, 0 };
		const uint16_t expectSeq[7] = { 0, 1, 2, 3, 4, 5, 6 };
		const size_t expectLen[7] = { 64, 64, 12, 64, 64, 12, 64 };

		bool okGroups = true;
		bool okSeqs = true;
		bool okLens = true;
		bool okSlots = true;

		for (int i = 0; i < 7; ++i)
		{
			const size_t n = tx.nextFrame(buf, sizeof(buf), slots, 32, false);
			TxFrame f;
			if (n == 0 || parseTxFrame(buf, n, f) != ParseOk)
			{
				okGroups = false;
				break;
			}
			if (f.groupId != expectGroup[i]) okGroups = false;
			if (f.pktSeq != expectSeq[i]) okSeqs = false;
			if (n != expectLen[i]) okLens = false;

			const uint16_t cnt = (uint16_t)(f.payloadLen / 4u);
			for (uint16_t k = 0; k < cnt; ++k)
			{
				const uint32_t abs = (uint32_t)(i % 3 == 2 ? 28 : (i % 3) * 14) + k;
				if (readBE32(f.payload + k * 4u) != 0x1000u + abs)
				{
					okSlots = false;
				}
			}
		}

		check("A1 组号 0→1→2 循环", okGroups);
		check("A2 包号逐帧 +1", okSeqs);
		check("A3 帧长 = 6+4N+2（14 槽 64 B / 1 槽 12 B）", okLens);
		check("A4 帧内槽值 = slotValue[]", okSlots);
		check("A5 计数：7 帧", tx.stats().frames == 7);
	}

	/* ==============================================================
	 * B flags.bit7 = activeSeq 最低位
	 * ============================================================== */
	{
		uint8_t buf[kTxFrameMaxLen];
		TxStream odd;
		odd.configure(plan, 7);
		const size_t n1 = odd.nextFrame(buf, sizeof(buf), slots, 32, false);
		check("B1 奇数 seq → bit7=1", n1 > 0 && (buf[5] & SIT_TXF_CFG_SEQ_LSB) != 0,
			  hex32(buf[5]));

		TxStream even;
		even.configure(plan, 8);
		const size_t n2 = even.nextFrame(buf, sizeof(buf), slots, 32, false);
		check("B2 偶数 seq → bit7=0", n2 > 0 && (buf[5] & SIT_TXF_CFG_SEQ_LSB) == 0,
			  hex32(buf[5]));
	}

	/* ==============================================================
	 * C degraded / incomplete
	 * ============================================================== */
	{
		uint8_t buf[kTxFrameMaxLen];
		TxStream tx;
		tx.configure(plan, 2);

		tx.nextFrame(buf, sizeof(buf), slots, 32, true);
		check("C1 degraded → 0x02", (buf[5] & SIT_TXF_DEGRADED) != 0, hex32(buf[5]));
		check("C2 完整组不带 0x01", (buf[5] & SIT_TXF_INCOMPLETE) == 0);

		/* 只采到 10 槽：第 0 组覆盖 0..13 → 缺 4 槽 */
		TxStream tx2;
		tx2.configure(plan, 2);
		tx2.nextFrame(buf, sizeof(buf), slots, 10, false);
		check("C3 槽位不足 → 0x01", (buf[5] & SIT_TXF_INCOMPLETE) != 0, hex32(buf[5]));
		check("C4 incomplete 计数 +1", tx2.stats().incomplete == 1);
	}

	/* ==============================================================
	 * D 校验和：改一个负载字节即解析失败
	 * ============================================================== */
	{
		uint8_t buf[kTxFrameMaxLen];
		TxStream tx;
		tx.configure(plan, 1);
		const size_t n = tx.nextFrame(buf, sizeof(buf), slots, 32, false);

		TxFrame f;
		check("D1 原始帧可解析", parseTxFrame(buf, n, f) == ParseOk);

		buf[6] = (uint8_t)(buf[6] ^ 0xFFu);		/* 负载首字节 */
		check("D2 改负载后校验失败", parseTxFrame(buf, n, f) == ParseBadChecksum);
	}

	/* ==============================================================
	 * E 包号回绕：65536 帧后回到 0，组轮转仍连续
	 * ============================================================== */
	{
		TxStream tx;
		tx.configure(plan, 1);
		uint8_t buf[kTxFrameMaxLen];

		for (uint32_t i = 0; i < 65536u; ++i)
		{
			tx.nextFrame(buf, sizeof(buf), slots, 32, false);
		}
		check("E1 65536 帧后包号回 0", tx.pktSeq() == 0u,
			  std::to_string(tx.pktSeq()));

		const size_t n = tx.nextFrame(buf, sizeof(buf), slots, 32, false);
		TxFrame f;
		const bool ok = (n > 0) && (parseTxFrame(buf, n, f) == ParseOk)
			&& f.pktSeq == 0 && f.groupId == 0;
		check("E2 回绕后组号仍为 0", ok);
	}

	/* ==============================================================
	 * F 无组表 / 缓冲不足
	 * ============================================================== */
	{
		SlotPlan empty;
		TxStream tx;
		tx.configure(empty, 0);
		uint8_t buf[kTxFrameMaxLen];
		check("F1 无组表不发帧", tx.nextFrame(buf, sizeof(buf), slots, 32, false) == 0);
		check("F2 计 emptyGroup", tx.stats().emptyGroup == 1);

		TxStream tx2;
		tx2.configure(plan, 0);
		const size_t n = tx2.nextFrame(buf, 8, slots, 32, false);	/* 缓冲只有 8 B */
		check("F3 缓冲不足返回 0", n == 0 && tx2.stats().buildErr == 1);
		check("F4 组帧失败不推进包号", tx2.pktSeq() == 0);

		tx2.reset();
		check("F5 reset 后包号归零", tx2.pktSeq() == 0);
	}

	/* ==============================================================
	 * G 串联：配置块 → 控制律 → 采样 → TxFrame
	 * ============================================================== */
	{
		std::vector<SimVar> vars;
		{
			struct V { const char *n; uint32_t a; uint8_t t; uint8_t w; VarBehavior b; double init; double amp; double period; };
			const V vv[] = {
				{ "g_pitch_cmd",   0x00401000u, (uint8_t)SIT_TYPE_F32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_pitch_rate",  0x00401004u, (uint8_t)SIT_TYPE_I16,   2, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_gain_scale",  0x00401006u, (uint8_t)SIT_TYPE_U16,   2, VarConst,   1000.0, 0.0,   100.0 },
				{ "g_integral",    0x00401008u, (uint8_t)SIT_TYPE_F64,   8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_status_word", 0x00401010u, (uint8_t)SIT_TYPE_U32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_surface",     0x00401014u, (uint8_t)SIT_TYPE_ARRAY, 8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_counter",     0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, VarCounter, 0.0,    0.0,   100.0 },
				{ "g_sine",        0x00401020u, (uint8_t)SIT_TYPE_F32,   4, VarSine,    0.0,    10000.0, 200.0 }
			};
			for (size_t i = 0; i < sizeof(vv) / sizeof(vv[0]); ++i)
			{
				SimVar s;
				s.name = vv[i].n;
				s.addr = vv[i].a;
				s.type = vv[i].t;
				s.width = vv[i].w;
				s.behavior = vv[i].b;
				s.init = vv[i].init;
				s.amp = vv[i].amp;
				s.period = vv[i].period;
				vars.push_back(s);
			}
		}

		/* 配置块：5 点 + 6 条采集（与 TS08 相同槽位 0..7）+ 0 写回 + 0 注入 */
		std::vector<uint8_t> payload;
		payload.push_back(5);
		for (int i = 0; i < 5; ++i)
		{
			payload.push_back((uint8_t)i);
			putU32(payload, 0x00001000u + (uint32_t)i * 0x10u);
			payload.push_back(1);
			payload.push_back(4);
			putU32(payload, 0);
			payload.push_back(0);
		}
		putU16(payload, 7);
		struct S { uint32_t addr; uint8_t type; uint8_t width; uint8_t ppId; uint16_t slot; };
		const S ss[] = {
			{ 0x00401000u, (uint8_t)SIT_TYPE_F32,   4, 1, 0 },
			{ 0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, 1, 1 },
			{ 0x00401020u, (uint8_t)SIT_TYPE_F32,   4, 3, 2 },
			{ 0x00401008u, (uint8_t)SIT_TYPE_F64,   8, 3, 3 },
			{ 0x00401014u, (uint8_t)SIT_TYPE_I16,   2, 3, 5 },
			{ 0x00401016u, (uint8_t)SIT_TYPE_I16,   2, 3, 6 },
			{ 0x00401004u, (uint8_t)SIT_TYPE_I16,   2, 3, 7 }
		};
		for (size_t i = 0; i < sizeof(ss) / sizeof(ss[0]); ++i)
		{
			putU32(payload, (uint32_t)(i + 1));
			putU32(payload, ss[i].addr);
			payload.push_back(ss[i].type);
			payload.push_back(ss[i].width);
			payload.push_back(0);
			payload.push_back(ss[i].ppId);
			putU16(payload, ss[i].slot);
		}
		putU16(payload, 0);
		putU16(payload, 0);
		payload.push_back(0);
		putU32(payload, 0);

		std::vector<uint8_t> blob;
		putU32(blob, 0x574B4331u);
		putU16(blob, 2);
		putU16(blob, (uint16_t)payload.size());
		putU32(blob, 21);
		blob.insert(blob.end(), payload.begin(), payload.end());
		putU16(blob, crc16_ccitt(&blob[0], blob.size()));

		RuntimeConfig cfg;
		BlockCheck ck = BlockOk;
		const RtParse pr = parseBlock(&blob[0], blob.size(), cfg, &ck);
		check("G1 配置块解析通过", pr == RtParseOk && cfg.samples.size() == 7);

		Memory mem;
		ControlLaw law;
		std::string missing;
		check("G2 控制律桩绑定完整", law.init(mem, vars, missing), missing);

		Sampler sp;
		sp.configure(cfg.samples, 0, 0);

		struct HookCtx
		{
			Sampler *sp;
			Memory *mem;
		};
		HookCtx ctx;
		ctx.sp = &sp;
		ctx.mem = &mem;

		struct Thunk
		{
			static void call(void *p, uint8_t ppId, uint32_t)
			{
				HookCtx *c = static_cast<HookCtx *>(p);
				c->sp->collect(ppId, *c->mem);
			}
		};
		law.setPointHook(&Thunk::call, &ctx);

		{
			const float cmd = 100.0f;
			uint32_t bits = 0;
			memcpy(&bits, &cmd, 4);
			mem.writeU32(0x00401000u, bits);
		}

		for (uint32_t k = 0; k < 3; ++k)
		{
			law.step(k, mem, true);
		}

		const SlotPlan p2 = buildSlotPlan(cfg.samples, 0);
		TxStream tx;
		tx.configure(p2, 4);					/* 偶数 seq → bit7=0 */

		uint8_t buf[kTxFrameMaxLen];
		const size_t n = tx.nextFrame(buf, sizeof(buf), sp.slotValues(),
									  sp.slotCount(), false);
		TxFrame f;
		const bool parsed = (n > 0) && (parseTxFrame(buf, n, f) == ParseOk);

		check("G3 一帧 8 槽 = 40 B", parsed && n == 40u, "n=" + std::to_string(n));
		if (parsed)
		{
			bool same = true;
			for (uint16_t i = 0; i < 8; ++i)
			{
				if (readBE32(f.payload + i * 4u) != sp.slotAt(i))
				{
					same = false;
				}
			}
			check("G4 帧内 8 槽与采样槽位逐一相等", same);
			check("G5 槽 0 = g_pitch_cmd 位模式", readBE32(f.payload) == mem.readU32(0x00401000u),
				  hex32(readBE32(f.payload)));
			check("G6 槽 1 = g_counter（第 3 拍 = 3）", readBE32(f.payload + 4u) == 3u,
				  hex32(readBE32(f.payload + 4u)));
			check("G7 flags.bit7=0（seq=4）", (f.flags & SIT_TXF_CFG_SEQ_LSB) == 0);
			check("G8 组 0、包号 0", f.groupId == 0 && f.pktSeq == 0);
		}
		else
		{
			check("G4 帧内 8 槽与采样槽位逐一相等", false);
			check("G5 槽 0 = g_pitch_cmd 位模式", false);
			check("G6 槽 1 = g_counter（第 3 拍 = 3）", false);
			check("G7 flags.bit7=0（seq=4）", false);
			check("G8 组 0、包号 0", false);
		}
	}

	printf("\nTS11 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
