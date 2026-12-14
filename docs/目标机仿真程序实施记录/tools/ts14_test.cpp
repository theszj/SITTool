/*
 * ts14_test.cpp —— 0x09 固化（写镜像 + 校验）与 0x10/0x11 离线验证（g++ 真编译真跑）
 *
 * 覆盖 00 §7 TS14 的判据：
 *   A 正常分片：写盘逐字节一致、末片整包校验、CRC32 与源一致
 *   B 头校验：空片 / 超 1024 / 头长不符 / total=0 / 超容量 / 越界 / 片号与片数非法
 *   C 会话：重复片幂等、同片不同内容拒绝、片号 0 重发不截断后半段、乱序补齐
 *   D 写使能：关闭时第一片即失败且不留文件
 *   E 0x10 / 0x11 提案负载布局
 *   F 应答文本：成功恰为 "success"；失败以 "fail:" 开头且不含 "success"
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts14_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts14_test.cpp" \
 *     UMSim_Convert/TargetSim/TsSolidify.cpp \
 *     -IUMSim_Convert/TargetSim
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "TsSolidify.h"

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

static const char *kBIN = "ts14_flash.bin";
static const char *kMETA = "ts14_flash.meta";

static void putBE32(std::vector<uint8_t> &v, uint32_t x)
{
	v.push_back((uint8_t)(x >> 24));
	v.push_back((uint8_t)(x >> 16));
	v.push_back((uint8_t)(x >> 8));
	v.push_back((uint8_t)x);
}

static std::vector<uint8_t> makeFrag(const std::vector<uint8_t> &img, uint32_t total,
									 uint32_t offset, uint32_t dataLen,
									 uint32_t pktNo, uint32_t pktTotal, uint32_t base)
{
	(void)pktNo;
	(void)pktTotal;
	(void)base;

	std::vector<uint8_t> v;
	putBE32(v, total);
	putBE32(v, offset);
	putBE32(v, dataLen);
	for (uint32_t i = 0; i < dataLen && offset + i < img.size(); ++i)
	{
		v.push_back(img[offset + i]);
	}
	return v;
}

static std::string feed(SolidifySink &sink, const std::vector<uint8_t> &img,
						uint32_t pktNo, uint32_t pktTotal, uint32_t base,
						std::string *detail = NULL)
{
	const uint32_t total = (uint32_t)img.size();
	const uint32_t offset = pktNo * 1024u;
	uint32_t len = total - offset;
	if (len > 1024u)
	{
		len = 1024u;
	}

	const std::vector<uint8_t> p = makeFrag(img, total, offset, len, pktNo, pktTotal, base);
	return sink.onFragment(p.empty() ? NULL : &p[0], p.size(), pktNo, pktTotal, base, detail);
}

static bool readAll(const char *path, std::vector<uint8_t> &out)
{
	out.clear();
	FILE *f = fopen(path, "rb");
	if (f == NULL)
	{
		return false;
	}
	uint8_t buf[4096];
	size_t n = 0;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
	{
		out.insert(out.end(), buf, buf + n);
	}
	fclose(f);
	return true;
}

static bool fileExists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL)
	{
		return false;
	}
	fclose(f);
	return true;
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

static bool hasSuccessWord(const std::string &s)
{
	std::string lower;
	for (size_t i = 0; i < s.size(); ++i)
	{
		char c = s[i];
		lower.push_back((c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c);
	}
	return lower.find("success") != std::string::npos;
}

int main()
{
	remove(kBIN);
	remove(kMETA);

	/* 映像：2500 字节 = 1024 + 1024 + 452 */
	std::vector<uint8_t> img;
	for (int i = 0; i < 2500; ++i)
	{
		img.push_back((uint8_t)((i * 7 + 3) & 0xFF));
	}
	const uint32_t kBase = 0x00100000u;

	/* ==============================================================
	 * A 正常分片 + 整包校验
	 * ============================================================== */
	{
		SolidifySink sink;
		sink.setPaths(kBIN, kMETA);
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::string r0 = feed(sink, img, 0, 3, kBase);
		std::string r1 = feed(sink, img, 1, 3, kBase);
		std::string r2 = feed(sink, img, 2, 3, kBase);

		check("A1 三片均回 success", r0 == "success" && r1 == "success" && r2 == "success",
			  r0 + "/" + r1 + "/" + r2);
		check("A2 末片后标记完成", sink.stats().completed);
		check("A3 片数统计", sink.stats().fragments == 3,
			  "fragments=" + std::to_string(sink.stats().fragments));

		std::vector<uint8_t> file;
		const bool got = readAll(kBIN, file);
		check("A4 镜像文件存在", got);
		check("A5 长度 = totalBytes", got && file.size() == img.size(),
			  "size=" + std::to_string(file.size()));
		check("A6 逐字节与源一致", got && file.size() == img.size()
			  && memcmp(&file[0], &img[0], img.size()) == 0);

		check("A7 CRC32 与源一致",
			  sink.stats().crc32 == tsCrc32(&img[0], img.size()),
			  "crc=0x" + std::to_string(sink.stats().crc32));

		check("A8 生成 .meta", fileExists(kMETA));
	}

	/* ==============================================================
	 * B 头校验
	 * ============================================================== */
	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 100);
		putBE32(p, 0);
		putBE32(p, 0);			/* dataLen=0 */
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 1, kBase);
		check("B1 dataLen=0 → fail", r == "fail:empty_payload", r);
		check("B2 失败文案不含 success", !hasSuccessWord(r), r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 2000);
		putBE32(p, 0);
		putBE32(p, 1025);		/* 超上限 */
		p.resize(12 + 1025, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 2, kBase);
		check("B3 dataLen>1024 → fail", r == "fail:data_too_big", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 100);
		putBE32(p, 0);
		putBE32(p, 10);			/* 头说 10，实际只给 4 */
		p.resize(12 + 4, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 1, kBase);
		check("B4 头长与实收不符 → fail", r == "fail:len_mismatch", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 0);
		putBE32(p, 0);
		putBE32(p, 4);
		p.resize(16, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 1, kBase);
		check("B5 total=0 → fail", r == "fail:zero_total", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 1024);		/* 容量只有 1 KB */

		std::vector<uint8_t> p;
		putBE32(p, 4096);
		putBE32(p, 0);
		putBE32(p, 1024);
		p.resize(12 + 1024, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 4, kBase);
		check("B6 超容量 → fail", r == "fail:over_capacity", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 1000);
		putBE32(p, 900);		/* 900+200 > 1000 */
		putBE32(p, 200);
		p.resize(12 + 200, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 1, kBase);
		check("B7 越界 → fail", r == "fail:out_of_range", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 100);
		putBE32(p, 0);
		putBE32(p, 4);
		p.resize(16, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 3, 3, kBase);
		check("B8 片号 >= 总片数 → fail", r == "fail:bad_frag_no", r);
	}

	{
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> p;
		putBE32(p, 100);
		putBE32(p, 0);
		putBE32(p, 4);
		p.resize(16, 0);
		const std::string r = sink.onFragment(&p[0], p.size(), 0, 9, kBase);	/* 片数应为 1 */
		check("B9 片数与 total 不自洽 → fail", r == "fail:frag_total_mismatch", r);
	}

	{
		/* 片号与偏移不一致：只告警，仍按 offset 写。
		   用 2048 B 两片，故意把片号对调（pktNo=1 写偏移 0，pktNo=0 写偏移 1024）。 */
		SolidifySink sink;
		sink.setPaths("ts14_b.bin", "ts14_b.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		std::vector<uint8_t> img2;
		for (int i = 0; i < 2048; ++i)
		{
			img2.push_back((uint8_t)((i * 3 + 1) & 0xFF));
		}

		std::vector<uint8_t> p1 = makeFrag(img2, 2048, 0, 1024, 1, 2, kBase);
		std::string d1;
		const std::string r1 = sink.onFragment(&p1[0], p1.size(), 1, 2, kBase, &d1);
		check("B10 偏移≠片号×1024 只告警", r1 == "success" && d1 == "offset_ne_pktno_x1024", d1);

		std::vector<uint8_t> p2 = makeFrag(img2, 2048, 1024, 1024, 0, 2, kBase);
		std::string d2;
		const std::string r2 = sink.onFragment(&p2[0], p2.size(), 0, 2, kBase, &d2);

		std::vector<uint8_t> file;
		readAll("ts14_b.bin", file);
		check("B11 仍按 offset 写且整包正确",
			  r2 == "success" && sink.stats().completed
			  && file.size() == 2048 && memcmp(&file[0], &img2[0], 2048) == 0);
	}

	/* ==============================================================
	 * C 会话：重复片 / 冲突 / 片 0 重发 / 乱序
	 * ============================================================== */
	{
		SolidifySink sink;
		sink.setPaths(kBIN, kMETA);
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		feed(sink, img, 0, 3, kBase);
		feed(sink, img, 1, 3, kBase);
		const uint32_t before = sink.stats().fragments;

		const std::string dup = feed(sink, img, 1, 3, kBase);
		check("C1 重复片（同内容）幂等", dup == "success" && sink.stats().fragments == before,
			  dup);

		/* 非片 0 的同片不同内容：真冲突，拒绝 */
		std::vector<uint8_t> bad = img;
		bad[1024] = (uint8_t)(bad[1024] ^ 0xFF);
		const std::string conflict = feed(sink, bad, 1, 3, kBase);
		check("C2 同一偏移两份内容 → fail", conflict == "fail:dup_mismatch", conflict);

		/* 片 0 内容变了 = 新一次固化（同长度同基址，上一次可能被取消）→ 重开会话 */
		bad[0] = (uint8_t)(bad[0] ^ 0xFF);
		const std::string restart = feed(sink, bad, 0, 3, kBase);
		check("C8 片 0 内容变 → 视为新一次固化", restart == "success"
			  && sink.stats().fragments == 1 && !sink.stats().completed, restart);
	}

	{
		/* 乱序：先 2 再 0 再 1，收齐时校验 */
		SolidifySink sink;
		sink.setPaths("ts14_c.bin", "ts14_c.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		const std::string r2 = feed(sink, img, 2, 3, kBase);
		const std::string r0 = feed(sink, img, 0, 3, kBase);
		check("C3 乱序前两片也回 success", r2 == "success" && r0 == "success");

		const std::string r1 = feed(sink, img, 1, 3, kBase);
		check("C4 补齐最后一片才完成校验", r1 == "success" && sink.stats().completed);

		std::vector<uint8_t> file;
		readAll("ts14_c.bin", file);
		check("C5 乱序写入内容仍正确", file.size() == img.size()
			  && memcmp(&file[0], &img[0], img.size()) == 0);
	}

	{
		/* 完成后再次从片 0 开始（第二次固化）：应开新会话 */
		SolidifySink sink;
		sink.setPaths("ts14_d.bin", "ts14_d.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);
		feed(sink, img, 0, 3, kBase);
		feed(sink, img, 1, 3, kBase);
		feed(sink, img, 2, 3, kBase);

		std::vector<uint8_t> img2(1200, 0x5A);
		const std::string r = feed(sink, img2, 0, 2, kBase);
		check("C6 完成后片 0 重开新会话", r == "success" && !sink.stats().completed);

		std::vector<uint8_t> file;
		readAll("ts14_d.bin", file);
		check("C7 新会话已截断旧镜像", file.size() == 1024u,
			  "size=" + std::to_string(file.size()));
	}

	/* ==============================================================
	 * D 写使能
	 * ============================================================== */
	{
		remove("ts14_e.bin");
		SolidifySink sink;
		sink.setPaths("ts14_e.bin", "ts14_e.meta");
		sink.setWriteEnabled(false);

		const std::string r = feed(sink, img, 0, 3, kBase);
		check("D1 写使能低 → 第一片失败", r == "fail:write_disabled", r);

		std::vector<uint8_t> file;
		check("D2 写使能低不产生镜像", !readAll("ts14_e.bin", file));
	}

	/* ==============================================================
	 * E 0x10 / 0x11（草案 v0：文本）
	 * ============================================================== */
	{
		SolidifySink sink;
		sink.setFlash(0x00100000u, 0x00400000u);

		const std::string a = sink.buildAddrQueryText();
		check("E1 0x10 = ADDR:0x00100000", a == "ADDR:0x00100000", a);

		const std::string b = sink.buildSpaceInfoText();
		check("E2 0x11 = SPACE:base,capacity",
			  b == "SPACE:base=0x00100000,capacity=0x00400000", b);
		check("E3 应答是纯 ASCII", !hasNonAscii(a) && !hasNonAscii(b));

		sink.setFlash(0x00200000u, 0x00080000u);
		const std::string a2 = sink.buildAddrQueryText();
		const std::string b2 = sink.buildSpaceInfoText();
		check("E4 换基址后 0x10 跟着变", a2 == "ADDR:0x00200000", a2);
		check("E5 换容量后 0x11 跟着变",
			  b2 == "SPACE:base=0x00200000,capacity=0x00080000", b2);
	}

	/* ==============================================================
	 * F 应答文本
	 * ============================================================== */
	{
		SolidifySink sink;
		sink.setPaths("ts14_f.bin", "ts14_f.meta");
		sink.setFlash(kBase, 4u * 1024u * 1024u);

		const std::string ok = feed(sink, img, 0, 3, kBase);
		check("F1 成功文本恰为 success", ok == "success", ok);

		std::vector<uint8_t> p;
		putBE32(p, 100);
		putBE32(p, 0);
		putBE32(p, 0);
		const std::string bad = sink.onFragment(&p[0], p.size(), 0, 1, kBase);
		check("F2 失败文本以 fail: 开头", bad.compare(0, 5, "fail:") == 0, bad);
		check("F3 失败文本不含 success", !hasSuccessWord(bad), bad);
	}

	remove(kBIN);
	remove(kMETA);
	remove("ts14_b.bin");
	remove("ts14_b.meta");
	remove("ts14_c.bin");
	remove("ts14_c.meta");
	remove("ts14_d.bin");
	remove("ts14_d.meta");
	remove("ts14_e.bin");
	remove("ts14_e.meta");
	remove("ts14_f.bin");
	remove("ts14_f.meta");

	printf("\nTS14 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
