/*
 * ts16_test.cpp —— 故障开关宿主逻辑验证（TS19e 收口后仅保留宿主专有 A 组 8 条）
 *
 * 原 B/C/D 组（26 条旧引擎专有：TsConfigRx/TsNvm/TsRuntime bpLimit 即时重登记）
 * 与 E 组（2 条，已由核心 test_cfg_frag 覆盖）于 TS19e 随 --legacy-engine 入口一并移除；
 * 本文件现只验证宿主 FaultSwitches 参数默认值 / reset / apply / clamp 边界（A 组 8 条）。
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts16_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts16_test.cpp" \
 *     UMSim_Convert/TargetSim/TsFaults.cpp \
 *     -IUMSim_Convert/TargetSim
 */

#include <stdio.h>

#include "TsFaults.h"

using namespace ts;

static int g_total = 0;
static int g_fail = 0;

static void check(const char *name, bool ok)
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
}

int main()
{
	/* ---------------- A FaultSwitches ---------------- */
	FaultSwitches f;
	check("A1 默认 drop/stop/corrupt", f.dropRate.load() == 0
		  && f.stopTxAfterSec.load() == 0 && f.corruptCfg.load() == 0);
	check("A2 默认 bpLimit=5", f.bpLimit.load() == 5);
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

	printf("\nTS16 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return g_fail == 0 ? 0 : 1;
}
