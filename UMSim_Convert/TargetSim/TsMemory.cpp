#include "TsMemory.h"
#include "TsTypes.h"

#include <string.h>

namespace ts
{

Memory::Memory(uint32_t pageSize)
	: m_pageSize(pageSize == 0 ? 4096u : pageSize)
	, m_unmappedReads(0)
{
}

void Memory::clear()
{
	m_pages.clear();
	m_unmappedReads = 0;
}

uint8_t *Memory::pageForWrite(uint32_t addr)
{
	const uint32_t page = addr / m_pageSize;
	std::map<uint32_t, std::vector<uint8_t> >::iterator it = m_pages.find(page);
	if (it == m_pages.end())
	{
		std::vector<uint8_t> blank(m_pageSize, 0);
		it = m_pages.insert(std::make_pair(page, blank)).first;
	}
	return &it->second[addr % m_pageSize];
}

size_t Memory::readBytes(uint32_t addr, uint8_t *dst, size_t len)
{
	if (dst == NULL || len == 0)
	{
		return 0;
	}

	/* 不跨 4 GB 回绕：地址空间末尾截断 */
	const uint64_t space = 0x100000000ull - (uint64_t)addr;
	if ((uint64_t)len > space)
	{
		len = (size_t)space;
	}

	size_t done = 0;
	while (done < len)
	{
		const uint32_t a = addr + (uint32_t)done;
		const uint32_t page = a / m_pageSize;
		const uint32_t off = a % m_pageSize;
		size_t n = (size_t)m_pageSize - (size_t)off;
		if (n > len - done)
		{
			n = len - done;
		}

		std::map<uint32_t, std::vector<uint8_t> >::const_iterator it = m_pages.find(page);
		if (it == m_pages.end())
		{
			memset(dst + done, 0, n);
			++m_unmappedReads;
		}
		else
		{
			memcpy(dst + done, &it->second[off], n);
		}
		done += n;
	}
	return done;
}

size_t Memory::writeBytes(uint32_t addr, const uint8_t *src, size_t len)
{
	if (src == NULL || len == 0)
	{
		return 0;
	}

	const uint64_t space = 0x100000000ull - (uint64_t)addr;
	if ((uint64_t)len > space)
	{
		len = (size_t)space;
	}

	size_t done = 0;
	while (done < len)
	{
		const uint32_t a = addr + (uint32_t)done;
		const uint32_t off = a % m_pageSize;
		size_t n = (size_t)m_pageSize - (size_t)off;
		if (n > len - done)
		{
			n = len - done;
		}

		uint8_t *p = pageForWrite(a);
		memcpy(p, src + done, n);
		done += n;
	}
	return done;
}

bool Memory::readMapped(uint32_t addr, uint8_t *dst, size_t len) const
{
	if (dst == NULL || len == 0)
	{
		return false;
	}

	const uint64_t space = 0x100000000ull - (uint64_t)addr;
	if ((uint64_t)len > space)
	{
		return false;
	}

	size_t done = 0;
	while (done < len)
	{
		const uint32_t a = addr + (uint32_t)done;
		const uint32_t page = a / m_pageSize;
		const uint32_t off = a % m_pageSize;
		size_t n = (size_t)m_pageSize - (size_t)off;
		if (n > len - done)
		{
			n = len - done;
		}

		std::map<uint32_t, std::vector<uint8_t> >::const_iterator it = m_pages.find(page);
		if (it == m_pages.end())
		{
			return false;
		}
		memcpy(dst + done, &it->second[off], n);
		done += n;
	}
	return true;
}

bool Memory::writeMapped(uint32_t addr, const uint8_t *src, size_t len)
{
	if (src == NULL || len == 0)
	{
		return false;
	}

	const uint64_t space = 0x100000000ull - (uint64_t)addr;
	if ((uint64_t)len > space)
	{
		return false;
	}

	/* 先校验区间内所有页均已映射，避免跨页半写；且只调用 find() 不改树结构 */
	const uint32_t last = addr + (uint32_t)(len - 1u);
	const uint32_t firstPage = addr / m_pageSize;
	const uint32_t lastPage = last / m_pageSize;
	for (uint32_t p = firstPage; ; ++p)
	{
		if (m_pages.find(p) == m_pages.end())
		{
			return false;
		}
		if (p == lastPage)
		{
			break;
		}
	}

	size_t done = 0;
	while (done < len)
	{
		const uint32_t a = addr + (uint32_t)done;
		const uint32_t page = a / m_pageSize;
		const uint32_t off = a % m_pageSize;
		size_t n = (size_t)m_pageSize - (size_t)off;
		if (n > len - done)
		{
			n = len - done;
		}

		std::map<uint32_t, std::vector<uint8_t> >::iterator it = m_pages.find(page);
		memcpy(&it->second[off], src + done, n);
		done += n;
	}
	return true;
}

uint8_t Memory::readU8(uint32_t addr)
{
	uint8_t b = 0;
	readBytes(addr, &b, 1);
	return b;
}

uint16_t Memory::readU16(uint32_t addr)
{
	uint8_t b[2];
	readBytes(addr, b, sizeof(b));
	return readBE16(b);
}

uint32_t Memory::readU32(uint32_t addr)
{
	uint8_t b[4];
	readBytes(addr, b, sizeof(b));
	return readBE32(b);
}

uint64_t Memory::readU64(uint32_t addr)
{
	uint8_t b[8];
	readBytes(addr, b, sizeof(b));
	return readBE64(b);
}

void Memory::writeU8(uint32_t addr, uint8_t v)
{
	writeBytes(addr, &v, 1);
}

void Memory::writeU16(uint32_t addr, uint16_t v)
{
	uint8_t b[2];
	writeBE16(b, v);
	writeBytes(addr, b, sizeof(b));
}

void Memory::writeU32(uint32_t addr, uint32_t v)
{
	uint8_t b[4];
	writeBE32(b, v);
	writeBytes(addr, b, sizeof(b));
}

void Memory::writeU64(uint32_t addr, uint64_t v)
{
	uint8_t b[8];
	writeBE64(b, v);
	writeBytes(addr, b, sizeof(b));
}

bool Memory::isMapped(uint32_t addr) const
{
	return m_pages.find(addr / m_pageSize) != m_pages.end();
}

uint32_t Memory::unmappedReads() const
{
	return m_unmappedReads;
}

size_t Memory::pageCount() const
{
	return m_pages.size();
}

void Memory::resetStats()
{
	m_unmappedReads = 0;
}

void Memory::premapRange(uint32_t addr, uint32_t width)
{
	/* TS19b-3：只建页不写值。跨度按 4 KB 页对齐逐页建，跨页区间也覆盖
	   （与 Q-15 的 [addr, addr+width) 口径一致）。 */
	if (width == 0u)
	{
		return;
	}

	const uint32_t last = (addr + (width - 1u) < addr)
						  ? 0xFFFFFFFFu
						  : addr + (width - 1u);
	const uint32_t firstPage = addr / m_pageSize;
	const uint32_t lastPage = last / m_pageSize;

	for (uint32_t p = firstPage; ; ++p)
	{
		if (m_pages.find(p) == m_pages.end())
		{
			m_pages[p] = std::vector<uint8_t>(m_pageSize, 0u);
		}
		if (p == lastPage)
		{
			break;
		}
	}
}

} /* namespace ts */
