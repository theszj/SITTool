#include "ExceptionLog.h"
#include <cstring>
#include <cstdio>

ExceptionLog::ExceptionLog()
{
	clear();
}

void ExceptionLog::setThresholds(const ExceptionThresholds &t)
{
	m_thresholds = t;
}

const ExceptionThresholds &ExceptionLog::thresholds() const
{
	return m_thresholds;
}

void ExceptionLog::clear()
{
	m_entries.clear();
	m_stats = Stats();
	memset(m_consecutiveMiss, 0, sizeof(m_consecutiveMiss));
	memset(m_lastRxMs, 0, sizeof(m_lastRxMs));
}

/* ---- 日志写入 ---- */

void ExceptionLog::logEntry(ExceptionType type, int cpuId, uint32_t packetOrFrag,
                             const std::string &action, uint64_t nowMs)
{
	ExceptionEntry e;
	e.timestampMs = nowMs;
	e.cpuId = cpuId;
	e.type = type;
	e.packetOrFrag = packetOrFrag;
	e.action = action;
	m_entries.push_back(e);
}

/* ---- 四类异常触发 ---- */

void ExceptionLog::onDownloadTimeout(int cpuId, uint32_t fragOrCommit, bool isCommit, uint64_t nowMs)
{
	m_stats.downloadTimeout++;
	const std::string action = isCommit
		? "整包回执超时，重发末片后再超时，判定失败"
		: "分片确认超时，重发 3 次无确认，判定失败";
	char buf[32];
	snprintf(buf, sizeof(buf), "frag/%u", (unsigned)fragOrCommit);
	logEntry(EX_DOWNLOAD_TIMEOUT, cpuId, fragOrCommit, action, nowMs);
	(void)buf;
}

void ExceptionLog::onNoResponse(int cpuId, uint64_t nowMs)
{
	m_stats.noResponse++;
	logEntry(EX_NO_RESPONSE, cpuId, 0,
		"目标机无响应，检查上电/IP/端口/调试任务已启动", nowMs);
}

void ExceptionLog::onCardError(int cpuId, uint32_t channel, uint64_t nowMs)
{
	m_stats.cardError++;
	char buf[64];
	snprintf(buf, sizeof(buf), "通道 %u 读回不一致，停止动作→重新初始化→读回校验",
		(unsigned)channel);
	logEntry(EX_CARD_ERROR, cpuId, channel, buf, nowMs);
}

void ExceptionLog::onTxInterrupted(int cpuId, uint32_t lastPktSeq, uint64_t nowMs)
{
	m_stats.txInterrupted++;
	char buf[64];
	snprintf(buf, sizeof(buf), "连续 %u 拍未收包，最后包序号 %u，记录起止",
		(unsigned)m_thresholds.txInterruptFrames, (unsigned)lastPktSeq);
	logEntry(EX_TX_INTERRUPTED, cpuId, lastPktSeq, buf, nowMs);
}

/* ---- 正常事件（清零计数） ---- */

void ExceptionLog::onFrameReceived(int cpuId, uint64_t nowMs)
{
	if (cpuId >= 0 && cpuId < kMaxCpu)
	{
		m_consecutiveMiss[cpuId] = 0;
		m_lastRxMs[cpuId] = nowMs;
	}
}

void ExceptionLog::onFragmentAck(int cpuId, uint64_t nowMs)
{
	if (cpuId >= 0 && cpuId < kMaxCpu)
		m_lastRxMs[cpuId] = nowMs;
}

/* ---- 查询 ---- */

const std::vector<ExceptionEntry> &ExceptionLog::entries() const
{
	return m_entries;
}

size_t ExceptionLog::count() const
{
	return m_entries.size();
}

size_t ExceptionLog::countByType(ExceptionType type) const
{
	size_t n = 0;
	for (size_t i = 0; i < m_entries.size(); i++)
	{
		if (m_entries[i].type == type) n++;
	}
	return n;
}

std::string ExceptionLog::typeName(ExceptionType type) const
{
	switch (type)
	{
	case EX_DOWNLOAD_TIMEOUT:	return "配置下发超时";
	case EX_NO_RESPONSE:		return "目标机无响应";
	case EX_CARD_ERROR:			return "板卡异常";
	case EX_TX_INTERRUPTED:		return "回传中断";
	default:					return "未知";
	}
}

ExceptionLog::Stats ExceptionLog::stats() const
{
	return m_stats;
}
