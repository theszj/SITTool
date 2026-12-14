/*
 * test_solidify_preset.cpp —— 固化配置表文本读写离线验证（g++ 真编译真跑）
 *
 * 覆盖 SolidifyPresetIo：
 *   A 解析：v2 三段 / 空行 / CRLF / v1 两段跳过 / 四段坏行 / 空 CPU / 超长字段 / 地址可空
 *   B 序列化：格式、空 CPU 不写、往返一致、UTF-8 中文路径
 *   C 混合文件：有效行与坏行共存时的计数
 *
 * 编译（仓库根目录）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o test_solidify_preset.exe \
 *     "docs/上位机实施记录/tools/test_solidify_preset.cpp" \
 *     SITTool/data/SolidifyPresetIo.cpp -ISITTool/data
 */

#include <stdio.h>

#include <string>
#include <vector>

#include "SolidifyPresetIo.h"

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

int main()
{
	/* ==============================================================
	 * A 解析
	 * ============================================================== */
	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		const bool ok = parseSolidifyPresetText(
			"FCC1CPU1>>E:/bin/a.bin>>0x00100000\n", v, &skipped);

		check("A1 三段行解析成功", ok && v.size() == 1 && skipped == 0,
			  "n=" + std::to_string(v.size()));
		check("A2 字段原样保留", v.size() == 1
			  && v[0].cpu == "FCC1CPU1"
			  && v[0].binPath == "E:/bin/a.bin"
			  && v[0].addrText == "0x00100000");
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText(
			"  FCC1CPU1 >> E:/bin/a.bin >> 0x00100000 \r\n"
			"\r\n"
			"FCC1CPU2>>E:/bin/b.bin>>0x00200000\r\n", v, &skipped);

		check("A3 去空白 + 忽略空行", v.size() == 2 && skipped == 0,
			  "n=" + std::to_string(v.size()));
		check("A4 去空白后字段干净",
			  v.size() == 2 && v[0].cpu == "FCC1CPU1"
			  && v[0].binPath == "E:/bin/a.bin" && v[0].addrText == "0x00100000");
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText("E:/bin/a.bin>>0x00100000\n", v, &skipped);
		check("A5 v1 两段行被跳过并计数", v.empty() && skipped == 1,
			  "skipped=" + std::to_string(skipped));
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText("a>>b>>c>>d\n", v, &skipped);
		check("A6 四段坏行被跳过", v.empty() && skipped == 1);
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText(">>E:/bin/a.bin>>0x00100000\n", v, &skipped);
		check("A7 CPU 为空被跳过", v.empty() && skipped == 1);
	}

	{
		std::string longField((size_t)kSolidifyPresetMaxField + 1, 'x');
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText("FCC1CPU1>>" + longField + ">>0x1\n", v, &skipped);
		check("A8 超长字段被跳过", v.empty() && skipped == 1);
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText("FCC1CPU1>>E:/bin/a.bin>>\n", v, &skipped);
		check("A9 地址可空（尚未查询）", v.size() == 1 && v[0].addrText.empty() && skipped == 0);
	}

	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		const bool ok = parseSolidifyPresetText("", v, &skipped);
		check("A10 空文本 → 0 条且不算坏行", ok && v.empty() && skipped == 0);
	}

	/* ==============================================================
	 * B 序列化
	 * ============================================================== */
	{
		std::vector<SolidifyPresetEntry> v;
		SolidifyPresetEntry e;
		e.cpu = "FCC1CPU1";
		e.binPath = "E:/bin/a.bin";
		e.addrText = "0x00100000";
		v.push_back(e);

		check("B1 序列化格式", buildSolidifyPresetText(v)
			  == "FCC1CPU1>>E:/bin/a.bin>>0x00100000\n",
			  buildSolidifyPresetText(v));
	}

	{
		std::vector<SolidifyPresetEntry> v;
		SolidifyPresetEntry empty;
		empty.binPath = "x";
		empty.addrText = "y";
		v.push_back(empty);

		check("B2 空 CPU 不写出", buildSolidifyPresetText(v).empty());
	}

	{
		std::vector<SolidifyPresetEntry> in;
		SolidifyPresetEntry e1;
		e1.cpu = "FCC1CPU1"; e1.binPath = "E:/bin/a.bin"; e1.addrText = "0x00100000";
		SolidifyPresetEntry e2;
		e2.cpu = "FCC2CPU2"; e2.binPath = "E:/bin/b.bin"; e2.addrText = "";
		in.push_back(e1);
		in.push_back(e2);

		const std::string text = buildSolidifyPresetText(in);
		std::vector<SolidifyPresetEntry> out;
		int skipped = -1;
		parseSolidifyPresetText(text, out, &skipped);

		check("B3 往返一致", out.size() == in.size() && skipped == 0
			  && out[0].cpu == in[0].cpu && out[0].binPath == in[0].binPath
			  && out[1].addrText.empty());
	}

	{
		/* 中文路径：按 UTF-8 字节原样往返，不做任何转码 */
		std::vector<SolidifyPresetEntry> v;
		SolidifyPresetEntry e;
		e.cpu = "FCC1CPU1";
		e.binPath = "E:/\xE5\x9B\xBA\xE5\x8C\x96\xE6\xB5\x8B\xE8\xAF\x95/a.bin";
		e.addrText = "0x00100000";
		v.push_back(e);

		const std::string text = buildSolidifyPresetText(v);
		std::vector<SolidifyPresetEntry> out;
		parseSolidifyPresetText(text, out, NULL);
		check("B4 UTF-8 中文路径往返", out.size() == 1 && out[0].binPath == e.binPath);
	}

	/* ==============================================================
	 * C 混合文件
	 * ============================================================== */
	{
		std::vector<SolidifyPresetEntry> v;
		int skipped = -1;
		parseSolidifyPresetText(
			"E:/old/a.bin>>0x00100000\n"			/* v1：跳过 */
			"FCC1CPU1>>E:/bin/a.bin>>0x00100000\n"	/* 有效 */
			"garbage line without delimiter\n"		/* 坏行：跳过 */
			"FCC1CPU2>>E:/bin/b.bin>>\n",			/* 有效，地址空 */
			v, &skipped);

		check("C1 混合文件只留有效行", v.size() == 2, "n=" + std::to_string(v.size()));
		check("C2 坏行计数正确", skipped == 2, "skipped=" + std::to_string(skipped));
	}

	{
		std::vector<SolidifyPresetEntry> v;
		parseSolidifyPresetText("FCC1CPU1>>E:/a.bin>>0x1", v, NULL);	/* 末尾无换行 */
		check("C3 末尾无换行也能解析", v.size() == 1 && v[0].addrText == "0x1");
	}

	printf("\nSolidifyPresetIo test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
