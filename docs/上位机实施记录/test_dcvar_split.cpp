/*
	test_dcvar_split.cpp —— DcVarMapper 大数组切片单测（S16 / Q-08）

	编译（MinGW g++，不需要 Qt）：
		g++ -std=c++11 -O0 -o test_dcvar_split.exe test_dcvar_split.cpp \
			../../SITTool/data/debugconfig/DcVarMapper.cpp ../../SITTool/data/ElfAbiProbe.cpp

	覆盖：每块 ≤ dcMaxVarBytes()、元素对齐、偏移连续、总字节守恒、块名、
	      不可切的三类（元素类型不支持 / 元素个数 0 / 单元素超上限）、maxChunks 截断。
*/

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "../../SITTool/data/debugconfig/DcVarMapper.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool ok, const char *what)
{
	if (ok)
	{
		g_pass++;
		return;
	}
	g_fail++;
	printf("  [FAIL] %s\n", what);
}

static void checkEq(long long actual, long long expect, const char *what)
{
	if (actual == expect)
	{
		g_pass++;
		return;
	}
	g_fail++;
	printf("  [FAIL] %s（期望 %lld，实际 %lld）\n", what, expect, actual);
}

/* 通用不变量：块数、宽度、偏移、类型 */
static void checkInvariants(const std::vector<DcVarChunk> &chunks, int elementSize, uint64_t elementCount,
							const char *tag)
{
	char buf[256];

	snprintf(buf, sizeof(buf), "%s：块数 ≥1", tag);
	check(!chunks.empty(), buf);

	uint64_t expectOffset = 0;
	for (size_t i = 0; i < chunks.size(); ++i)
	{
		snprintf(buf, sizeof(buf), "%s：第 %u 块宽度 ≤ dcMaxVarBytes", tag, (unsigned)i);
		check(chunks[i].width > 0 && (int)chunks[i].width <= dcMaxVarBytes(), buf);

		snprintf(buf, sizeof(buf), "%s：第 %u 块按元素对齐", tag, (unsigned)i);
		check(chunks[i].width % elementSize == 0, buf);

		snprintf(buf, sizeof(buf), "%s：第 %u 块偏移连续", tag, (unsigned)i);
		check(chunks[i].byteOffset == expectOffset, buf);

		snprintf(buf, sizeof(buf), "%s：第 %u 块名字非空", tag, (unsigned)i);
		check(!chunks[i].name.empty(), buf);

		expectOffset = chunks[i].byteOffset + chunks[i].width;
	}

	snprintf(buf, sizeof(buf), "%s：总字节守恒", tag);
	checkEq((long long)expectOffset, (long long)(elementSize * elementCount), buf);
}

static void testU32Hundred()
{
	/* u32[100] = 400 B → 14 个/块 → 7 块 56B + 1 块 8B（2 个元素） */
	std::vector<DcVarChunk> chunks;
	std::string why;
	const int n = dcSplitArrayIntoChunks(8 /*u32*/, 100, "a[]", chunks, nullptr, 256, &why);

	checkEq(n, 8, "T1 块数");
	checkEq((int)chunks.size(), 8, "T1 out.size");
	checkEq((long long)chunks.front().byteOffset, 0, "T1 首块偏移");
	checkEq((long long)chunks.front().width, 56, "T1 首块宽度");
	check(chunks.front().type == (uint8_t)SIT_TYPE_ARRAY, "T1 多元素块类型为 ARRAY");
	check(chunks.front().name == "a[0...13]", "T1 首块名 a[0...13]");
	check(chunks.back().name == "a[98...99]", "T1 末块名 a[98...99]");
	checkEq((long long)chunks.back().width, 8, "T1 末块宽度 8");
	checkInvariants(chunks, 4, 100, "T1");
}

static void testExactlyOnePacket()
{
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(8, 14, "a[]", chunks);
	checkEq(n, 1, "T2 u32[14] 只有 1 块（正好 56B）");
	checkEq((long long)chunks.at(0).width, 56, "T2 宽度 56");
	check(chunks.at(0).name == "a[0...13]", "T2 块名");
}

static void testSingleElementTail()
{
	/* u8[57] → 56 + 1；最后一块只剩一个元素，应该给元素类型（能按标量看） */
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(0 /*u8*/, 57, "a[]", chunks);
	checkEq(n, 2, "T3 块数");
	checkEq((long long)chunks.at(0).width, 56, "T3 首块 56");
	checkEq((long long)chunks.at(1).width, 1, "T3 末块 1");
	check(chunks.at(1).type == (uint8_t)SIT_TYPE_U8, "T3 单元素块给元素类型");
	check(chunks.at(1).name == "a[56]", "T3 单元素块名");
	checkInvariants(chunks, 1, 57, "T3");
}

static void testF64()
{
	/* f64[10] = 80 B → 7 个/块（56B）+ 3 个（24B） */
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(22 /*double*/, 10, "d[]", chunks);
	checkEq(n, 2, "T4 块数");
	checkEq((long long)chunks.at(0).width, 56, "T4 首块 56（7 个 f64）");
	checkEq((long long)chunks.at(1).byteOffset, 56, "T4 次块偏移 56");
	checkEq((long long)chunks.at(1).width, 24, "T4 次块 24（3 个 f64）");
	checkInvariants(chunks, 8, 10, "T4");
}

static void testU16()
{
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(3 /*unsigned short*/, 100, "w[]", chunks);
	checkEq(n, 4, "T5 块数（28 个/块）");
	checkEq((long long)chunks.at(0).width, 56, "T5 首块 56");
	checkEq((long long)chunks.at(3).width, 32, "T5 末块 32（剩 16 个）");
	checkInvariants(chunks, 2, 100, "T5");
}

static void testUnsupportedElement()
{
	/* long 在目标上是 8 字节，协议没有 8 字节整型 → 切片也救不了 */
	std::vector<DcVarChunk> chunks;
	std::string why;
	const int n = dcSplitArrayIntoChunks(11 /*unsigned long*/, 100, "l[]", chunks, nullptr, 256, &why);
	checkEq(n, 0, "T6 long 数组不可切");
	check(!why.empty(), "T6 有中文原因");
	check(chunks.empty(), "T6 out 为空");
}

static void testZeroCount()
{
	std::vector<DcVarChunk> chunks;
	std::string why;
	const int n = dcSplitArrayIntoChunks(8, 0, "a[]", chunks, nullptr, 256, &why);
	checkEq(n, 0, "T7 元素个数 0 不可切");
	check(!why.empty(), "T7 有原因");
}

static void testMultiDimName()
{
	/* 多维数组跨行切片没有"一维下标"能表达 → 名字用字节区间标注 */
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(8, 100, "a[][]", chunks);
	checkEq(n, 8, "T8 多维块数");
	check(chunks.at(0).name.find("byte 0..55") != std::string::npos, "T8 多维块名带字节区间");
	checkInvariants(chunks, 4, 100, "T8");
}

static void testTruncate()
{
	/* u8[100000] 需要 1786 块 → 被 maxChunks 截断 */
	std::vector<DcVarChunk> chunks;
	bool truncated = false;
	const int n = dcSplitArrayIntoChunks(0, 100000, "big[]", chunks, &truncated, 256);
	checkEq(n, 256, "T9 截断到 maxChunks");
	check(truncated, "T9 truncated 置位");
	checkEq((long long)chunks.size(), 256, "T9 out.size");
	checkEq((long long)chunks.back().byteOffset, 255LL * 56, "T9 末块偏移");
}

static void testNoTruncateFlag()
{
	std::vector<DcVarChunk> chunks;
	bool truncated = true;			// 故意置 true，函数应清掉
	const int n = dcSplitArrayIntoChunks(0, 56, "a[]", chunks, &truncated);
	checkEq(n, 1, "T10 一块");
	check(!truncated, "T10 truncated 被清零");
}

static void testMaxVarBytes()
{
	checkEq(dcMaxVarBytes(), 56, "T11 单条上限 56 字节（14 槽 × 4B）");
}

static void testNullWhySafe()
{
	/* why 传 nullptr 不能崩 */
	std::vector<DcVarChunk> chunks;
	const int n = dcSplitArrayIntoChunks(24 /*void*/, 4, "v[]", chunks, nullptr, 256, nullptr);
	checkEq(n, 0, "T12 void 数组不可切（why=nullptr 不崩）");
}

int main()
{
	printf("== DcVarMapper 大数组切片单测 ==\n");
	testMaxVarBytes();
	testU32Hundred();
	testExactlyOnePacket();
	testSingleElementTail();
	testF64();
	testU16();
	testUnsupportedElement();
	testZeroCount();
	testMultiDimName();
	testTruncate();
	testNoTruncateFlag();
	testNullWhySafe();

	printf("\n结果：%d 通过 / %d 失败\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
