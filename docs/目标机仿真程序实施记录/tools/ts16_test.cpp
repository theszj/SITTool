/*
 * ts16_test.cpp —— 故障开关、配置损坏、NVM 半写、bpLimit 重登记（g++ 真编译真跑）
 *
 * 覆盖 00 §7 TS16 中可在纯逻辑层验证的部分：
 *   A FaultSwitches：默认值 / reset / apply / clamp
 *   B corruptCfg：crc→result 1 + BlockBadCrc；ver→result 2 + BlockBadVersion；
 *                len→result 1 + BlockBadLength；关闭时正常提交；成功后不重复损坏
 *   C nvmHalfWrite：只写一半、active 不动、另一槽被截断；关闭后新 seq 可正常提交
 *   D bpLimit：运行中 8→3→0→8 立即重登记；boot/config seq 不变；未加载只记值
 *   E 正常路径回归：无故障时提交成功、BlockCheck=Ok
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts16_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts16_test.cpp" \
 *     UMSim_Convert/TargetSim/TsFaults.cpp \
 *     UMSim_Convert/TargetSim/TsConfigRx.cpp \
 *     UMSim_Convert/TargetSim/TsRuntime.cpp \
 *     UMSim_Convert/TargetSim/TsNvm.cpp \
 *     UMSim_Convert/TargetSim/TsRuntimeConfig.cpp \
 *     UMSim_Convert/TargetSim/TsProtocol.cpp \
 *     shared/proto/crc16.c \
 *     -IUMSim_Convert/TargetSim -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "TsConfigRx.h"
#include "TsFaults.h"
#include "TsRuntime.h"
#include "TsRuntimeConfig.h"
#include "../../shared/proto/crc16.h"

using namespace ts;

static int g_total = 0;
static int g_fail = 0;

static void check(const char *name, bool ok, const std::string &detail = std::string())
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name,
		   detail.empty() ? "" : "  ", detail.c_str());
}

static std::string num(long long v)
{
	return std::to_string(v);
}

/* ------------------------------------------------------------------ */
/* 造配置块                                                           */
/* ------------------------------------------------------------------ */

struct PointDef
{
	uint8_t ppId;
	uint32_t addr;
	uint8_t enable;
	uint8_t prio;
	uint32_t trigger;
	uint8_t duty;
};

static void putU8(std::vector<uint8_t> &v, uint8_t x)
{
	v.push_back(x);
}

static void putU16(std::vector<uint8_t> &v, uint16_t x)
{
	v.push_back((uint8_t)(x >> 8));
	v.push_back((uint8_t)x);
}

static void putU32(std::vector<uint8_t> &v, uint32_t x)
{
	v.push_back((uint8_t)(x >> 24));
	v.push_back((uint8_t)(x >> 16));
	v.push_back((uint8_t)(x >> 8));
	v.push_back((uint8_t)x);
}

static std::vector<PointDef> makePoints(int n)
{
	std::vector<PointDef> pts;
	for (int i = 0; i < n; ++i)
	{
		PointDef p;
		p.ppId = (uint8_t)i;
		p.addr = 0x1000u + (uint32_t)i * 0x10u;
		p.enable = 1;
		p.prio = (uint8_t)(n - i);		/* 0 号优先级最高 */
		p.trigger = 0;
		p.duty = 0xFF;
		pts.push_back(p);
	}
	return pts;
}

static std::vector<uint8_t> makeBlob(uint32_t seq, const std::vector<PointDef> &pts)
{
	std::vector<uint8_t> pay;
	putU8(pay, (uint8_t)pts.size());
	for (size_t i = 0; i < pts.size(); ++i)
	{
		putU8(pay, pts[i].ppId);
		putU32(pay, pts[i].addr);
		putU8(pay, pts[i].enable);
		putU8(pay, pts[i].prio);
		putU32(pay, pts[i].trigger);
		putU8(pay, pts[i].duty);
	}
	putU16(pay, 0);		/* samples */
	putU16(pay, 0);		/* writes */
	putU16(pay, 0);		/* waves */
	putU8(pay, 1);		/* goMode = manual */
	putU32(pay, 0);		/* autoGoCycle */

	std::vector<uint8_t> v;
	putU32(v, 0x574B4331u);			/* SIT_CFG_MAGIC */
	putU16(v, 2);					/* SIT_CFG_VERSION */
	putU16(v, (uint16_t)pay.size());
	putU32(v, seq);
	v.insert(v.end(), pay.begin(), pay.end());
	putU16(v, crc16_ccitt(&v[0], v.size()));
	return v;
}

static std::vector<uint8_t> makeFrag(const std::vector<uint8_t> &blob, uint16_t idx, uint16_t cnt,
									 uint32_t off, uint32_t dataLen)
{
	std::vector<uint8_t> p;
	putU16(p, 0x4652);				/* SIT_FRAG_MAGIC */
	putU32(p, (uint32_t)blob.size());
	putU16(p, idx);
	putU16(p, cnt);
	putU32(p, off);
	putU16(p, crc16_ccitt(&blob[off], dataLen));
	p.insert(p.end(), blob.begin() + off, blob.begin() + off + dataLen);
	return p;
}

static int feedOne(ConfigRx &rx, const std::vector<uint8_t> &blob)
{
	const std::vector<uint8_t> f = makeFrag(blob, 0, 1, 0, (uint32_t)blob.size());
	CfgAckEvent ack;
	return rx.onFragment(&f[0], f.size(), &ack, 1);
}

static CfgAckEvent commitOnce(ConfigRx &rx)
{
	CfgAckEvent ack;
	rx.commit(&ack, 1);
	return ack;
}

static void cleanNvm(const char *dir)
{
	const char *files[5] = { "nvm_a.bin", "nvm_b.bin", "active.txt", "active.txt.tmp", "boot.seq" };
	for (int i = 0; i < 5; ++i)
	{
		const std::string p = std::string(dir) + "/" + files[i];
		remove(p.c_str());
	}
}

static long fileSize(const std::string &path)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (f == NULL)
	{
		return -1;
	}
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fclose(f);
	return n;
}

static std::vector<LocalPoint> makeLocalPoints(int n)
{
	std::vector<LocalPoint> lp;
	for (int i = 0; i < n; ++i)
	{
		lp.push_back(LocalPoint((uint8_t)i, 0x1000u + (uint32_t)i * 0x10u));
	}
	return lp;
}

int main()
{
	const char *kDir = "ts16_nvm";
	const char *kDirBp = "ts16_nvm_bp";

	/* ---------------- A FaultSwitches ---------------- */
	{
		FaultSwitches f;
		check("A1 默认 drop/stop/corrupt", f.dropRate.load() == 0
			  && f.stopTxAfterSec.load() == 0 && f.corruptCfg.load() == 0);
		check("A2 默认 bpLimit=8", f.bpLimit.load() == 8);
		check("A3 默认 miss/half/noAck/wrongSeq/delay", f.missPp.load() == 0
			  && !f.nvmHalfWrite.load() && f.noAck.load() == 0
			  && !f.wrongSeq.load() && f.ackDelayMs.load() == 0);

		f.reset(4);
		check("A4 reset(4) 只改 bpLimit", f.bpLimit.load() == 4 && f.dropRate.load() == 0);

		f.apply(120, -3, 9, 99, 0x15u, true, 17, true, -5);
		check("A5 apply 钳位：drop=100/stop=0/corrupt=0/bp=16",
			  f.dropRate.load() == 100 && f.stopTxAfterSec.load() == 0
			  && f.corruptCfg.load() == 0 && f.bpLimit.load() == 16);
		check("A6 apply：miss/half/wrongSeq", f.missPp.load() == 0x15u
			  && f.nvmHalfWrite.load() && f.wrongSeq.load());
		check("A7 apply：非法 noAck/delay 归 0", f.noAck.load() == 0 && f.ackDelayMs.load() == 0);

		f.apply(20, 3, 1, 8, 0, false, -1, false, 50);
		check("A8 apply：noAck 全部 = -1", f.noAck.load() == -1 && f.ackDelayMs.load() == 50);
	}

	/* ---------------- B corruptCfg ---------------- */
	{
		const std::vector<PointDef> pts = makePoints(1);
		const std::vector<uint8_t> blob = makeBlob(11, pts);

		cleanNvm(kDir);
		ConfigRx rx;
		std::string err;
		check("B0 NVM 打开", rx.open(kDir, err), err);

		feedOne(rx, blob);
		rx.setCorruptMode((int)FaultCorruptCrc);
		CfgAckEvent a = commitOnce(rx);
		check("B1 crc 模式：result=1", a.result == 1, num(a.result));
		check("B2 crc 模式：BlockBadCrc", rx.lastBlockCheck() == (uint8_t)BlockBadCrc,
			  num(rx.lastBlockCheck()));
		check("B3 corruptCount=1", rx.corruptCount() == 1);
		check("B4 crc 失败不落盘", rx.nvmActiveSeq() == 0);

		rx.setCorruptMode((int)FaultCorruptVer);
		feedOne(rx, blob);
		a = commitOnce(rx);
		check("B5 ver 模式：result=2", a.result == 2, num(a.result));
		check("B6 ver 模式：BlockBadVersion", rx.lastBlockCheck() == (uint8_t)BlockBadVersion,
			  num(rx.lastBlockCheck()));

		rx.setCorruptMode((int)FaultCorruptLen);
		feedOne(rx, blob);
		a = commitOnce(rx);
		check("B7 len 模式：result=1（协议无 LEN 码）", a.result == 1, num(a.result));
		check("B8 len 模式：BlockBadLength", rx.lastBlockCheck() == (uint8_t)BlockBadLength,
			  num(rx.lastBlockCheck()));

		rx.setCorruptMode((int)FaultCorruptOff);
		feedOne(rx, blob);
		a = commitOnce(rx);
		check("B9 关闭后正常提交", a.result == 0 && rx.nvmActiveSeq() == 11, num(a.result));

		const uint32_t c1 = rx.corruptCount();
		a = commitOnce(rx);		/* 已提交：重发缓存 ack，不再损坏 */
		check("B10 成功后重复 commit 不重复损坏", a.result == 0 && rx.corruptCount() == c1);
	}

	/* ---------------- C nvmHalfWrite ---------------- */
	{
		const std::vector<PointDef> pts = makePoints(5);
		cleanNvm(kDir);

		ConfigRx rx;
		std::string err;
		rx.open(kDir, err);

		const std::vector<uint8_t> blob1 = makeBlob(100, pts);
		feedOne(rx, blob1);
		CfgAckEvent a = commitOnce(rx);
		check("C1 首次正常提交", a.result == 0 && rx.nvmActiveSeq() == 100, num(a.result));
		check("C2 active 槽为 a", rx.nvmActiveSlot() == 'a');

		rx.setHalfWrite(true);
		const std::vector<uint8_t> blob2 = makeBlob(101, pts);
		feedOne(rx, blob2);
		a = commitOnce(rx);
		check("C3 半写：result=3（NVM_WRITE）", a.result == 3, num(a.result));
		check("C4 半写：active 仍为旧 seq", rx.nvmActiveSeq() == 100, num(rx.nvmActiveSeq()));
		check("C5 halfWriteCount=1", rx.halfWriteCount() == 1);

		const std::string other = std::string(kDir) + "/nvm_b.bin";
		const long sz = fileSize(other);
		check("C6 另一槽被截断（0 < size < 整包）",
			  sz > 0 && sz < (long)blob2.size(), num(sz) + " / " + num((long)blob2.size()));

		rx.setHalfWrite(false);
		const std::vector<uint8_t> blob3 = makeBlob(102, pts);	/* 新 seq = 新一次下发 */
		feedOne(rx, blob3);
		a = commitOnce(rx);
		check("C7 关闭半写后新 seq 正常提交", a.result == 0 && rx.nvmActiveSeq() == 102,
			  num(a.result) + " seq=" + num(rx.nvmActiveSeq()));
	}

	/* ---------------- D bpLimit 重登记 ---------------- */
	{
		const std::vector<PointDef> pts = makePoints(5);
		const std::vector<LocalPoint> lp = makeLocalPoints(5);
		cleanNvm(kDirBp);

		ConfigRx rx;
		std::string err;
		rx.open(kDirBp, err);
		feedOne(rx, makeBlob(200, pts));
		CfgAckEvent a = commitOnce(rx);
		check("D0 配置提交成功", a.result == 0, num(a.result));

		Runtime rt;
		std::string perr;
		const bool ok = rt.powerOn(rx.nvm(), 0, 8, lp, perr);
		check("D1 上电加载 5 点、全部登记", ok && rt.loaded()
			  && rt.bpUsed() == 5 && rt.unregMask() == 0,
			  "bpUsed=" + num(rt.bpUsed()) + " unreg=" + num(rt.unregMask()));

		const uint32_t boot = rt.bootSeq();
		const uint32_t active = rt.activeSeq();

		const bool set3 = rt.setBpLimit(3, lp);
		check("D2 setBpLimit(3) 立即生效", set3 && rt.bpUsed() == 3,
			  "bpUsed=" + num(rt.bpUsed()));
		check("D3 被截断的是 pp3/pp4", rt.unregMask() == 0x18u,
			  "unreg=" + num(rt.unregMask()));
		check("D4 boot/config seq 不变", rt.bootSeq() == boot && rt.activeSeq() == active);

		const bool set0 = rt.setBpLimit(0, lp);
		check("D5 setBpLimit(0) 全部不登记",
			  set0 && rt.bpUsed() == 0 && rt.unregMask() == 0x1Fu,
			  "unreg=" + num(rt.unregMask()));

		const bool set8 = rt.setBpLimit(8, lp);
		check("D6 setBpLimit(8) 恢复 5 点",
			  set8 && rt.bpUsed() == 5 && rt.unregMask() == 0,
			  "bpUsed=" + num(rt.bpUsed()));

		Runtime rt2;
		check("D7 未加载时只记值", !rt2.setBpLimit(4, lp) && rt2.bpLimit() == 4);
	}

	/* ---------------- E 正常路径 ---------------- */
	{
		const std::vector<PointDef> pts = makePoints(2);
		cleanNvm(kDir);
		ConfigRx rx;
		std::string err;
		rx.open(kDir, err);
		feedOne(rx, makeBlob(300, pts));
		CfgAckEvent a = commitOnce(rx);
		check("E1 无故障：result=0 / BlockOk / seq=300",
			  a.result == 0 && rx.lastBlockCheck() == (uint8_t)BlockOk && rx.nvmActiveSeq() == 300);
		check("E2 无故障：corrupt/half 计数为 0",
			  rx.corruptCount() == 0 && rx.halfWriteCount() == 0);
	}

	printf("\nTS16 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return g_fail == 0 ? 0 : 1;
}
