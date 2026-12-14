#ifndef TS_SOLIDIFY_H
#define TS_SOLIDIFY_H

/*
 * TsSolidify.h —— 0x09 固化（写镜像 + 校验）与 0x10/0x11 空间查询（TS14，纯 C++，无 Qt）
 *
 * 协议（00 §4 命令表 / 03 表 8）：
 *   0x09 负载 = 12 B 头（totalBytes u32 + offset u32 + dataLen u32，大端）+ data(≤1024)
 *        帧内 pktNo = 片号（0 基）、pktTotal = 总片数、addr = 固化基址
 *   应答 = 文本 "success"（本片已落盘）或 "fail:<ASCII 原因>"
 *
 * 三条硬约束：
 *   1) 应答里**不能出现 "success" 的子串**（上位机 MulticastThreadWork::CmdSolidify 用
 *      contains("success") 判成功），失败文案统一 "fail:xxx"。
 *   2) **不从 totalBytes 推偏移**：offset 以头里为准；`offset != pktNo*1024` 只告警不拒绝
 *      （上位机的片号与偏移理论一致，但协议没把两者绑死）。
 *   3) 镜像文件**按映像内偏移写**（文件偏移 = offset），这样文件内容与源 bin 逐字节一致，
 *      可以直接 md5 对比；固化基址记在 .meta 里，不拿地址当文件偏移。
 *      （00 §7 写的"按 addr+offset 写"指的是 flash 地址；若真按地址写，文件会带 1 MB 前的空洞，
 *       MD5 永远对不上源文件，判据自相矛盾。）
 *
 * 本文件不 include proto_def.h：命令字只在 .cpp / TsInstance 里引用。
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace ts
{

/* 单片数据上限（与上位机 SolidifyFlow::kMaxDataPerFrag 同值） */
enum { kSolidifyMaxData = 1024 };
enum { kSolidifyHeaderLen = 12 };

/* 仿真约定的 flash 参数（0x11 文本里回的就是这两个数；字段未冻结，草案 v0） */
enum
{
	kFlashBaseDefault = 0x00100000,
	kFlashCapacityDefault = 4 * 1024 * 1024
};

struct SolidifyStats
{
	uint32_t fragments;		/* 已成功写入的片数（本次会话） */
	uint32_t totalBytes;	/* 本次映像总字节数 */
	uint32_t capacity;		/* 目标可用空间 */
	uint32_t crc32;			/* 整包校验值（末片到达时算） */
	bool     lastOk;		/* 最近一片是否成功 */
	bool     completed;		/* 本次映像是否已完整校验通过 */

	SolidifyStats();
	void reset();
};

class SolidifySink
{
public:
	SolidifySink();
	~SolidifySink();

	/* binPath / metaPath：通常 <flashDir>/flash_cpuN.bin 与 .meta。
	   setPaths 会关掉上一次会话（不删文件）。 */
	void setPaths(const std::string &binPath, const std::string &metaPath);
	void setFlash(uint32_t base, uint32_t capacity);
	void setWriteEnabled(bool on) { m_writeEnabled = on; }
	bool writeEnabled() const { return m_writeEnabled; }

	/* 收到一片：写盘 + （末片时）整包校验，返回应答文本。
	   detail 非空时写英文原因码/说明，供调用方打日志。 */
	std::string onFragment(const uint8_t *payload, size_t len,
						   uint32_t pktNo, uint32_t pktTotal, uint32_t baseAddr,
						   std::string *detail = NULL);

	/* 0x10 地址查询（草案 v0，文本）："ADDR:0x00100000"
	   0x11 空间信息（草案 v0，文本）："SPACE:base=0x00100000,capacity=0x00400000"
	   为什么先文本：字段未冻结（03 §3.9），二进制在日志里只是一串 hex，
	   连"有没有回复"都不直观；文本可以直接在控制台读。
	   飞控方给出正式字段后再换成二进制并同步上位机解析。 */
	std::string buildAddrQueryText() const;
	std::string buildSpaceInfoText() const;

	void resetSession();

	const SolidifyStats &stats() const { return m_stats; }
	uint32_t base() const { return m_base; }
	uint32_t capacity() const { return m_capacity; }

private:
	void closeFile();
	bool openForWrite();			/* 会截断（新会话） */
	bool startSession(uint32_t total, uint32_t fragTotal, uint32_t baseAddr);
	bool readBackEquals(uint32_t offset, const uint8_t *data, uint32_t len);
	bool verifyWholeImage(std::string *detail);
	uint32_t crc32OfFile();
	void writeMeta();

private:
	std::string m_binPath;
	std::string m_metaPath;
	uint32_t m_base;
	uint32_t m_capacity;
	bool m_writeEnabled;

	bool m_open;
	uint32_t m_total;
	uint32_t m_fragTotal;
	uint32_t m_baseAddr;
	std::vector<uint8_t> m_covered;	/* 每片是否已写（下标 = pktNo） */
	FILE *m_file;

	SolidifyStats m_stats;
};

/* CRC32（IEEE 802.3，poly 0xEDB88320）：给末片整包校验用，同时打进 .meta 便于人工比对 */
uint32_t tsCrc32(const uint8_t *data, size_t len, uint32_t seed = 0);

} /* namespace ts */

#endif /* TS_SOLIDIFY_H */
