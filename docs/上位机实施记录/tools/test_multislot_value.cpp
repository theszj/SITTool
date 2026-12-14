/*
 * test_multislot_value.cpp —— 多槽解码离线验证（P1-2 / 批次 B，g++ 真编译真跑）
 *
 * 覆盖 DebugConfigCodec::multiSlotValueToDouble：
 *   A f64 两槽按大端拼装（1.0 / -2.5 / 0.1，位模式精确比对）
 *   B f64 槽数不足 → 拒绝，且给出原因（不是静默 false）
 *   C 单槽类型走原路径：u32 / i16 负数 / f32 / bool
 *   D array / struct → 拒绝，原因是"没有元素类型"（说明这是定义问题，不是遗漏）
 *   E 空指针 / 槽数 0 → 拒绝
 *   F 与 slotValueToDouble 的一致性：≤4 字节类型两者必须同值
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o test_multislot_value.exe \
 *     "docs/上位机实施记录/tools/test_multislot_value.cpp" \
 *     SITTool/data/debugconfig/DebugConfigCodec.cpp \
 *     SITTool/data/debugconfig/DebugConfigValidator.cpp \
 *     -ISITTool/data/debugconfig -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "data/debugconfig/DebugConfigCodec.h"

#include "../../../shared/proto/proto_def.h"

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

/* 位模式 → double（与 codec 内部同法：memcpy，不用 union） */
static double bitsToDouble(uint64_t bits)
{
	double d = 0.0;
	memcpy(&d, &bits, sizeof(d));
	return d;
}

static bool sameDouble(double a, double b)
{
	return memcmp(&a, &b, sizeof(double)) == 0;
}

int main()
{
	{
		/* A f64：低地址槽 = 高 32 位 */
		uint32_t w1[2] = { 0x3FF00000u, 0x00000000u };	/* 1.0 */
		double v = 0.0;
		check("A1 f64 = 1.0", DebugConfigCodec::multiSlotValueToDouble(w1, 2, SIT_TYPE_F64, v)
							  && sameDouble(v, 1.0));

		uint32_t w2[2] = { 0xC0040000u, 0x00000000u };	/* -2.5 */
		v = 0.0;
		check("A2 f64 = -2.5", DebugConfigCodec::multiSlotValueToDouble(w2, 2, SIT_TYPE_F64, v)
							   && sameDouble(v, -2.5));

		uint32_t w3[2] = { 0x3FB99999u, 0x9999999Au };	/* 0.1 */
		v = 0.0;
		check("A3 f64 = 0.1（位模式精确）",
			  DebugConfigCodec::multiSlotValueToDouble(w3, 2, SIT_TYPE_F64, v)
			  && sameDouble(v, bitsToDouble(0x3FB999999999999Aull)));

		/* 极端：两槽全 0 → +0.0，不能因为"看起来没数据"就拒绝 */
		uint32_t w4[2] = { 0u, 0u };
		v = 1.0;
		check("A4 f64 = 0.0（不能被当成无效）",
			  DebugConfigCodec::multiSlotValueToDouble(w4, 2, SIT_TYPE_F64, v) && v == 0.0);
	}

	{
		/* B 槽数不足 */
		uint32_t w[2] = { 0x3FF00000u, 0u };
		double v = 123.0;
		std::string why;
		const bool ok = DebugConfigCodec::multiSlotValueToDouble(w, 1, SIT_TYPE_F64, v, &why);
		check("B1 f64 只给 1 槽 → 拒绝", !ok);
		check("B2 f64 拒绝时给出原因", !why.empty(), why);
		check("B3 拒绝时 out 归零", v == 0.0);
	}

	{
		/* C 单槽类型 */
		uint32_t w[2] = { 0xDEADBEEFu, 0u };
		double v = 0.0;
		check("C1 u32 走单槽路径",
			  DebugConfigCodec::multiSlotValueToDouble(w, 1, SIT_TYPE_U32, v)
			  && v == 3735928559.0);

		uint32_t wn[1] = { 0x0000FFFFu };
		v = 0.0;
		check("C2 i16 -1（补码）",
			  DebugConfigCodec::multiSlotValueToDouble(wn, 1, SIT_TYPE_I16, v) && v == -1.0);

		uint32_t wf[1] = { 0x3FC00000u };	/* 1.5f */
		v = 0.0;
		check("C3 f32 1.5", DebugConfigCodec::multiSlotValueToDouble(wf, 1, SIT_TYPE_F32, v)
							 && v == 1.5);

		uint32_t wb[1] = { 0u };
		v = 1.0;
		check("C4 bool false", DebugConfigCodec::multiSlotValueToDouble(wb, 1, SIT_TYPE_BOOL, v)
								&& v == 0.0);
	}

	{
		/* D 数组/结构体：拒绝 + 原因指向"元素类型" */
		uint32_t w[2] = { 0x00010002u, 0x00030004u };
		double v = 9.0;
		std::string why;
		const bool okA = DebugConfigCodec::multiSlotValueToDouble(w, 2, SIT_TYPE_ARRAY, v, &why);
		check("D1 array → 拒绝", !okA);
		check("D2 array 原因是元素类型缺失",
			  why.find("元素类型") != std::string::npos, why);

		why.clear();
		const bool okS = DebugConfigCodec::multiSlotValueToDouble(w, 2, SIT_TYPE_STRUCT, v, &why);
		check("D3 struct → 拒绝", !okS);
		check("D4 struct 也给原因", !why.empty(), why);
	}

	{
		/* E 空输入 */
		double v = 7.0;
		check("E1 空指针 → 拒绝",
			  !DebugConfigCodec::multiSlotValueToDouble(NULL, 2, SIT_TYPE_U32, v));
		uint32_t w[1] = { 1u };
		check("E2 槽数 0 → 拒绝",
			  !DebugConfigCodec::multiSlotValueToDouble(w, 0, SIT_TYPE_U32, v));
	}

	{
		/* F 与单槽函数一致（≤4 字节类型不得因为新入口而漂移） */
		struct Case { uint32_t bits; uint8_t type; };
		const Case cases[] = {
			{ 0x0000007Fu, SIT_TYPE_U8 },
			{ 0x0000FFFEu, SIT_TYPE_U16 },
			{ 0x80000000u, SIT_TYPE_I32 },
			{ 0x00000080u, SIT_TYPE_I8 },
			{ 0xBF800000u, SIT_TYPE_F32 },
			{ 0x00000001u, SIT_TYPE_BOOL }
		};

		bool allSame = true;
		std::string bad;
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
		{
			double a = 0.0;
			double b = 0.0;
			uint32_t w[1] = { cases[i].bits };
			const bool okOld = DebugConfigCodec::slotValueToDouble(cases[i].bits, cases[i].type, a);
			const bool okNew = DebugConfigCodec::multiSlotValueToDouble(w, 1, cases[i].type, b);
			if (okOld != okNew || (okOld && !sameDouble(a, b)))
			{
				allSame = false;
				bad += "type=" + std::to_string((int)cases[i].type) + " ";
			}
		}
		check("F1 单槽类型与旧入口逐值一致", allSame, bad);
	}

	printf("\nmultislot value test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
