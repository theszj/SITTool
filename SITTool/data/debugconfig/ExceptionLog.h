#pragma once

/*
	ExceptionLog —— 四类异常判定与五元组日志（U18）

	对应 04 号文 U18 / 03 §3.7。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	四类异常：
	  1. EX_DOWNLOAD_TIMEOUT   配置下发超时（分片确认/整包回执超时）
	  2. EX_NO_RESPONSE        目标机无响应（状态帧与回传帧均超时）
	  3. EX_CARD_ERROR         板卡异常（读回不一致/驱动错误）
	  4. EX_TX_INTERRUPTED     回传中断（连续 N 拍未收包）

	日志五元组（03 §3.7）：时间、CPU 号、类别、片号/包号、处置结果

	阈值全部可配（不写死），通过 Thresholds 结构体注入。
*/

#include <stdint.h>
#include <string>
#include <vector>

/* 异常类别 */
enum ExceptionType
{
	EX_DOWNLOAD_TIMEOUT = 0,
	EX_NO_RESPONSE,
	EX_CARD_ERROR,
	EX_TX_INTERRUPTED,
	EX_TYPE_COUNT
};

/* 异常条目（五元组） */
struct ExceptionEntry
{
	uint64_t timestampMs;	// 时间（毫秒）
	int cpuId;				// CPU 号（-1 = 与 CPU 无关）
	ExceptionType type;		// 类别
	uint32_t packetOrFrag;	// 片号或包号
	std::string action;		// 处置结果
};

/* 可配阈值 */
struct ExceptionThresholds
{
	uint32_t fragTimeoutMs = 200;		// 单片确认超时
	uint32_t commitTimeoutMs = 2000;	// 整包回执超时
	uint32_t noResponseTimeoutMs = 5000;	// 目标机无响应超时
	uint32_t txInterruptFrames = 50;	// 回传中断连续丢包阈值
};

class ExceptionLog
{
public:
	ExceptionLog();

	/* 阈值注入 */
	void setThresholds(const ExceptionThresholds &t);
	const ExceptionThresholds &thresholds() const;

	/* ---- 四类异常触发 ---- */
	void onDownloadTimeout(int cpuId, uint32_t fragOrCommit, bool isCommit, uint64_t nowMs);
	void onNoResponse(int cpuId, uint64_t nowMs);
	void onCardError(int cpuId, uint32_t channel, uint64_t nowMs);
	void onTxInterrupted(int cpuId, uint32_t lastPktSeq, uint64_t nowMs);

	/* ---- 正常事件（用于超时判定） ---- */
	void onFrameReceived(int cpuId, uint64_t nowMs);	// 回传帧到达 → 清零连续丢包
	void onFragmentAck(int cpuId, uint64_t nowMs);		// 分片确认到达

	/* ---- 查询 ---- */
	const std::vector<ExceptionEntry> &entries() const;
	size_t count() const;
	size_t countByType(ExceptionType type) const;
	std::string typeName(ExceptionType type) const;

	/* ---- 统计 ---- */
	struct Stats
	{
		uint32_t downloadTimeout = 0;
		uint32_t noResponse = 0;
		uint32_t cardError = 0;
		uint32_t txInterrupted = 0;
	};
	Stats stats() const;

	void clear();

private:
	void logEntry(ExceptionType type, int cpuId, uint32_t packetOrFrag,
	              const std::string &action, uint64_t nowMs);

	ExceptionThresholds m_thresholds;
	std::vector<ExceptionEntry> m_entries;
	Stats m_stats;

	/* 连续丢包计数（per CPU） */
	static const int kMaxCpu = 8;
	uint32_t m_consecutiveMiss[kMaxCpu];
	uint64_t m_lastRxMs[kMaxCpu];
};
