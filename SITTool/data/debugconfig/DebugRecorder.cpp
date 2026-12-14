#include "DebugRecorder.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

/* ---- 大端工具 ---- */

void DebugRecorder::writeBE16(uint8_t *p, uint16_t v)
{
	p[0] = uint8_t(v >> 8);
	p[1] = uint8_t(v);
}

void DebugRecorder::writeBE32(uint8_t *p, uint32_t v)
{
	p[0] = uint8_t(v >> 24);
	p[1] = uint8_t(v >> 16);
	p[2] = uint8_t(v >> 8);
	p[3] = uint8_t(v);
}

uint16_t DebugRecorder::readBE16(const uint8_t *p)
{
	return (uint16_t(p[0]) << 8) | uint16_t(p[1]);
}

uint32_t DebugRecorder::readBE32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
	       (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

/* ---- 构造 ---- */

DebugRecorder::DebugRecorder() {}

void DebugRecorder::append(uint16_t pktSeq, uint16_t slot, uint32_t value)
{
	RecordEntry e = { pktSeq, slot, value };
	m_entries.push_back(e);
}

void DebugRecorder::setMeta(const RecordMeta &meta) { m_meta = meta; }
const RecordMeta &DebugRecorder::meta() const { return m_meta; }
size_t DebugRecorder::count() const { return m_entries.size(); }
const std::vector<RecordEntry> &DebugRecorder::entries() const { return m_entries; }
void DebugRecorder::clear() { m_entries.clear(); }

/* ---- 二进制序列化 ---- */

std::vector<uint8_t> DebugRecorder::toBinary() const
{
	/* 头：magic(4) + version(2) + count(4) = 10B
	   每条：pktSeq(2) + slot(2) + value(4) = 8B */
	const uint32_t n = (uint32_t)m_entries.size();
	std::vector<uint8_t> out(10 + n * 8);

	/* magic = "DRB1" */
	out[0] = 'D'; out[1] = 'R'; out[2] = 'B'; out[3] = '1';
	writeBE16(&out[4], 1);	// version
	writeBE32(&out[6], n);

	for (uint32_t i = 0; i < n; i++)
	{
		uint8_t *p = &out[10 + i * 8];
		writeBE16(p, m_entries[i].pktSeq);
		writeBE16(p + 2, m_entries[i].slot);
		writeBE32(p + 4, m_entries[i].value);
	}
	return out;
}

bool DebugRecorder::fromBinary(const uint8_t *data, size_t len)
{
	if (data == nullptr || len < 10) return false;
	if (data[0] != 'D' || data[1] != 'R' || data[2] != 'B' || data[3] != '1') return false;

	const uint16_t version = readBE16(&data[4]);
	if (version != 1) return false;

	const uint32_t n = readBE32(&data[6]);
	if (len != 10 + (size_t)n * 8) return false;

	m_entries.clear();
	m_entries.reserve(n);
	for (uint32_t i = 0; i < n; i++)
	{
		const uint8_t *p = &data[10 + i * 8];
		RecordEntry e;
		e.pktSeq = readBE16(p);
		e.slot = readBE16(p + 2);
		e.value = readBE32(p + 4);
		m_entries.push_back(e);
	}
	return true;
}

/* ---- CSV 导出 ---- */

std::string DebugRecorder::toCsv(const std::vector<std::string> &varNames) const
{
	std::string out = "varName,pktSeq,value\n";
	char buf[128];
	for (size_t i = 0; i < m_entries.size(); i++)
	{
		const RecordEntry &e = m_entries[i];
		const char *name = (e.slot < varNames.size()) ? varNames[e.slot].c_str() : "?";
		snprintf(buf, sizeof(buf), "%s,%u,0x%08X\n",
			name, (unsigned)e.pktSeq, (unsigned)e.value);
		out += buf;
	}
	return out;
}

bool DebugRecorder::fromCsv(const std::string &csv)
{
	/* 简单解析：varName,pktSeq,value\n */
	m_entries.clear();
	size_t pos = 0;
	/* 跳过表头 */
	pos = csv.find('\n');
	if (pos == std::string::npos) return false;
	pos++;

	while (pos < csv.size())
	{
		size_t lineEnd = csv.find('\n', pos);
		if (lineEnd == std::string::npos) lineEnd = csv.size();
		std::string line = csv.substr(pos, lineEnd - pos);
		pos = lineEnd + 1;

		if (line.empty()) continue;

		/* 解析三列 */
		size_t c1 = line.find(',');
		if (c1 == std::string::npos) continue;
		size_t c2 = line.find(',', c1 + 1);
		if (c2 == std::string::npos) continue;

		std::string seqStr = line.substr(c1 + 1, c2 - c1 - 1);
		std::string valStr = line.substr(c2 + 1);

		RecordEntry e;
		e.slot = 0;	// CSV 里 slot 信息在 varName 里，这里简化
		e.pktSeq = (uint16_t)strtoul(seqStr.c_str(), nullptr, 10);
		e.value = (uint32_t)strtoul(valStr.c_str(), nullptr, 16);
		m_entries.push_back(e);
	}
	return true;
}

/* ---- 元数据 JSON ---- */

std::string DebugRecorder::metaToJson() const
{
	char buf[512];
	snprintf(buf, sizeof(buf),
		"{\"configSeq\":%u,\"softwareVersion\":\"%s\",\"recordTime\":\"%s\",\"note\":\"%s\"}",
		(unsigned)m_meta.configSeq,
		m_meta.softwareVersion.c_str(),
		m_meta.recordTime.c_str(),
		m_meta.note.c_str());
	return std::string(buf);
}

bool DebugRecorder::metaFromJson(const std::string &json)
{
	/* 极简 JSON 解析（只取 configSeq） */
	size_t pos = json.find("\"configSeq\":");
	if (pos == std::string::npos) return false;
	pos += 12;
	m_meta.configSeq = (uint32_t)strtoul(json.c_str() + pos, nullptr, 10);
	return true;
}

/* ---- 逐点比较 ---- */

bool DebugRecorder::equals(const DebugRecorder &other) const
{
	if (m_entries.size() != other.m_entries.size()) return false;
	for (size_t i = 0; i < m_entries.size(); i++)
	{
		if (m_entries[i].pktSeq != other.m_entries[i].pktSeq) return false;
		if (m_entries[i].slot != other.m_entries[i].slot) return false;
		if (m_entries[i].value != other.m_entries[i].value) return false;
	}
	return true;
}
