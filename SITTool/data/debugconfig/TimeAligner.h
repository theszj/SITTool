#pragma once

/*
	TimeAligner —— 离线对齐（S11）

	对应 03 §3.5："按 pktSeq 建基准序列、±k 候选、皮尔逊相关系数与残差"。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	硬约束：**不自动选平移量**（03 §3.5 注：各机时钟不同源，自动搜索会把周期信号
	匹配到错周期）。只出候选、让人选。

	对齐原理：
	  各机 pktSeq 由目标机周期计数派生，同一时刻两台机的 pktSeq 差值 = 平移量 k。
	  对每个候选 k，找 seqA[i] == seqB[j] + k 的配对，算皮尔逊相关系数与 RMS 残差。
	  k 的物理意义：CPU-B 相对于 CPU-A 的"拍数偏移"。
*/

#include <stdint.h>
#include <stddef.h>
#include <vector>

class TimeAligner
{
public:
	/* 候选平移量 */
	struct Candidate
	{
		int k;				// 平移量（拍）：seqA = seqB + k
		double correlation;	// 皮尔逊相关系数 [-1, 1]
		double residual;	// RMS 残差（配对值差的均方根）
		int pairCount;		// 参与计算的配对数（太少则结果不可信）
	};

	/* 从录制条目提取某个 slot 的时间序列（pktSeq 严格递增、值按原始位模式转 double）。
	   entries 须按 pktSeq 排序（DebugRecorder 的自然顺序即可）。
	   slotEntries 里只有该 slot 的条目。 */
	struct SeriesPoint
	{
		uint16_t pktSeq;
		double   value;		// 原始 4 字节位模式转 double（不解释类型，对齐只看趋势）
	};
	static void buildSeries(const std::vector<SeriesPoint> &entries, uint16_t slot,
	                        std::vector<uint16_t> &outSeqs, std::vector<double> &outVals);

	/* 计算候选平移量。
	   seqsA/valsA: 基准序列（A）；seqsB/valsB: 比较序列（B）
	   maxShift: 最大 |k|（默认 50 拍 ≈ 0.5 s @ 10 ms/拍）
	   minPairs: 最少配对数（低于此值的候选标记 pairCount、仍返回但相关系数不可信） */
	static std::vector<Candidate> compute(
		const std::vector<uint16_t> &seqsA, const std::vector<double> &valsA,
		const std::vector<uint16_t> &seqsB, const std::vector<double> &valsB,
		int maxShift = 50, int minPairs = 10);

	/* 单个 k 的相关系数与残差（compute 内部调用，也可单独用） */
	static bool evaluate(
		const std::vector<uint16_t> &seqsA, const std::vector<double> &valsA,
		const std::vector<uint16_t> &seqsB, const std::vector<double> &valsB,
		int k, double &outCorrelation, double &outResidual, int &outPairCount);
};
