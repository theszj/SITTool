/*
	test_debugstatus.cpp —— S04 / 0x14 状态帧负载解析单测

	编译（在 docs/上位机实施记录 目录下）：
		g++ -std=c++11 -O0 -o test_debugstatus.exe test_debugstatus.cpp ^
			../../SITTool/data/debugconfig/DebugStatus.cpp ^
			../../shared/proto/crc16.c
	运行：./test_debugstatus.exe

	覆盖：
		1) U40 示例帧（29 B）逐字段解析正确（含 CPU 交叉校验与 CRC）
		2) 六种拒绝理由：短帧 / magic / 版本 / CPU 不符 / CRC / 空指针
		3) verifyCrc=false 时能放过坏 CRC（联调初期飞控方未实现 CRC 的场景）
		4) 多出来的尾部字节按"前 29 B 解析"处理（前向兼容）
		5) 文本函数：state 名、flags 展开、bp 适用性
*/

#include "../../SITTool/data/debugconfig/DebugStatus.h"

#include <stdio.h>
#include <string.h>
#include <vector>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond)                                                        \
	do {                                                                   \
		if (cond) { ++g_pass; }                                            \
		else {                                                             \
			++g_fail;                                                      \
			printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
		}                                                                  \
	} while (0)

/* U40 §九 的示例负载：FCC2CPU1 运行中、配置有效、自动放行、断点 5/8、
   第 17 次上电、生效 seq=0x0001A2B3、上电起算 123456 拍、tx_drop=3 */
static const unsigned char kSample[29] =
{
	0x44, 0x53, 0x01, 0x02, 0x02, 0x01, 0x01, 0x05,
	0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x11, 0x00, 0x01, 0xA2, 0xB3, 0x00, 0x01, 0xE2,
	0x40, 0x00, 0x03, 0xAB, 0x47
};

static void testSample()
{
	DebugStatus st;
	const DbgStatusParseResult r = dbgStatusParse(kSample, sizeof(kSample), 2, st);
	CHECK(r == DBG_ST_OK);

	CHECK(st.cpuId == 2);
	CHECK(st.ver == 1);
	CHECK(st.state == 2);				/* RUN */
	CHECK(st.flags == 0x01);			/* CONFIG_VALID */
	CHECK(st.goState == 1);				/* 自动放行 */
	CHECK(st.bpUsed == 5);
	CHECK(st.bpLimit == 8);
	CHECK(st.unregMask == 0);
	CHECK(st.missMask == 0);
	CHECK(st.bootSeq == 17u);
	CHECK(st.configSeq == 0x0001A2B3u);
	CHECK(st.cycleCounter == 123456u);
	CHECK(st.txDrop == 3);

	/* expectCpuId < 0 = 不做交叉校验（自测用），其余结论不变 */
	DebugStatus st2;
	CHECK(dbgStatusParse(kSample, sizeof(kSample), -1, st2) == DBG_ST_OK);
	CHECK(st2.configSeq == 0x0001A2B3u);
}

static void testRejects()
{
	DebugStatus st;

	/* 短一字节 */
	CHECK(dbgStatusParse(kSample, 28, 2, st) == DBG_ST_TOO_SHORT);
	CHECK(dbgStatusParse(kSample, 0, 2, st) == DBG_ST_TOO_SHORT);
	CHECK(dbgStatusParse(NULL, 29, 2, st) == DBG_ST_TOO_SHORT);

	/* magic 改一个字节 */
	{
		unsigned char bad[29];
		memcpy(bad, kSample, 29);
		bad[1] = 0x00;
		CHECK(dbgStatusParse(bad, 29, 2, st) == DBG_ST_BAD_MAGIC);
	}

	/* 版本 2（未知版本不猜） */
	{
		unsigned char bad[29];
		memcpy(bad, kSample, 29);
		bad[2] = 0x02;
		CHECK(dbgStatusParse(bad, 29, 2, st) == DBG_ST_BAD_VER);
	}

	/* CPU 号与帧头不一致 */
	CHECK(dbgStatusParse(kSample, 29, 3, st) == DBG_ST_BAD_CPU);

	/* CRC 改坏 */
	{
		unsigned char bad[29];
		memcpy(bad, kSample, 29);
		bad[27] ^= 0xFF;
		CHECK(dbgStatusParse(bad, 29, 2, st) == DBG_ST_BAD_CRC);

		/* 关掉 CRC 校验后应放行（联调初期飞控方可能先不实现 CRC） */
		DebugStatus relaxed;
		CHECK(dbgStatusParse(bad, 29, 2, relaxed, false) == DBG_ST_OK);
		CHECK(relaxed.bootSeq == 17u);
	}

	/* 长度 > 29（前向兼容）：只解前 29 字节，多余忽略 */
	{
		std::vector<unsigned char> longer(kSample, kSample + 29);
		longer.push_back(0xEE);
		longer.push_back(0xEE);
		DebugStatus ext;
		CHECK(dbgStatusParse(&longer[0], longer.size(), 2, ext) == DBG_ST_OK);
		CHECK(ext.txDrop == 3);
	}
}

static void testTexts()
{
	CHECK(strcmp(dbgStateName(0), "上电初始化") == 0);
	CHECK(strcmp(dbgStateName(2), "运行中") == 0);
	CHECK(strcmp(dbgStateName(4), "安全模式") == 0);
	CHECK(strcmp(dbgStateName(9), "未知状态") == 0);

	CHECK(dbgFlagsText(0) == "无");
	CHECK(dbgFlagsText(0x01) == "配置有效");
	CHECK(dbgFlagsText(0x01 | 0x40) == "配置有效|GO 已放行");
	CHECK(dbgFlagsText(0x08).find("NVM") != std::string::npos);
	/* 未定义位要显式说出来，否则"少一个标志"永远查不出来 */
	CHECK(dbgFlagsText(0x80).find("未定义位") != std::string::npos);

	CHECK(dbgBpApplicable(8) == true);
	CHECK(dbgBpApplicable(0) == true);
	CHECK(dbgBpApplicable(0xFF) == false);

	CHECK(strcmp(dbgStatusParseText(DBG_ST_BAD_CRC), "CRC16 校验失败") == 0);
	CHECK(strcmp(dbgStatusParseText(DBG_ST_OK), "正常") == 0);
}

int main()
{
	testSample();
	testRejects();
	testTexts();

	printf("\n==== %d/%d 通过", g_pass, g_pass + g_fail);
	if (g_fail > 0)
	{
		printf("，%d 条失败 ====\n", g_fail);
		return 1;
	}
	printf(" ====\n");
	return 0;
}
