#include "ReplayVarDataSource.h"
#include <cstdio>
#include <cstring>
#include <algorithm>

/* ---- 大端读取（与 DebugRecorder::readBE16/32 相同） ---- */

static uint16_t rdBE16(const uint8_t *p)
{
	return (uint16_t(p[0]) << 8) | uint16_t(p[1]);
}

static uint32_t rdBE32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
	       (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

/* ---- 构造 / 析构 ---- */

ReplayVarDataSource::ReplayVarDataSource()
{
}

ReplayVarDataSource::~ReplayVarDataSource()
{
}

/* ---- 加载 ---- */

bool ReplayVarDataSource::loadFromBinary(const uint8_t *data, size_t len)
{
	clear();

	if (data == nullptr || len < 10) return false;
	/* magic = "DRB1" */
	if (data[0] != 'D' || data[1] != 'R' || data[2] != 'B' || data[3] != '1') return false;

	const uint16_t version = rdBE16(&data[4]);
	if (version != 1) return false;

	const uint32_t n = rdBE32(&data[6]);
	if (len != 10 + (size_t)n * 8) return false;

	m_allEntries.reserve(n);
	for (uint32_t i = 0; i < n; i++)
	{
		const uint8_t *p = &data[10 + i * 8];
		Entry e;
		e.pktSeq = rdBE16(p);
		e.slot   = rdBE16(p + 2);
		e.value  = rdBE32(p + 4);
		m_allEntries.push_back(e);
	}

	/* R6-2：保留 .bin 写入顺序，按相邻条目 pktSeq 变化切分帧（不再全局排序）。
	   录制超过 65535 拍时 16 位 pktSeq 会回绕，全局排序会把后续数据排到开头；
	   顺序分组则原生保持时间顺序，支持多次回绕。 */
	for (size_t i = 0; i < m_allEntries.size(); )
	{
		Step s;
		s.pktSeq = m_allEntries[i].pktSeq;
		s.beginIdx = i;
		while (i < m_allEntries.size() && m_allEntries[i].pktSeq == s.pktSeq)
		{
			i++;
		}
		s.endIdx = i;
		m_steps.push_back(s);
	}

	/* 回放到开头（未开始状态） */
	rewind();
	return true;
}

bool ReplayVarDataSource::loadFromFile(const char *path)
{
	if (path == nullptr) return false;
	FILE *f = fopen(path, "rb");
	if (f == nullptr) return false;

	fseek(f, 0, SEEK_END);
	const long sz = ftell(f);
	fseek(f, 0, SEEK_SET);

	if (sz <= 0 || sz > 100 * 1024 * 1024)	// 100 MB 上限，防误开大文件
	{
		fclose(f);
		return false;
	}

	std::vector<uint8_t> buf((size_t)sz);
	const size_t rd = fread(buf.data(), 1, (size_t)sz, f);
	fclose(f);

	if (rd != (size_t)sz) return false;
	return loadFromBinary(buf.data(), buf.size());
}

void ReplayVarDataSource::clear()
{
	m_allEntries.clear();
	m_steps.clear();
	m_cursor = -1;
	m_state.reset();
}

/* ---- 游标控制 ---- */

bool ReplayVarDataSource::stepForward()
{
	if (m_steps.empty()) return false;
	if (m_cursor >= int(m_steps.size()) - 1) return false;	// 已到末尾

	m_cursor++;
	applyCurrentStep();
	return true;
}

bool ReplayVarDataSource::seekTo(int stepIndex)
{
	if (m_steps.empty()) return false;
	if (stepIndex < 0 || stepIndex >= int(m_steps.size())) return false;

	m_cursor = stepIndex;
	/* 重建状态：从头到 stepIndex 全部应用一遍。
	   不做增量 seek（需要记录每步的状态快照，复杂度高、收益低 ——
	   回放步进是顺序操作，只有拖进度条时才 seek。） */
	m_state.reset();
	for (int i = 0; i <= m_cursor; i++)
	{
		/* 临时把 cursor 设到 i 来应用 —— 直接内联 applyCurrentStep 的逻辑 */
		const Step &s = m_steps[size_t(i)];
		for (size_t k = s.beginIdx; k < s.endIdx; k++)
		{
			const Entry &e = m_allEntries[k];
			if (e.slot < CpuState::kMaxSlot)
			{
				m_state.lastValue[e.slot] = e.value;
				m_state.everValid[e.slot] = true;
				m_state.inCurrentStep[e.slot] = (i == m_cursor);
			}
		}
	}
	/* 最后一步需要把 inCurrentStep 只标当前步的 */
	if (m_cursor >= 0)
	{
		for (int s = 0; s < CpuState::kMaxSlot; s++)
		{
			m_state.inCurrentStep[s] = false;
		}
		const Step &cur = m_steps[size_t(m_cursor)];
		for (size_t k = cur.beginIdx; k < cur.endIdx; k++)
		{
			const Entry &e = m_allEntries[k];
			if (e.slot < CpuState::kMaxSlot)
			{
				m_state.inCurrentStep[e.slot] = true;
			}
		}
	}
	return true;
}

bool ReplayVarDataSource::seekTo(size_t frameIndex)
{
	if (frameIndex >= size_t(0x7FFFFFFF))
	{
		return false;
	}
	return seekTo(int(frameIndex));
}

void ReplayVarDataSource::rewind()
{
	m_cursor = -1;
	m_state.reset();
}

uint16_t ReplayVarDataSource::currentPktSeq() const
{
	if (m_cursor < 0 || m_cursor >= int(m_steps.size())) return 0;
	return m_steps[size_t(m_cursor)].pktSeq;
}

/* ---- 当前步内更新 ---- */

void ReplayVarDataSource::applyCurrentStep()
{
	if (m_cursor < 0 || m_cursor >= int(m_steps.size())) return;

	/* 清"当前步有记录"标记 */
	for (int i = 0; i < CpuState::kMaxSlot; i++)
	{
		m_state.inCurrentStep[i] = false;
	}

	const Step &s = m_steps[size_t(m_cursor)];
	for (size_t k = s.beginIdx; k < s.endIdx; k++)
	{
		const Entry &e = m_allEntries[k];
		if (e.slot < CpuState::kMaxSlot)
		{
			m_state.lastValue[e.slot] = e.value;
			m_state.everValid[e.slot] = true;
			m_state.inCurrentStep[e.slot] = true;
		}
	}
}

/* ---- VarDataSource 接口 ---- */

bool ReplayVarDataSource::hasData(quint8 cpuId) const
{
	Q_UNUSED(cpuId);
	/* 已加载且已开始播放（cursor >= 0）即视为"有数据" */
	return m_cursor >= 0 && !m_steps.empty();
}

bool ReplayVarDataSource::readSlot(quint8 cpuId, quint16 slot, quint32 &value) const
{
	Q_UNUSED(cpuId);
	if (m_cursor < 0 || slot >= CpuState::kMaxSlot) return false;
	if (!m_state.everValid[slot]) return false;

	value = m_state.lastValue[slot];
	return true;
}

bool ReplayVarDataSource::isGap(quint8 cpuId, quint16 slot) const
{
	Q_UNUSED(cpuId);
	if (m_cursor < 0 || slot >= CpuState::kMaxSlot) return true;

	/* 缺口 = 曾经有值、但当前步没有（与 DebugDataBus 的 slotGap 语义一致） */
	if (!m_state.everValid[slot]) return true;
	return !m_state.inCurrentStep[slot];
}
