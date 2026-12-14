#include "TimeAligner.h"
#include <cmath>
#include <algorithm>
#include <map>

/* ---- 从条目提取时间序列 ---- */

void TimeAligner::buildSeries(const std::vector<SeriesPoint> &entries, uint16_t slot,
                               std::vector<uint16_t> &outSeqs, std::vector<double> &outVals)
{
	outSeqs.clear();
	outVals.clear();
	for (size_t i = 0; i < entries.size(); i++)
	{
		/* SeriesPoint 本身就是单 slot 的，这里不再过滤 slot。
		   调用方在构造 entries 时已经按 slot 筛过。 */
		outSeqs.push_back(entries[i].pktSeq);
		outVals.push_back(entries[i].value);
	}
}

/* ---- 单个 k 的评估 ---- */

bool TimeAligner::evaluate(
	const std::vector<uint16_t> &seqsA, const std::vector<double> &valsA,
	const std::vector<uint16_t> &seqsB, const std::vector<double> &valsB,
	int k, double &outCorrelation, double &outResidual, int &outPairCount)
{
	outCorrelation = 0.0;
	outResidual = 0.0;
	outPairCount = 0;

	/* 用 map 加速查找：seqB → 值 */
	std::map<uint16_t, double> mapB;
	for (size_t j = 0; j < seqsB.size(); j++)
	{
		mapB[seqsB[j]] = valsB[j];
	}

	/* 配对：seqA[i] == seqB[j] + k  →  seqB[j] == seqA[i] - k */
	std::vector<double> pairsA, pairsB;
	for (size_t i = 0; i < seqsA.size(); i++)
	{
		const int target = int(seqsA[i]) - k;
		if (target < 0 || target > 0xFFFF) continue;

		const std::map<uint16_t, double>::const_iterator it = mapB.find(uint16_t(target));
		if (it == mapB.end()) continue;

		pairsA.push_back(valsA[i]);
		pairsB.push_back(it->second);
	}

	outPairCount = int(pairsA.size());
	if (outPairCount < 2) return false;

	/* 皮尔逊相关系数 */
	double sumA = 0, sumB = 0;
	for (int i = 0; i < outPairCount; i++)
	{
		sumA += pairsA[i];
		sumB += pairsB[i];
	}
	const double meanA = sumA / outPairCount;
	const double meanB = sumB / outPairCount;

	double covAB = 0, varA = 0, varB = 0;
	double sumSqDiff = 0;
	for (int i = 0; i < outPairCount; i++)
	{
		const double da = pairsA[i] - meanA;
		const double db = pairsB[i] - meanB;
		covAB += da * db;
		varA  += da * da;
		varB  += db * db;
		sumSqDiff += (pairsA[i] - pairsB[i]) * (pairsA[i] - pairsB[i]);
	}

	if (varA < 1e-30 || varB < 1e-30)
	{
		/* 常数序列，相关系数无定义 */
		outCorrelation = 0.0;
	}
	else
	{
		outCorrelation = covAB / std::sqrt(varA * varB);
	}

	outResidual = std::sqrt(sumSqDiff / outPairCount);
	return true;
}

/* ---- 计算所有候选 ---- */

std::vector<TimeAligner::Candidate> TimeAligner::compute(
	const std::vector<uint16_t> &seqsA, const std::vector<double> &valsA,
	const std::vector<uint16_t> &seqsB, const std::vector<double> &valsB,
	int maxShift, int minPairs)
{
	std::vector<Candidate> results;
	if (seqsA.empty() || seqsB.empty()) return results;

	for (int k = -maxShift; k <= maxShift; k++)
	{
		Candidate c;
		c.k = k;
		if (!evaluate(seqsA, valsA, seqsB, valsB, k, c.correlation, c.residual, c.pairCount))
		{
			continue;
		}
		results.push_back(c);
	}

	/* 排序：① 相关系数降序（正相关优先，反相 k=25 不应排在 k=0 前面）
	   ② |k| 升序  ③ 残差升序 */
	std::sort(results.begin(), results.end(),
		[](const Candidate &a, const Candidate &b)
		{
			if (a.correlation != b.correlation) return a.correlation > b.correlation;
			const int aa = a.k < 0 ? -a.k : a.k;
			const int ba = b.k < 0 ? -b.k : b.k;
			if (aa != ba) return aa < ba;
			return a.residual < b.residual;
		});

	return results;
}
