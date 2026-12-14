#include "TsSolidify.h"

#include <string.h>

namespace ts
{

namespace
{

uint32_t readBE32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
		 | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

uint32_t g_crcTable[256];
bool g_crcTableReady = false;

void ensureCrcTable()
{
	if (g_crcTableReady)
	{
		return;
	}
	for (uint32_t i = 0; i < 256; ++i)
	{
		uint32_t c = i;
		for (int k = 0; k < 8; ++k)
		{
			c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
		}
		g_crcTable[i] = c;
	}
	g_crcTableReady = true;
}

/* ASCII 原因码（上线文本，不含中文；也保证不含 "success"） */
const char *const kFailPrefix = "fail:";

} /* namespace */

SolidifyStats::SolidifyStats()
{
	reset();
}

void SolidifyStats::reset()
{
	fragments = 0;
	totalBytes = 0;
	capacity = 0;
	crc32 = 0;
	lastOk = false;
	completed = false;
}

uint32_t tsCrc32(const uint8_t *data, size_t len, uint32_t seed)
{
	ensureCrcTable();
	uint32_t c = ~seed;
	for (size_t i = 0; i < len; ++i)
	{
		c = g_crcTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
	}
	return ~c;
}

/* ------------------------------------------------------------------
 * 会话
 * ------------------------------------------------------------------ */

SolidifySink::SolidifySink()
	: m_base(kFlashBaseDefault)
	, m_capacity(kFlashCapacityDefault)
	, m_writeEnabled(true)
	, m_open(false)
	, m_total(0)
	, m_fragTotal(0)
	, m_baseAddr(0)
	, m_file(NULL)
{
	m_stats.capacity = m_capacity;
}

SolidifySink::~SolidifySink()
{
	closeFile();
}

void SolidifySink::setPaths(const std::string &binPath, const std::string &metaPath)
{
	closeFile();
	m_binPath = binPath;
	m_metaPath = metaPath;
	m_open = false;
	m_total = 0;
	m_fragTotal = 0;
	m_baseAddr = 0;
	m_covered.clear();
	m_stats.reset();
	m_stats.capacity = m_capacity;
}

void SolidifySink::setFlash(uint32_t base, uint32_t capacity)
{
	m_base = base;
	m_capacity = (capacity == 0) ? (uint32_t)kFlashCapacityDefault : capacity;
	m_stats.capacity = m_capacity;
}

void SolidifySink::closeFile()
{
	if (m_file != NULL)
	{
		fflush(m_file);
		fclose(m_file);
		m_file = NULL;
	}
}

bool SolidifySink::openForWrite()
{
	if (m_file != NULL)
	{
		return true;
	}
	if (m_binPath.empty())
	{
		return false;
	}
	m_file = fopen(m_binPath.c_str(), "w+b");		/* 新会话：截断旧镜像 */
	return (m_file != NULL);
}

bool SolidifySink::startSession(uint32_t total, uint32_t fragTotal, uint32_t baseAddr)
{
	closeFile();

	m_open = false;
	m_total = total;
	m_fragTotal = fragTotal;
	m_baseAddr = baseAddr;
	m_covered.assign((size_t)fragTotal, 0);

	m_stats.reset();
	m_stats.capacity = m_capacity;
	m_stats.totalBytes = total;

	if (!openForWrite())
	{
		return false;
	}

	m_open = true;
	return true;
}

void SolidifySink::resetSession()
{
	closeFile();
	m_open = false;
	m_total = 0;
	m_fragTotal = 0;
	m_baseAddr = 0;
	m_covered.clear();
	m_stats.reset();
	m_stats.capacity = m_capacity;
}

/* ------------------------------------------------------------------
 * 收一片
 * ------------------------------------------------------------------ */

std::string SolidifySink::onFragment(const uint8_t *payload, size_t len,
									 uint32_t pktNo, uint32_t pktTotal, uint32_t baseAddr,
									 std::string *detail)
{
	if (detail != NULL)
	{
		detail->clear();
	}

	const std::string failPrefix(kFailPrefix);
	auto failCode = [&](const char *code) -> std::string {
		if (detail != NULL)
		{
			*detail = code;
		}
		m_stats.lastOk = false;
		return failPrefix + code;
	};

	if (!m_writeEnabled)
	{
		return failCode("write_disabled");		/* DIF_FLASH_WR_EN 低（TS15 接 DI） */
	}

	if (payload == NULL || len < (size_t)kSolidifyHeaderLen)
	{
		return failCode("short_header");
	}

	const uint32_t total = readBE32(payload);
	const uint32_t offset = readBE32(payload + 4);
	const uint32_t dataLen = readBE32(payload + 8);

	if ((size_t)dataLen + (size_t)kSolidifyHeaderLen != len)
	{
		return failCode("len_mismatch");		/* 头里的 dataLen 与实收字节数不符 */
	}
	if (dataLen == 0)
	{
		return failCode("empty_payload");
	}
	if (dataLen > (uint32_t)kSolidifyMaxData)
	{
		return failCode("data_too_big");
	}
	if (total == 0)
	{
		return failCode("zero_total");
	}
	if (total > m_capacity)
	{
		return failCode("over_capacity");
	}
	if (offset > total || dataLen > total - offset)
	{
		return failCode("out_of_range");
	}
	if (pktTotal == 0 || pktTotal > 1000000u)
	{
		return failCode("bad_frag_total");
	}
	if (pktNo >= pktTotal)
	{
		return failCode("bad_frag_no");
	}
	if (pktTotal != (total + (uint32_t)kSolidifyMaxData - 1u) / (uint32_t)kSolidifyMaxData)
	{
		return failCode("frag_total_mismatch");	/* 片数与 total 不自洽 */
	}

	/* 片号与偏移的关系只告警（协议没绑死；offset 才是权威） */
	if (offset != pktNo * (uint32_t)kSolidifyMaxData && detail != NULL)
	{
		*detail = "offset_ne_pktno_x1024";
	}

	/* 新会话的判定：
	   · 没有进行中的会话 → 新建；
	   · 总量/基址/片数变了 → 新建（上一次没收完就重来）；
	   · 上一轮已经校验完成，又从片 0 开始 → 新建（第二次固化）。
	   注意**不能**"只要 pktNo==0 就重建"：ack 丢失时上位机会重发片 0，
	   那样会把已写好的后半段截掉。 */
	const bool sameSession = m_open && total == m_total
							 && baseAddr == m_baseAddr && m_fragTotal == pktTotal;
	if (!sameSession || (pktNo == 0 && m_stats.completed))
	{
		if (!startSession(total, pktTotal, baseAddr))
		{
			return failCode("open_failed");
		}
	}

	/* 重复片：内容一致 → 幂等成功（ack 丢了会重发）；不一致 → 看片号：
	   · 片 0 不一致 = 新一次固化（同长度同基址的上一次可能被中途取消）→ 重开会话；
	   · 其它片不一致 = 真冲突（同一偏移两份内容）→ 拒绝，别把镜像写花。 */
	if (m_covered[(size_t)pktNo] != 0)
	{
		if (readBackEquals(offset, payload + kSolidifyHeaderLen, dataLen))
		{
			m_stats.lastOk = true;
			return std::string("success");
		}

		if (pktNo != 0)
		{
			return failCode("dup_mismatch");
		}

		if (!startSession(total, pktTotal, baseAddr))
		{
			return failCode("open_failed");
		}
		/* 落到下面正常写入 */
	}

	if (m_file == NULL)
	{
		return failCode("no_file");
	}

	if (fseek(m_file, (long)offset, SEEK_SET) != 0)
	{
		return failCode("seek_failed");
	}
	if (fwrite(payload + kSolidifyHeaderLen, 1, (size_t)dataLen, m_file) != (size_t)dataLen)
	{
		return failCode("write_failed");
	}
	if (fflush(m_file) != 0)
	{
		return failCode("flush_failed");
	}

	m_covered[(size_t)pktNo] = 1;
	++m_stats.fragments;
	m_stats.lastOk = true;

	/* 收齐才做整包校验（正常是按序到达；乱序也能在补齐的那一片触发） */
	if (m_stats.fragments >= m_fragTotal)
	{
		std::string why;
		if (!verifyWholeImage(&why))
		{
			if (detail != NULL)
			{
				*detail = why;
			}
			m_stats.lastOk = false;
			return std::string(kFailPrefix) + why;
		}
		m_stats.completed = true;
	}

	return std::string("success");
}

bool SolidifySink::readBackEquals(uint32_t offset, const uint8_t *data, uint32_t len)
{
	if (m_file == NULL || len == 0 || len > (uint32_t)kSolidifyMaxData)
	{
		return false;
	}
	if (fseek(m_file, (long)offset, SEEK_SET) != 0)
	{
		return false;
	}

	uint8_t buf[kSolidifyMaxData];
	const size_t got = fread(buf, 1, (size_t)len, m_file);
	return got == (size_t)len && memcmp(buf, data, (size_t)len) == 0;
}

uint32_t SolidifySink::crc32OfFile()
{
	if (m_file == NULL)
	{
		return 0;
	}
	if (fflush(m_file) != 0)
	{
		return 0;
	}
	if (fseek(m_file, 0, SEEK_SET) != 0)
	{
		return 0;
	}

	uint8_t buf[4096];
	uint32_t crc = 0;
	size_t got = 0;
	while ((got = fread(buf, 1, sizeof(buf), m_file)) > 0)
	{
		crc = tsCrc32(buf, got, crc);
	}
	return crc;
}

bool SolidifySink::verifyWholeImage(std::string *detail)
{
	if (m_file == NULL)
	{
		if (detail != NULL) *detail = "no_file";
		return false;
	}

	/* 1) 长度：文件必须正好 total 字节（按映像偏移写，末尾不会被地址撑大） */
	if (fflush(m_file) != 0)
	{
		if (detail != NULL) *detail = "flush_failed";
		return false;
	}
	if (fseek(m_file, 0, SEEK_END) != 0)
	{
		if (detail != NULL) *detail = "seek_failed";
		return false;
	}
	const long size = ftell(m_file);
	if (size < 0 || (uint32_t)size != m_total)
	{
		if (detail != NULL) *detail = "size_mismatch";
		return false;
	}

	/* 2) 覆盖：每片都必须写过（乱序/缺片在这里兜底） */
	for (uint32_t i = 0; i < m_fragTotal; ++i)
	{
		if (m_covered[(size_t)i] == 0)
		{
			if (detail != NULL) *detail = "missing_frags";
			return false;
		}
	}

	/* 3) 内容摘要：CRC32 不是协议要求，落进 .meta 供人工与源文件比对 */
	m_stats.crc32 = crc32OfFile();
	writeMeta();
	return true;
}

void SolidifySink::writeMeta()
{
	if (m_metaPath.empty())
	{
		return;
	}

	FILE *f = fopen(m_metaPath.c_str(), "wb");
	if (f == NULL)
	{
		return;
	}

	char line[256];
	snprintf(line, sizeof(line),
			 "base=0x%08X\ntotal=%u\nfragments=%u\ncrc32=0x%08X\n",
			 (unsigned)m_baseAddr, (unsigned)m_total,
			 (unsigned)m_fragTotal, (unsigned)m_stats.crc32);
	fwrite(line, 1, strlen(line), f);
	fclose(f);
}

/* ------------------------------------------------------------------
 * 0x10 / 0x11（草案 v0：文本。字段冻结后换二进制并同步上位机）
 * ------------------------------------------------------------------ */

std::string SolidifySink::buildAddrQueryText() const
{
	/* "ADDR:0x00100000" —— 目前仿真里只有一个可用起始地址（= flash 基址）。
	   多段地址时扩展成 "ADDR:0x00100000,0x00180000"，先不假设。 */
	char buf[64];
	snprintf(buf, sizeof(buf), "ADDR:0x%08X", (unsigned)m_base);
	return std::string(buf);
}

std::string SolidifySink::buildSpaceInfoText() const
{
	/* "SPACE:base=0x00100000,capacity=0x00400000" */
	char buf[96];
	snprintf(buf, sizeof(buf), "SPACE:base=0x%08X,capacity=0x%08X",
			 (unsigned)m_base, (unsigned)m_capacity);
	return std::string(buf);
}

} /* namespace ts */
