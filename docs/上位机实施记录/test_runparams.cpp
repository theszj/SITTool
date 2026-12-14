/*
	test_runparams.cpp —— A-5 运行参数（RunParams）纯逻辑单测

	编译（在 docs/上位机实施记录 目录下）：
		g++ -std=c++11 -O0 -o test_runparams.exe test_runparams.cpp ^
			../../SITTool/data/debugconfig/RunParams.cpp ^
			../../SITTool/data/debugconfig/MiniXml.cpp
	运行：./test_runparams.exe

	覆盖：
		1) 出厂默认值必须是 200/2000/3000（与引入配置前的代码常量逐字一致）
		2) 三个属性都写 → 全部取到
		3) 属性缺失 → 保留调用方传入的初值（"没写"等于"用默认"）
		4) 属性写坏（非数字）→ 整份失败并指出是哪个属性
		5) 根元素不对 / XML 语法错 → 失败
		6) 序列化 → 解析 往返一致
		7) 值域钳制：越界按边界，notes 逐条说明；区间内不动
		8) 进程级当前值的保存/读取
*/

#include "../../SITTool/data/debugconfig/RunParams.h"

#include <stdio.h>
#include <string>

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

static bool contains(const std::string &text, const char *needle)
{
	return text.find(needle) != std::string::npos;
}

/* 1) 默认值 */
static void testDefaults()
{
	const RunParamsValues v = rpDefaults();
	CHECK(v.fragTimeoutMs == 200);
	CHECK(v.commitTimeoutMs == 2000);
	CHECK(v.rxTimeoutMs == 3000);

	/* 结构体自身的默认构造也必须一致，否则 rpCurrent() 的静态初值会跟 rpDefaults 走岔 */
	const RunParamsValues d;
	CHECK(d.fragTimeoutMs == 200);
	CHECK(d.commitTimeoutMs == 2000);
	CHECK(d.rxTimeoutMs == 3000);
}

/* 2) 三个属性都写 */
static void testParseAll()
{
	const std::string xml =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<RunParams fragTimeoutMs=\"120\" commitTimeoutMs=\"4000\" rxTimeoutMs=\"8000\"/>\n";

	RunParamsValues v = rpDefaults();
	std::string error;
	CHECK(rpParse(xml, v, error));
	CHECK(error.empty());
	CHECK(v.fragTimeoutMs == 120);
	CHECK(v.commitTimeoutMs == 4000);
	CHECK(v.rxTimeoutMs == 8000);
}

/* 3) 属性缺失：保留传入值 */
static void testParsePartial()
{
	const std::string xml = "<RunParams rxTimeoutMs=\"5000\"/>";

	RunParamsValues v = rpDefaults();
	std::string error;
	CHECK(rpParse(xml, v, error));
	CHECK(v.fragTimeoutMs == 200);		/* 没写 → 保持默认 */
	CHECK(v.commitTimeoutMs == 2000);
	CHECK(v.rxTimeoutMs == 5000);		/* 写了 → 覆盖 */

	/* 也允许十六进制（MiniXml 的 parseU32 支持），为将来留条路 */
	const std::string hex = "<RunParams fragTimeoutMs=\"0x64\"/>";
	RunParamsValues v2 = rpDefaults();
	CHECK(rpParse(hex, v2, error));
	CHECK(v2.fragTimeoutMs == 100);
}

/* 4) 属性写坏 */
static void testParseBadValue()
{
	const std::string xml =
		"<RunParams fragTimeoutMs=\"200\" commitTimeoutMs=\"abc\" rxTimeoutMs=\"3000\"/>";

	RunParamsValues v = rpDefaults();
	std::string error;
	CHECK(!rpParse(xml, v, error));
	CHECK(!error.empty());
	CHECK(contains(error, "commitTimeoutMs"));	/* 要指出是哪个属性 */
}

/* 5) 根元素 / 语法错 */
static void testParseBadXml()
{
	std::string error;

	RunParamsValues v1 = rpDefaults();
	CHECK(!rpParse("<Params fragTimeoutMs=\"1\"/>", v1, error));
	CHECK(contains(error, "RunParams"));

	RunParamsValues v2 = rpDefaults();
	CHECK(!rpParse("<RunParams fragTimeoutMs=\"1\"", v2, error));
	CHECK(!error.empty());

	RunParamsValues v3 = rpDefaults();
	CHECK(!rpParse("", v3, error));
	CHECK(!error.empty());
}

/* 6) 往返 */
static void testRoundTrip()
{
	RunParamsValues in;
	in.fragTimeoutMs = 50;
	in.commitTimeoutMs = 60000;
	in.rxTimeoutMs = 120000;

	const std::string text = rpSerialize(in);

	/* 序列化出来的必须是可读的 XML，且带注释（运维要看懂每个字段） */
	CHECK(contains(text, "<RunParams"));
	CHECK(contains(text, "fragTimeoutMs=\"50\""));
	CHECK(contains(text, "commitTimeoutMs=\"60000\""));
	CHECK(contains(text, "rxTimeoutMs=\"120000\""));
	CHECK(contains(text, "<!--"));

	RunParamsValues out = rpDefaults();
	std::string error;
	CHECK(rpParse(text, out, error));
	CHECK(out.fragTimeoutMs == in.fragTimeoutMs);
	CHECK(out.commitTimeoutMs == in.commitTimeoutMs);
	CHECK(out.rxTimeoutMs == in.rxTimeoutMs);
}

/* 7) 钳制 */
static void testClamp()
{
	/* 区间内：一个字节都不许动 */
	{
		RunParamsValues v = rpDefaults();
		std::vector<std::string> notes;
		const RunParamsValues r = rpClamp(v, &notes);
		CHECK(notes.empty());
		CHECK(r.fragTimeoutMs == 200);
		CHECK(r.commitTimeoutMs == 2000);
		CHECK(r.rxTimeoutMs == 3000);
	}

	/* 三项全越界：按边界取值并逐条记原因 */
	{
		RunParamsValues v;
		v.fragTimeoutMs = 10;			/* < 50 */
		v.commitTimeoutMs = 999999;		/* > 60000 */
		v.rxTimeoutMs = 1;				/* < 500 */

		std::vector<std::string> notes;
		const RunParamsValues r = rpClamp(v, &notes);
		CHECK(notes.size() == 3);
		CHECK(r.fragTimeoutMs == 50);
		CHECK(r.commitTimeoutMs == 60000);
		CHECK(r.rxTimeoutMs == 500);

		/* 说明里要带字段名与最终值，运维才知道哪行被改过 */
		if (notes.size() == 3)
		{
			CHECK(contains(notes[0], "fragTimeoutMs"));
			CHECK(contains(notes[0], "50"));
			CHECK(contains(notes[1], "commitTimeoutMs"));
			CHECK(contains(notes[2], "rxTimeoutMs"));
		}
	}

	/* 边界值本身合法（闭区间） */
	{
		RunParamsValues v;
		v.fragTimeoutMs = 50;
		v.commitTimeoutMs = 200;
		v.rxTimeoutMs = 120000;
		std::vector<std::string> notes;
		const RunParamsValues r = rpClamp(v, &notes);
		CHECK(notes.empty());
		CHECK(r.fragTimeoutMs == 50);
		CHECK(r.commitTimeoutMs == 200);
		CHECK(r.rxTimeoutMs == 120000);
	}

	/* notes 传 nullptr 也不许崩 */
	{
		RunParamsValues v;
		v.fragTimeoutMs = 1;
		const RunParamsValues r = rpClamp(v, NULL);
		CHECK(r.fragTimeoutMs == 50);
	}
}

/* 8) 进程级当前值 */
static void testCurrent()
{
	const RunParamsValues before = rpCurrent();
	CHECK(before.fragTimeoutMs == 200);		/* 没 set 过就是默认值 */

	RunParamsValues v;
	v.fragTimeoutMs = 300;
	v.commitTimeoutMs = 3000;
	v.rxTimeoutMs = 6000;
	rpSetCurrent(v);

	const RunParamsValues &now = rpCurrent();
	CHECK(now.fragTimeoutMs == 300);
	CHECK(now.commitTimeoutMs == 3000);
	CHECK(now.rxTimeoutMs == 6000);

	rpSetCurrent(rpDefaults());				/* 还原，免得影响其他用例 */
}

int main()
{
	testDefaults();
	testParseAll();
	testParsePartial();
	testParseBadValue();
	testParseBadXml();
	testRoundTrip();
	testClamp();
	testCurrent();

	printf("\n==== %d/%d 通过", g_pass, g_pass + g_fail);
	if (g_fail > 0)
	{
		printf("，%d 条失败 ====\n", g_fail);
		return 1;
	}
	printf(" ====\n");
	return 0;
}
