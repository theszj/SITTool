#include "TsRuntimeConfig.h"

#include "../../shared/proto/proto_def.h"
#include "../../shared/proto/crc16.h"

#include "TsTypes.h"

namespace ts
{

namespace
{
static_assert(SIT_CFG_HEAD_LEN == 12, "config block header must be 12 bytes");

/* 顺序读负载；越界只置坏标志，不再越读（调用方最后判 ok()） */
class Reader
{
public:
	Reader(const uint8_t *p, size_t n) : m_p(p), m_n(n), m_off(0), m_bad(false) {}

	uint8_t u8()
	{
		if (!need(1))
		{
			return 0;
		}
		return m_p[m_off++];
	}

	uint16_t u16()
	{
		if (!need(2))
		{
			return 0;
		}
		const uint16_t v = readBE16(m_p + m_off);
		m_off += 2;
		return v;
	}

	uint32_t u32()
	{
		if (!need(4))
		{
			return 0;
		}
		const uint32_t v = readBE32(m_p + m_off);
		m_off += 4;
		return v;
	}

	bool ok() const { return !m_bad; }

private:
	bool need(size_t k)
	{
		if (m_off + k > m_n)
		{
			m_bad = true;
			return false;
		}
		return true;
	}

	const uint8_t *m_p;
	size_t m_n;
	size_t m_off;
	bool m_bad;
};

} /* namespace */

/* ------------------------------------------------------------------
 * 结构校验
 * ------------------------------------------------------------------ */

BlockCheck checkBlock(const uint8_t *data, size_t len, BlockInfo &info)
{
	info = BlockInfo();
	info.size = len;

	if (data == NULL)
	{
		return BlockTooSmall;
	}
	if (len < (size_t)SIT_CFG_HEAD_LEN + 2u)
	{
		return BlockTooSmall;
	}

	info.magic = readBE32(data + SIT_CFG_OFF_MAGIC);
	if (info.magic != (uint32_t)SIT_CFG_MAGIC)
	{
		return BlockBadMagic;
	}

	info.version = readBE16(data + SIT_CFG_OFF_VERSION);
	if (info.version != (uint16_t)SIT_CFG_VERSION)
	{
		return BlockBadVersion;
	}

	info.payloadLen = readBE16(data + SIT_CFG_OFF_PAYLOAD_LEN);
	if (info.payloadLen > (uint16_t)SIT_CFG_MAX_LEN)
	{
		return BlockBadLength;
	}
	if ((size_t)info.payloadLen + (size_t)SIT_CFG_HEAD_LEN + 2u != len)
	{
		return BlockBadLength;
	}

	info.seq = readBE32(data + SIT_CFG_OFF_SEQ);
	info.crc = readBE16(data + SIT_CFG_HEAD_LEN + info.payloadLen);

	const uint16_t calc = crc16_ccitt(data, (size_t)SIT_CFG_HEAD_LEN + info.payloadLen);
	if (calc != info.crc)
	{
		return BlockBadCrc;
	}

	return BlockOk;
}

const char *blockCheckText(BlockCheck r)
{
	switch (r)
	{
	case BlockOk:           return "ok";
	case BlockTooSmall:     return "too_small";
	case BlockBadMagic:     return "bad_magic";
	case BlockBadVersion:   return "bad_version";
	case BlockBadLength:    return "bad_length";
	case BlockBadCrc:       return "bad_crc";
	default:                return "unknown";
	}
}

/* ------------------------------------------------------------------
 * 字段解析（附录 A 的字段序，一个字节都不许挪）
 * ------------------------------------------------------------------ */

RtParse parseBlock(const uint8_t *data, size_t len, RuntimeConfig &out, BlockCheck *chk)
{
	out.clear();

	BlockInfo info;
	const BlockCheck c = checkBlock(data, len, info);
	if (chk != NULL)
	{
		*chk = c;
	}
	if (c != BlockOk)
	{
		return RtParseBadHeader;
	}

	out.seq = info.seq;

	Reader r(data + SIT_CFG_HEAD_LEN, (size_t)info.payloadLen);

	const uint8_t pointCnt = r.u8();
	if (!r.ok())
	{
		return RtParseTruncated;
	}
	if ((int)pointCnt > (int)SIT_CFG_PTS_MAX)
	{
		return RtParseBadCount;
	}
	out.points.resize(pointCnt);
	for (int i = 0; i < (int)pointCnt; ++i)
	{
		RtPoint &p = out.points[(size_t)i];
		p.ppId = r.u8();
		p.addr = r.u32();
		p.enable = r.u8();
		p.prio = r.u8();
		p.triggerCycle = r.u32();
		p.dutyMask = r.u8();
	}
	if (!r.ok())
	{
		return RtParseTruncated;
	}

	const uint16_t sampleCnt = r.u16();
	if (!r.ok())
	{
		return RtParseTruncated;
	}
	if ((int)sampleCnt > (int)SIT_CFG_SAMPLES_MAX)
	{
		return RtParseBadCount;
	}
	out.samples.resize(sampleCnt);
	for (int i = 0; i < (int)sampleCnt; ++i)
	{
		RtSample &s = out.samples[(size_t)i];
		s.varId = r.u32();
		s.addr = r.u32();
		s.type = r.u8();
		s.width = r.u8();
		s.cpuId = r.u8();
		s.ppId = r.u8();
		s.slot = r.u16();
	}
	if (!r.ok())
	{
		return RtParseTruncated;
	}

	const uint16_t writeCnt = r.u16();
	if (!r.ok())
	{
		return RtParseTruncated;
	}
	if ((int)writeCnt > (int)SIT_CFG_WRITES_MAX)
	{
		return RtParseBadCount;
	}
	out.writes.resize(writeCnt);
	for (int i = 0; i < (int)writeCnt; ++i)
	{
		RtWrite &w = out.writes[(size_t)i];
		w.addr = r.u32();
		w.type = r.u8();
		w.width = r.u8();
		w.targetValue = r.u32();
		w.startCycle = r.u32();
		w.endCycle = r.u32();
		w.ppId = r.u8();
		w.slot = r.u16();
	}
	if (!r.ok())
	{
		return RtParseTruncated;
	}

	const uint16_t waveCnt = r.u16();
	if (!r.ok())
	{
		return RtParseTruncated;
	}
	if ((int)waveCnt > (int)SIT_CFG_WAVES_MAX)
	{
		return RtParseBadCount;
	}
	out.waves.resize(waveCnt);
	for (int i = 0; i < (int)waveCnt; ++i)
	{
		RtWave &w = out.waves[(size_t)i];
		w.waveType = r.u8();
		w.targetType = r.u8();
		w.targetWidth = r.u8();
		w.amp = r.u32();
		w.freq = r.u32();
		w.freqEnd = r.u32();
		w.startCycle = r.u32();
		w.endCycle = r.u32();
		w.targetAddr = r.u32();
		w.injectMode = r.u8();
		w.ppId = r.u8();
		w.slot = r.u16();
	}
	if (!r.ok())
	{
		return RtParseTruncated;
	}

	out.goMode = r.u8();
	out.autoGoCycle = r.u32();
	if (!r.ok())
	{
		return RtParseTruncated;
	}

	return RtParseOk;
}

/* ------------------------------------------------------------------
 * 槽位与组表
 * ------------------------------------------------------------------ */

uint16_t slotNeed(uint8_t width)
{
	return (uint16_t)((width + 3u) / 4u);
}

SlotPlan buildSlotPlan(const std::vector<RtSample> &samples, int groupSize)
{
	SlotPlan plan;

	int G = groupSize;
	if (G <= 0)
	{
		G = (int)SIT_TX_SLOTS_PER_PKT;
	}
	plan.groupSize = (uint16_t)G;

	uint32_t maxEnd = 0;
	for (size_t i = 0; i < samples.size(); ++i)
	{
		const uint32_t end = (uint32_t)samples[i].slot + (uint32_t)slotNeed(samples[i].width);
		if (end > maxEnd)
		{
			maxEnd = end;
		}
	}
	plan.maxEnd = maxEnd;

	if (maxEnd == 0)
	{
		return plan;
	}

	plan.groupCount = (uint16_t)((maxEnd + (uint32_t)G - 1u) / (uint32_t)G);
	for (uint32_t g = 0; g < (uint32_t)plan.groupCount; ++g)
	{
		GroupRange r;
		r.groupId = (uint16_t)g;
		r.firstSlot = (uint16_t)(g * (uint32_t)G);
		const uint32_t remain = maxEnd - g * (uint32_t)G;
		r.count = (uint16_t)(remain > (uint32_t)G ? (uint32_t)G : remain);
		plan.groups.push_back(r);
	}

	return plan;
}

} /* namespace ts */
