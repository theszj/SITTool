/*
 * ts15_test.cpp —— 虚拟 DI（位定义 / GSE 总门 / 边沿动作 / 写使能）离线验证（g++ 真编译真跑）
 *
 * 覆盖 00 §7 TS15 的判据中可在纯逻辑层验证的部分：
 *   A 映射与常量：设备数、信号数、通道号、名字（与 DiscreteMap.h 同源）
 *   B 初始电平：GSE=高、WR_EN=高、其余低
 *   C GSE 总门：低时三路动作全部 masked；写使能有效值随时间落；不补发
 *   D 三路动作：RESET→reset、ATT→stop、FAIL_RESET→fail_reset
 *   E 边沿语义：按住不重复、落下不动、重新拨动才再触发
 *   F 写使能：电平变化事件、GSE 与 WR_EN 的与关系
 *   G 非法入参：设备/信号越界不改状态
 *   H 整设备 setMask：处理顺序（GSE 先落定）、事件截断
 *   I 设备独立性：4 台互不影响；20 个通道号互不重复
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts15_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts15_test.cpp" \
 *     UMSim_Convert/TargetSim/TsDiscrete.cpp \
 *     -IUMSim_Convert/TargetSim
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "TsDiscrete.h"

using namespace ts;

static int g_total = 0;
static int g_fail = 0;

static void check(const char *name, bool ok, const char *detail = "")
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name,
		   detail[0] == 0 ? "" : "  ", detail);
}

static bool strEq(const char *a, const char *b)
{
	return a != NULL && b != NULL && strcmp(a, b) == 0;
}

/* 统计一串动作里某动作出现的次数（按住不重复的核心断言） */
static int countAction(const DiEvent *ev, int n, uint8_t action)
{
	int c = 0;
	for (int i = 0; i < n; ++i)
	{
		if (ev[i].action == action)
		{
			++c;
		}
	}
	return c;
}

int main()
{
	const uint8_t FCC1 = (uint8_t)DISC_FCC1;
	const uint8_t FCC2 = (uint8_t)DISC_FCC2;
	const uint8_t FCC3 = (uint8_t)DISC_FCC3;
	const uint8_t BFCC = (uint8_t)DISC_BFCC;
	const uint8_t GSE = (uint8_t)SIG_GSE;
	const uint8_t RST = (uint8_t)SIG_RESET;
	const uint8_t ATT = (uint8_t)SIG_ATT;
	const uint8_t FRST = (uint8_t)SIG_FAIL_RESET;
	const uint8_t WR = (uint8_t)SIG_FLASH_WR_EN;

	/* ---------------- A 映射与常量 ---------------- */
	check("A1 设备数 = 4（DISC_DEV_COUNT）", kDiDeviceCount == 4);
	check("A2 信号数 = 5（SIG_COUNT）", kDiSignalCount == 5);
	check("A3 FCC1.GSE 通道 0", DiscreteBank::channel(FCC1, GSE) == 0);
	check("A4 FCC1.WR_EN 通道 4", DiscreteBank::channel(FCC1, WR) == 4);
	check("A5 FCC2.ATT 通道 10", DiscreteBank::channel(FCC2, ATT) == 10);
	check("A6 FCC3.WR_EN 通道 20", DiscreteBank::channel(FCC3, WR) == 20);
	check("A7 BFCC.WR_EN 通道 28", DiscreteBank::channel(BFCC, WR) == 28);
	check("A8 最大通道不越 32 位", DiscreteBank::channel(BFCC, WR) < DISC_MAX_CH + 1);
	check("A9 设备名 FCC1/BFCC", strEq(DiscreteBank::deviceName(FCC1), "FCC1")
		  && strEq(DiscreteBank::deviceName(BFCC), "BFCC"));
	check("A10 信号名 GSE/WR_EN", strEq(DiscreteBank::signalName(GSE), "GSE")
		  && strEq(DiscreteBank::signalName(WR), "DIF_FLASH_WR_EN"));
	check("A11 动作名", strEq(DiscreteBank::actionName(DiActionReset), "reset")
		  && strEq(DiscreteBank::actionName(DiActionStop), "stop")
		  && strEq(DiscreteBank::actionName(DiActionFailReset), "fail_reset")
		  && strEq(DiscreteBank::actionName(DiActionFlashWrEnChanged), "flash_wr_en"));

	/* ---------------- B 初始电平 ---------------- */
	{
		DiscreteBank b;
		bool ok = true;
		for (uint8_t d = 0; d < (uint8_t)kDiDeviceCount; ++d)
		{
			ok = ok && b.gse(d) && b.writeEnabled(d);
			ok = ok && !b.level(d, RST) && !b.level(d, ATT) && !b.level(d, FRST);
			ok = ok && b.mask(d) == (uint8_t)0x11;	/* GSE(bit0) + WR_EN(bit4) */
		}
		check("B1 4 台初始：GSE=1 / WR_EN=1 / 其余=0", ok);
		check("B2 初始写使能有效", b.writeEnabled(FCC3));
		check("B3 初始 mask = 0x11", b.mask(FCC1) == 0x11);
	}

	/* ---------------- C GSE 总门 ---------------- */
	{
		DiscreteBank b;
		DiEvent e;

		b.setLevel(FCC1, GSE, false, &e);
		check("C1 GSE 落下产生写使能事件", e.action == DiActionFlashWrEnChanged && !e.effective);
		check("C2 GSE 低时写使能无效", !b.writeEnabled(FCC1));

		b.setLevel(FCC1, RST, true, &e);
		check("C3 GSE 低时 RESET 被屏蔽（无动作）", e.action == DiActionNone && e.masked);
		check("C4 被屏蔽的电平仍记录", b.level(FCC1, RST) && !b.effective(FCC1, RST));

		b.setLevel(FCC1, ATT, true, &e);
		check("C5 GSE 低时 ATT 被屏蔽", e.action == DiActionNone && e.masked);
		b.setLevel(FCC1, FRST, true, &e);
		check("C6 GSE 低时 FAIL_RESET 被屏蔽", e.action == DiActionNone && e.masked);

		b.setLevel(FCC1, GSE, true, &e);
		check("C7 GSE 恢复：写使能事件 effective=true",
			  e.action == DiActionFlashWrEnChanged && e.effective);
		check("C8 GSE 恢复不补发 RESET（仍高）", b.level(FCC1, RST));

		/* 证明"没有补发"：先落下（无动作），再重新拨起才产生复位 */
		b.setLevel(FCC1, RST, false, &e);
		check("C9 RESET 落下无动作", e.action == DiActionNone);
		b.setLevel(FCC1, RST, true, &e);
		check("C10 重新拨起 RESET 才触发", e.action == DiActionReset);
		check("C11 GSE 高时 RESET 有效电平为真", b.effective(FCC1, RST));
	}

	/* ---------------- D 三路动作 ---------------- */
	{
		DiscreteBank b;
		DiEvent e;

		b.setLevel(FCC2, RST, true, &e);
		check("D1 RESET → DiActionReset", e.action == DiActionReset && e.effective);
		b.setLevel(FCC2, RST, false, &e);
		b.setLevel(FCC2, ATT, true, &e);
		check("D2 ATT → DiActionStop", e.action == DiActionStop);
		b.setLevel(FCC2, ATT, false, &e);
		b.setLevel(FCC2, FRST, true, &e);
		check("D3 FAIL_RESET → DiActionFailReset", e.action == DiActionFailReset);
		b.setLevel(FCC2, FRST, false, &e);
		check("D4 落下沿不产生动作", e.action == DiActionNone && !e.masked);
	}

	/* ---------------- E 边沿语义 ---------------- */
	{
		DiscreteBank b;
		DiEvent e;
		DiEvent arr[8];
		int n = 0;

		for (int i = 0; i < 5; ++i)
		{
			if (b.setLevel(FCC1, RST, true, &e))
			{
				arr[n++] = e;
			}
		}
		check("E1 按住 RESET 只触发一次", n == 1 && countAction(arr, n, DiActionReset) == 1);

		/* 未变化的调用不写 ev */
		DiEvent untouched;
		untouched.action = (uint8_t)99;
		const bool changed = b.setLevel(FCC1, RST, true, &untouched);
		check("E2 电平未变返回 false 且不写 ev", !changed && untouched.action == (uint8_t)99);

		b.setLevel(FCC1, RST, false, &e);
		b.setLevel(FCC1, RST, true, &e);
		check("E3 松开再拨起 → 第二次复位", e.action == DiActionReset);
	}

	/* ---------------- F 写使能 ---------------- */
	{
		DiscreteBank b;
		DiEvent e;

		b.setLevel(FCC1, WR, false, &e);
		check("F1 WR_EN 拉低 → 事件 effective=false",
			  e.action == DiActionFlashWrEnChanged && !e.effective && !b.writeEnabled(FCC1));
		b.setLevel(FCC1, WR, true, &e);
		check("F2 WR_EN 拉高 → 事件 effective=true",
			  e.action == DiActionFlashWrEnChanged && e.effective && b.writeEnabled(FCC1));

		b.setLevel(FCC1, GSE, false, &e);
		b.setLevel(FCC1, WR, false, &e);
		check("F3 GSE 低时 WR_EN 变化被屏蔽", e.action == DiActionNone && e.masked);
		b.setLevel(FCC1, WR, true, &e);
		check("F4 GSE 低时 WR_EN 拉高也不产生事件", e.action == DiActionNone && e.masked);

		b.setLevel(FCC1, WR, false, &e);
		b.setLevel(FCC1, GSE, true, &e);
		check("F5 GSE 恢复但 WR_EN 低 → 无写使能事件", e.action == DiActionNone && !b.writeEnabled(FCC1));

		bool tbl = true;
		const bool gseVals[2] = { false, true };
		const bool wrVals[2] = { false, true };
		for (int gi = 0; gi < 2; ++gi)
		{
			for (int wi = 0; wi < 2; ++wi)
			{
				b.setLevel(FCC3, GSE, gseVals[gi], NULL);
				b.setLevel(FCC3, WR, wrVals[wi], NULL);
				tbl = tbl && (b.writeEnabled(FCC3) == (gseVals[gi] && wrVals[wi]));
			}
		}
		check("F6 写使能 = GSE && WR_EN（四组合）", tbl);
	}

	/* ---------------- G 非法入参 ---------------- */
	{
		DiscreteBank b;
		const uint8_t before = b.mask(FCC1);
		DiEvent e;
		e.action = (uint8_t)77;

		check("G1 设备号越界 setLevel=false", !b.setLevel((uint8_t)kDiDeviceCount, GSE, false, &e));
		check("G2 信号号越界 setLevel=false", !b.setLevel(FCC1, (uint8_t)kDiSignalCount, false, &e));
		check("G3 非法入参不写 ev / 不改状态",
			  e.action == (uint8_t)77 && b.mask(FCC1) == before);
		check("G4 非法查询返回 0/false",
			  !b.level((uint8_t)9, (uint8_t)9) && b.mask((uint8_t)9) == 0
			  && DiscreteBank::channel((uint8_t)9, GSE) == -1);
	}

	/* ---------------- H 整设备 setMask ---------------- */
	{
		DiscreteBank b;
		DiEvent evs[8];
		memset(evs, 0, sizeof(evs));

		const bool changed = b.setMask(FCC2, 0x1F, evs, 8);
		check("H1 setMask 返回变化", changed);
		check("H2 0x1F → 3 个动作（RESET/ATT/FAIL_RESET）",
			  countAction(evs, 3, DiActionReset) == 1
			  && countAction(evs, 3, DiActionStop) == 1
			  && countAction(evs, 3, DiActionFailReset) == 1);
		check("H3 顺序 RESET→ATT→FAIL_RESET",
			  evs[0].action == DiActionReset && evs[1].action == DiActionStop
			  && evs[2].action == DiActionFailReset);
		check("H4 mask 读回 0x1F", b.mask(FCC2) == 0x1F);

		/* 全部拉低：GSE 与 WR_EN 同时落，写使能只报一次 */
		memset(evs, 0, sizeof(evs));
		b.setMask(FCC2, 0x00, evs, 8);
		check("H5 全部拉低只报一次写使能事件",
			  evs[0].action == DiActionFlashWrEnChanged && !evs[0].effective
			  && evs[1].action == DiActionNone && b.mask(FCC2) == 0x00);

		/* 同一批里 GSE 由低变高 + RESET 由低变高：
		   前提是 WR_EN 保持高，这样 GSE 抬起才会改变写使能 */
		b.reset();
		b.setMask(FCC2, 0x10, evs, 8);		/* GSE 落、WR_EN 保持 */
		memset(evs, 0, sizeof(evs));
		b.setMask(FCC2, 0x1F, evs, 8);
		check("H6 GSE+RESET 同批：先写使能后复位",
			  evs[0].action == DiActionFlashWrEnChanged && evs[0].effective
			  && evs[1].action == DiActionReset);

		DiEvent one[2];
		memset(one, 0, sizeof(one));
		one[1].action = (uint8_t)88;
		b.setMask(FCC3, 0x1F, one, 1);
		check("H7 maxEvents=1 只写 1 条，不越界",
			  one[0].action == DiActionReset && one[1].action == (uint8_t)88);

		check("H8 setMask 非法设备返回 false", !b.setMask((uint8_t)9, 0x1F, evs, 8));
	}

	/* ---------------- I 设备独立性 ---------------- */
	{
		DiscreteBank b;
		const uint8_t m2 = b.mask(FCC2);
		b.setLevel(FCC1, GSE, false, NULL);
		b.setLevel(FCC1, RST, true, NULL);
		check("I1 FCC1 的 GSE 不影响 FCC2", b.gse(FCC2) && b.mask(FCC2) == m2);
		check("I2 FCC1 写使能落、FCC2 仍有效", !b.writeEnabled(FCC1) && b.writeEnabled(FCC2));

		b.setLevel(FCC3, GSE, false, NULL);
		check("I3 FCC3 不影响 BFCC", b.gse(BFCC) && b.writeEnabled(BFCC));

		bool unique = true;
		for (int d1 = 0; d1 < kDiDeviceCount; ++d1)
		{
			for (int s1 = 0; s1 < kDiSignalCount; ++s1)
			{
				for (int d2 = 0; d2 < kDiDeviceCount; ++d2)
				{
					for (int s2 = 0; s2 < kDiSignalCount; ++s2)
					{
						if (d1 == d2 && s1 == s2)
						{
							continue;
						}
						if (DiscreteBank::channel((uint8_t)d1, (uint8_t)s1)
							== DiscreteBank::channel((uint8_t)d2, (uint8_t)s2))
						{
							unique = false;
						}
					}
				}
			}
		}
		check("I4 4×5 = 20 个通道号互不重复", unique);

		b.reset();
		check("I5 reset() 恢复初始电平",
			  b.mask(FCC1) == 0x11 && b.writeEnabled(FCC1) && b.gse(FCC3));
	}

	printf("\nTS15 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return g_fail == 0 ? 0 : 1;
}
