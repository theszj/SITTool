/*
 * ts13_test.cpp —— 0x08 构型解析与应答离线验证（g++ 真编译真跑，不依赖 Qt）
 *
 * 覆盖 00 §7 TS13 的判据：
 *   A 前缀校验、逗号拆分、空白裁剪、空项丢弃
 *   B 期望名单：未配置 = 全接受；大小写不敏感；不在名单 → 失败
 *   C 应答文本：成功回全名单 + ",OK"；失败只回坏名 + ",FAILED"；无中文、失败不含 "OK"
 *   D 上限：条数/长度超限 → truncated 且按失败处理
 *   E 一步到位 handleStructureRequest 与分段调用一致
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts13_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts13_test.cpp" \
 *     UMSim_Convert/TargetSim/TsStructure.cpp \
 *     -IUMSim_Convert/TargetSim
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "TsStructure.h"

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

static bool hasNonAscii(const std::string &s)
{
	for (size_t i = 0; i < s.size(); ++i)
	{
		if ((unsigned char)s[i] > 0x7F)
		{
			return true;
		}
	}
	return false;
}

static bool containsNoCase(const std::string &s, const char *needle)
{
	const size_t n = strlen(needle);
	if (n == 0 || s.size() < n)
	{
		return false;
	}
	for (size_t i = 0; i + n <= s.size(); ++i)
	{
		bool same = true;
		for (size_t k = 0; k < n && same; ++k)
		{
			char a = s[i + k];
			char b = needle[k];
			if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
			same = (a == b);
		}
		if (same)
		{
			return true;
		}
	}
	return false;
}

int main()
{
	/* ==============================================================
	 * A 解析
	 * ============================================================== */
	{
		const char *p = "ELFStructure:FCC1CPU1.elf,FCC2CPU1.elf";
		StructureResult r;
		std::string why;
		const bool ok = parseStructureRequest(p, strlen(p), r, &why);
		check("A1 前缀正确 → 解析成功", ok && r.prefixOk);
		check("A2 拆出 2 个名字", r.received.size() == 2,
			  "n=" + std::to_string(r.received.size()));
		check("A3 名字顺序保持", r.received[0] == "FCC1CPU1.elf" && r.received[1] == "FCC2CPU1.elf");
	}

	{
		/* 空白与空项：", b.elf ,, c.elf," */
		const char *p = "ELFStructure:  a.elf , b.elf ,, c.elf,";
		StructureResult r;
		const bool ok = parseStructureRequest(p, strlen(p), r, NULL);
		check("A4 去首尾空白并丢空项",
			  ok && r.received.size() == 3
			  && r.received[0] == "a.elf" && r.received[1] == "b.elf" && r.received[2] == "c.elf");
	}

	{
		const char *p = "ELFStructure:";
		StructureResult r;
		const bool ok = parseStructureRequest(p, strlen(p), r, NULL);
		check("A5 只有前缀 → 解析成功但列表为空", ok && r.prefixOk && r.listEmpty);
	}

	{
		StructureResult r;
		std::string why;
		const bool ok = parseStructureRequest("BAD:a.elf", 9, r, &why);
		check("A6 前缀不符 → 拒绝", !ok && !r.prefixOk);
		check("A7 拒绝时给出原因", !why.empty(), why);
	}

	{
		StructureResult r;
		check("A8 空负载 → 拒绝", !parseStructureRequest("", 0, r, NULL));
		check("A9 空指针 → 拒绝", !parseStructureRequest(NULL, 5, r, NULL));
	}

	/* ==============================================================
	 * B 期望名单
	 * ============================================================== */
	{
		std::vector<std::string> expected;		/* 空 = 全接受 */
		StructureResult r;
		handleStructureRequest("ELFStructure:any.elf", strlen("ELFStructure:any.elf"), expected, r, NULL);
		check("B1 未配置期望 → 全接受", r.ok && r.unexpected.empty());
	}

	{
		std::vector<std::string> expected;
		expected.push_back("FCC1CPU1.elf");
		expected.push_back("FCC2CPU1.elf");

		StructureResult r;
		const std::string reply = handleStructureRequest(
			"ELFStructure:fcc1cpu1.ELF,FCC2CPU1.elf", strlen("ELFStructure:fcc1cpu1.ELF,FCC2CPU1.elf"), expected, r, NULL);
		check("B2 大小写不敏感 → 通过", r.ok, reply);
	}

	{
		std::vector<std::string> expected;
		expected.push_back("FCC1CPU1.elf");

		StructureResult r;
		const std::string reply = handleStructureRequest(
			"ELFStructure:FCC1CPU1.elf,BAD.elf", strlen("ELFStructure:FCC1CPU1.elf,BAD.elf"), expected, r, NULL);
		check("B3 一个不在名单 → 失败", !r.ok);
		check("B4 只记坏名", r.unexpected.size() == 1 && r.unexpected[0] == "BAD.elf");
		check("B5 失败应答只含坏名", reply == "ELFStructure:BAD.elf,FAILED", reply);
	}

	/* ==============================================================
	 * C 应答文本
	 * ============================================================== */
	{
		std::vector<std::string> expected;
		StructureResult r;
		const std::string reply = handleStructureRequest(
			"ELFStructure:a.elf,b.elf", strlen("ELFStructure:a.elf,b.elf"), expected, r, NULL);
		check("C1 成功回全名单 + ,OK", reply == "ELFStructure:a.elf,b.elf,OK", reply);
		check("C2 成功应答是纯 ASCII", !hasNonAscii(reply));
	}

	{
		StructureResult r;
		const std::string reply = handleStructureRequest("BAD", strlen("BAD"), std::vector<std::string>(), r, NULL);
		check("C3 前缀错 → ELFStructure:,FAILED", reply == "ELFStructure:,FAILED", reply);
		check("C4 失败应答不含 OK（上位机按 contains 判）", !containsNoCase(reply, "OK"), reply);
	}

	{
		StructureResult r;
		const std::string reply = handleStructureRequest("ELFStructure:", strlen("ELFStructure:"), std::vector<std::string>(), r, NULL);
		check("C5 空列表 → FAILED", reply == "ELFStructure:,FAILED", reply);
	}

	/* ==============================================================
	 * D 上限
	 * ============================================================== */
	{
		std::string p = "ELFStructure:";
		for (int i = 0; i < kStructMaxNames + 1; ++i)
		{
			if (i != 0)
			{
				p += ",";
			}
			p += "f" + std::to_string(i) + ".elf";
		}

		StructureResult r;
		const std::string reply = handleStructureRequest(p.c_str(), p.size(),
														 std::vector<std::string>(), r, NULL);
		check("D1 超条数上限 → truncated", r.truncated);
		check("D2 超上限按失败处理", !r.ok && reply.find("FAILED") != std::string::npos, reply);
		check("D3 收到条数被截到上限", r.received.size() == (size_t)kStructMaxNames,
			  "n=" + std::to_string(r.received.size()));
	}

	{
		std::string longName((size_t)kStructMaxNameLen + 1, 'x');
		const std::string p = "ELFStructure:" + longName;

		StructureResult r;
		handleStructureRequest(p.c_str(), p.size(), std::vector<std::string>(), r, NULL);
		check("D4 单名超长 → truncated", r.truncated);
		check("D5 单名被截到上限", r.received.size() == 1
			  && r.received[0].size() == (size_t)kStructMaxNameLen);
	}

	{
		/* 名字条数/长度都在限内，但拼起来超过应答总长（400 B）→ 按失败回空名单 */
		std::string p = "ELFStructure:";
		for (int i = 0; i < 20; ++i)
		{
			if (i != 0)
			{
				p += ",";
			}
			p += std::string(18, 'a') + std::to_string(i % 10) + ".elf";
		}

		StructureResult r;
		const std::string reply = handleStructureRequest(p.c_str(), p.size(),
														 std::vector<std::string>(), r, NULL);
		check("D6 应答总长超限 → truncated", r.truncated);
		check("D7 超长时回空名单 + FAILED", reply == "ELFStructure:,FAILED", reply);
	}

	/* ==============================================================
	 * E 一步到位与分段一致
	 * ============================================================== */
	{
		std::vector<std::string> expected;
		expected.push_back("a.elf");

		const char *p = "ELFStructure:a.elf";
		StructureResult r1;
		const std::string reply1 = handleStructureRequest(p, strlen(p), expected, r1, NULL);

		StructureResult r2;
		parseStructureRequest(p, strlen(p), r2, NULL);
		verifyStructureExpected(expected, r2);
		const std::string reply2 = buildStructureReply(r2);

		check("E1 一步到位与分段结果一致", reply1 == reply2 && r1.ok == r2.ok, reply1);
		check("E2 成功时不误报坏名", r1.ok && r1.unexpected.empty()
			  && reply1 == "ELFStructure:a.elf,OK", reply1);
	}

	printf("\nTS13 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
