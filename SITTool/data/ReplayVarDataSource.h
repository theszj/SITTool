#pragma once

/*
	ReplayVarDataSource —— 回放数据源（VarDataSource 实现，S10）

	从 DebugRecorder 落盘的 .bin 文件（8 B/条：pktSeq + slot + value）加载录制数据，
	按 pktSeq 分组形成"时间步"，逐组推进回放游标。
	与 TxVarDataSource 同接口，绘图与表格代码零改动（03 §3.5）。

	缺口语义与实时源一致：
	  · 某步某 slot 有记录 → 正常值
	  · 某步某 slot 无记录、但之前有过 → isGap()=true（绘图断线），readSlot() 给上次值
	  · 某步某 slot 从未出现 → hasData()=false / isGap()=true

	纯逻辑层 + 薄 Qt 类型（quint8=uint8_t 等），可 g++ 独立测试。
*/

#include "VarDataSource.h"
#include <stdint.h>
#include <stddef.h>
#include <vector>

class ReplayVarDataSource : public VarDataSource
{
public:
	ReplayVarDataSource();
	~ReplayVarDataSource() override;

	/* ---- 加载（从 DebugRecorder 的 .bin 格式） ---- */
	/* data/len 为 .bin 文件内容（10 B 头 + n×8 B 条目），加载后按 pktSeq 排序分组 */
	bool loadFromBinary(const uint8_t *data, size_t len);
	bool loadFromFile(const char *path);	// 便捷：读整个文件再调 loadFromBinary
	void clear();

	/* ---- 回放游标控制 ---- */
	/* 推进到下一个 pktSeq 组（一个"时间步"）。到末尾返回 false 并停住 */
	bool stepForward();
	/* 跳到指定步（0 基）。越界返回 false */
	bool seekTo(int stepIndex);
	/* R3/R6-2：按帧下标定位（对齐偏置步进用）与帧数查询 */
	bool seekTo(size_t frameIndex);
	int stepCount() const { return int(m_steps.size()); }
	/* 回到开头（step 0 之前，尚未开始状态） */
	void rewind();

	/* ---- 状态查询 ---- */
	int totalSteps() const { return int(m_steps.size()); }
	int currentStep() const { return m_cursor; }	// -1 = 未开始；0..totalSteps-1 = 当前步
	bool atEnd() const { return m_cursor >= int(m_steps.size()) - 1; }
	bool isLoaded() const { return !m_steps.empty(); }
	uint16_t currentPktSeq() const;
	size_t totalEntries() const { return m_allEntries.size(); }

	/* ---- VarDataSource 接口 ---- */
	bool hasData(quint8 cpuId) const override;
	bool readSlot(quint8 cpuId, quint16 slot, quint32 &value) const override;
	bool isGap(quint8 cpuId, quint16 slot) const override;
	bool isSlotGap(quint8 cpuId, quint16 slot) const override { return isGap(cpuId, slot); }

private:
	/* 单条记录（与 DebugRecorder::RecordEntry 相同布局） */
	struct Entry
	{
		uint16_t pktSeq;
		uint16_t slot;
		uint32_t value;
	};

	/* 一个 pktSeq 组 = 一个"时间步" */
	struct Step
	{
		uint16_t pktSeq;
		size_t beginIdx;	// 在 m_allEntries 中的起始下标（含）
		size_t endIdx;		// 结束下标（不含）
	};

	/* 每 CPU 的回放状态 */
	struct CpuState
	{
		static const int kMaxSlot = 1024;
		uint32_t lastValue[kMaxSlot];
		bool     everValid[kMaxSlot];	// 该 slot 是否曾经出现过
		bool     inCurrentStep[kMaxSlot]; // 当前步是否有记录

		CpuState() { reset(); }
		void reset()
		{
			for (int i = 0; i < kMaxSlot; i++)
			{
				lastValue[i] = 0;
				everValid[i] = false;
				inCurrentStep[i] = false;
			}
		}
	};

	std::vector<Entry> m_allEntries;	// 全部条目，按 pktSeq 排序
	std::vector<Step>  m_steps;			// pktSeq 分组
	int m_cursor = -1;					// 当前步索引（-1 = 未开始）

	/* 多 CPU 支持：录制是一台一个 .bin 文件，
	   但 VarDataSource 接口按 cpuId 查询 —— 加载单文件时固定用一个 cpuId。 */
	CpuState m_state;
	uint8_t  m_loadedCpuId = 0;

	/* 当前步内更新状态 */
	void applyCurrentStep();
};
