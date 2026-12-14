/*
	test_elfsymfilter.cpp —— ElfSymbolFilter 纯逻辑单测（S15 / Q-01·Q-03）

	编译（MinGW g++，不需要 Qt）：
		g++ -std=c++11 -O0 -o test_elfsymfilter.exe test_elfsymfilter.cpp ../../SITTool/Elf/ElfData/ElfSymbolFilter.cpp

	带真实数据跑：
		test_elfsymfilter.exe readelf_sW.txt
	  （readelf_sW.txt = readelf -sW CPU1_CL.elf 的输出；末尾会打印筛选统计，
	    用于和对话框顶部"符号 / 候选 / 可用"三个数字对照）
*/

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <map>

#include "../../SITTool/Elf/ElfData/ElfSymbolFilter.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool ok, const char *what, const char *expect = "", const char *actual = "")
{
	if (ok)
	{
		g_pass++;
		return;
	}
	g_fail++;
	printf("  [FAIL] %s\n", what);
	if (expect[0] != '\0' || actual[0] != '\0')
	{
		printf("         期望：%s\n         实际：%s\n", expect, actual);
	}
}

static ElfSymbolClass classify(const char *type, const char *bind, const char *ndx,
	const char *name, unsigned long long address, long long size)
{
	ElfSymbolView v;
	v.type = type;
	v.bind = bind;
	v.ndx = ndx;
	v.name = name;
	v.address = address;
	v.size = size;
	return elfClassifySymbol(v);
}

/* ---------------------------------------------------------------- 规则单条 */

static void testNotObject()
{
	check(classify("FUNC", "GLOBAL", "14", "zmq_recv", 0x1200, 40) == ElfSymSkipNotObject, "T1a FUNC 不是变量");
	check(classify("NOTYPE", "LOCAL", "26", "debug_label", 0x4a0000, 8) == ElfSymSkipNotObject, "T1b NOTYPE 不是变量");
	check(classify("SECTION", "LOCAL", "26", "", 0, 0) == ElfSymSkipNotObject, "T1c SECTION 不是变量");
	check(classify("FILE", "LOCAL", "ABS", "crtstuff.c", 0, 0) == ElfSymSkipNotObject, "T1d FILE 不是变量");
}

static void testNoName()
{
	check(classify("OBJECT", "LOCAL", "26", "", 0x4a0000, 4) == ElfSymSkipNoName, "T2a 空名跳过");
	check(classify("OBJECT", "LOCAL", "26", nullptr, 0x4a0000, 4) == ElfSymSkipNoName, "T2b nullptr 名字跳过");
}

static void testPlacement()
{
	check(classify("OBJECT", "GLOBAL", "UND", "_ZTISt9bad_alloc", 0, 0) == ElfSymSkipUndefined, "T3a UND 跳过");
	check(classify("OBJECT", "GLOBAL", "ABS", "some_abs", 0x1000, 4) == ElfSymSkipUndefined, "T3b ABS 跳过");
	check(classify("OBJECT", "GLOBAL", "COM", "some_common", 0x1000, 4) == ElfSymSkipUndefined, "T3c COM 跳过");
	/* 地址为 0 但 Ndx 是正常节号：极端情况，同样跳过（0x0 不是合法数据地址） */
	check(classify("OBJECT", "GLOBAL", "26", "zero_addr", 0, 4) == ElfSymSkipUndefined, "T3d 地址 0 跳过");
}

static void testZeroSize()
{
	check(classify("OBJECT", "GLOBAL", "26", "__TMC_END__", 0x49f908, 0) == ElfSymSkipZeroSize, "T4a size=0 跳过（__TMC_END__）");
	check(classify("OBJECT", "GLOBAL", "25", "__dso_handle", 0x49f688, 0) == ElfSymSkipZeroSize, "T4b size=0 跳过（__dso_handle）");
	check(classify("OBJECT", "GLOBAL", "26", "g_param", 0x49fa18, 72) == ElfSymKeep, "T4c size>0 保留（g_param）");
}

static void testCxxMangled()
{
	check(classify("OBJECT", "WEAK", "15", "_ZTVN3zmq14plain_server_tE", 0x46b000, 240) == ElfSymSkipCxxMangled, "T5a vtable 跳过");
	check(classify("OBJECT", "LOCAL", "15", "_ZN3zmq13protocol_nameL3iE", 0x46a000, 4) == ElfSymSkipCxxMangled, "T5b C++ 局部静态跳过");
	/* 关键反例：不是 _Z 开头，不能误杀 */
	check(classify("OBJECT", "LOCAL", "26", "g_sem", 0x49f968, 32) == ElfSymKeep, "T5c g_sem 保留（不是 mangled）");
}

static void testVersioned()
{
	check(classify("OBJECT", "GLOBAL", "26", "stdout@@GLIBC_2.17", 0x49f908, 8) == ElfSymSkipVersioned, "T6a 版本后缀跳过（stdout）");
	check(classify("OBJECT", "GLOBAL", "26", "stderr@@GLIBC_2.17", 0x49f910, 8) == ElfSymSkipVersioned, "T6b 版本后缀跳过（stderr）");
}

static void testDottedName()
{
	check(classify("OBJECT", "LOCAL", "26", "completed.7761", 0x49f918, 1) == ElfSymSkipDottedName, "T7a completed.7761 跳过");
	check(classify("OBJECT", "LOCAL", "26", "channel_id_str.4716", 0x49f928, 32) == ElfSymSkipDottedName, "T7b channel_id_str.4716 跳过");
	check(classify("OBJECT", "WEAK", "25", "DW.ref.__gxx_personality_v0", 0x49f9a0, 8) == ElfSymSkipDottedName, "T7c DW.ref.* 跳过");
}

static void testToolchain()
{
	check(classify("OBJECT", "LOCAL", "17", "__FRAME_END__", 0x48c6d0, 4) == ElfSymSkipToolchain, "T8a __FRAME_END__ 跳过");
	check(classify("OBJECT", "LOCAL", "23", "__bss_start", 0x49f000, 8) == ElfSymSkipToolchain, "T8b 双下划线跳过");
}

static void testLocalStaticKept()
{
	/* Q-03 的核心：这些是 static 文件作用域变量，绑定是 LOCAL，旧规则（只要 GLOBAL）全漏掉 */
	check(classify("OBJECT", "LOCAL", "26", "g_is_runing_alone", 0x49f948, 1) == ElfSymKeep, "T9a LOCAL static 保留（g_is_runing_alone）");
	check(classify("OBJECT", "LOCAL", "26", "g_notify_msg", 0x49f950, 24) == ElfSymKeep, "T9b LOCAL static 保留（g_notify_msg）");
	check(classify("OBJECT", "LOCAL", "26", "g_tick_handler", 0x49f988, 8) == ElfSymKeep, "T9c LOCAL static 保留（g_tick_handler）");
	check(classify("OBJECT", "GLOBAL", "26", "vsepSysTask", 0x49fbd8, 40128) == ElfSymKeep, "T9d GLOBAL 仍然保留");
	check(classify("OBJECT", "WEAK", "25", "g_weak_var", 0x49f000, 4) == ElfSymKeep, "T9e WEAK 也保留（有宽度有地址）");
}

static void testLongName()
{
	/* readelf 不加 -W 会把名字截到 25 字符；这里证明"长名字本身"不是拒绝理由，
	   截断问题必须在 readelf 命令行解决（ReadElfTool 用 -sW），不能靠这里放过 */
	const char *longName = "g_CtrlLaw_Vote_Out_LeftAileron_Filtered";
	check(strlen(longName) > 25, "T10a 用例名确实超过 25 字符");
	check(classify("OBJECT", "GLOBAL", "26", longName, 0x4b0000, 4) == ElfSymKeep, "T10b 长名字保留");
}

/* ---------------------------------------------------------------- 计数 */

static void testCountStat()
{
	ElfSymbolFilterStat stat;
	check(stat.total == 0 && stat.keep == 0, "T11a 初始为 0");

	elfCountSymbolClass(stat, ElfSymKeep);
	elfCountSymbolClass(stat, ElfSymSkipNotObject);
	elfCountSymbolClass(stat, ElfSymSkipNotObject);
	elfCountSymbolClass(stat, ElfSymSkipNoName);
	elfCountSymbolClass(stat, ElfSymSkipUndefined);
	elfCountSymbolClass(stat, ElfSymSkipZeroSize);
	elfCountSymbolClass(stat, ElfSymSkipCxxMangled);
	elfCountSymbolClass(stat, ElfSymSkipVersioned);
	elfCountSymbolClass(stat, ElfSymSkipDottedName);
	elfCountSymbolClass(stat, ElfSymSkipToolchain);
	elfCountSymbolClass(stat, ElfSymSkipDuplicate);

	check(stat.total == 11, "T11b total 累加");
	check(stat.keep == 1, "T11c keep");
	check(stat.notObject == 2, "T11d notObject");
	check(stat.noName == 1 && stat.undefined == 1 && stat.zeroSize == 1, "T11e 其余分支各 1");
	check(stat.cxxMangled == 1 && stat.versioned == 1 && stat.dottedName == 1, "T11f 语法类分支各 1");
	check(stat.toolchain == 1 && stat.duplicate == 1, "T11g toolchain / duplicate");

	const int sum = stat.keep + stat.notObject + stat.noName + stat.undefined + stat.zeroSize
		+ stat.cxxMangled + stat.versioned + stat.dottedName + stat.toolchain + stat.duplicate;
	check(sum == stat.total, "T11h 各分支之和 == total");
}

static void testNames()
{
	check(strlen(elfSymbolClassName(ElfSymKeep)) > 0, "T12a keep 有中文名");
	check(strlen(elfSymbolClassName(ElfSymSkipCxxMangled)) > 0, "T12b mangled 有中文名");
	check(strlen(elfSymbolClassName(ElfSymSkipDuplicate)) > 0, "T12c duplicate 有中文名");
}

/* ---------------------------------------------------------------- 真实 readelf 输出 */

/* 把 readelf -sW 的一行拆成字段（与 SymbolTableInfo::fromString 同口径：按空白切分） */
static bool splitSymbolLine(const std::string &line, std::vector<std::string> &fields)
{
	fields.clear();
	std::istringstream stream(line);
	std::string token;
	while (stream >> token)
	{
		fields.push_back(token);
	}
	if (fields.size() < 7)
	{
		return false;
	}
	if (fields[0].empty() || fields[0][fields[0].size() - 1] != ':')
	{
		return false;
	}
	return true;
}

static void runRealFile(const char *path)
{
	std::ifstream file(path);
	if (!file.is_open())
	{
		printf("  [SKIP] 打不开 %s\n", path);
		return;
	}

	std::vector<std::string> lines;
	std::string line;
	while (std::getline(file, line))
	{
		lines.push_back(line);
	}

	/* 找 .symtab 段：它的下一行是表头，再往后才是符号 */
	size_t start = 0;
	bool found = false;
	for (size_t i = 0; i < lines.size(); ++i)
	{
		if (lines[i].find("'.symtab'") != std::string::npos)
		{
			start = i + 2;
			found = true;
			break;
		}
	}
	if (!found)
	{
		printf("  [FAIL] 没找到 '.symtab' 段\n");
		g_fail++;
		return;
	}

	ElfSymbolFilterStat stat;
	std::map<std::string, int> keptByName;
	std::map<std::string, int> bindCount;
	std::vector<std::string> keptNames;

	std::vector<std::string> fields;
	for (size_t i = start; i < lines.size(); ++i)
	{
		if (!splitSymbolLine(lines[i], fields))
		{
			continue;
		}

		const std::string &numText = fields[0];
		char *endPtr = nullptr;
		(void)strtol(numText.c_str(), &endPtr, 10);	/* 序号列合法性，不参与判定 */
		const unsigned long long address = strtoull(fields[1].c_str(), &endPtr, 16);
		const long long size = strtoll(fields[2].c_str(), &endPtr, 10);

		ElfSymbolView view;
		view.type = fields[3].c_str();
		view.bind = fields[4].c_str();
		view.ndx = fields[6].c_str();
		view.name = (fields.size() >= 8) ? fields[7].c_str() : "";
		view.address = address;
		view.size = size;

		ElfSymbolClass cls = elfClassifySymbol(view);
		if (cls == ElfSymKeep)
		{
			if (keptByName.find(view.name) != keptByName.end())
			{
				cls = ElfSymSkipDuplicate;
			}
			else
			{
				keptByName[view.name] = 1;
				bindCount[fields[4]]++;
				keptNames.push_back(view.name);
			}
		}
		elfCountSymbolClass(stat, cls);
	}

	printf("---- 真实数据筛选结果：%s\n", path);
	printf("     符号表条目 total      ：%d\n", stat.total);
	printf("     候选变量 keep         ：%d\n", stat.keep);
	printf("       GLOBAL             ：%d\n", bindCount["GLOBAL"]);
	printf("       LOCAL（static）    ：%d\n", bindCount["LOCAL"]);
	printf("       WEAK               ：%d\n", bindCount["WEAK"]);
	printf("    跳过明细：非 OBJECT %d / 无名字 %d / 未落段 %d / 宽度 0 %d\n",
		stat.notObject, stat.noName, stat.undefined, stat.zeroSize);
	printf("               C++ mangled %d / 版本后缀 %d / 带点 %d / 工具链 %d / 同名 %d\n",
		stat.cxxMangled, stat.versioned, stat.dottedName, stat.toolchain, stat.duplicate);
	printf("     分支之和 == total    ：%s\n",
		(stat.keep + stat.notObject + stat.noName + stat.undefined + stat.zeroSize
			+ stat.cxxMangled + stat.versioned + stat.dottedName + stat.toolchain
			+ stat.duplicate) == stat.total ? "是" : "否");

	if (stat.keep > 0)
	{
		printf("     候选前 5 个          ：");
		for (size_t i = 0; i < keptNames.size() && i < 5; ++i)
		{
			printf("%s ", keptNames[i].c_str());
		}
		printf("\n");
	}
}

int main(int argc, char **argv)
{
	printf("== ElfSymbolFilter 单测 ==\n");
	testNotObject();
	testNoName();
	testPlacement();
	testZeroSize();
	testCxxMangled();
	testVersioned();
	testDottedName();
	testToolchain();
	testLocalStaticKept();
	testLongName();
	testCountStat();
	testNames();

	if (argc > 1)
	{
		runRealFile(argv[1]);
	}

	printf("\n结果：%d 通过 / %d 失败\n", g_pass, g_fail);
	return g_fail == 0 ? 0 : 1;
}
