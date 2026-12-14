#pragma once

/*
	TxVarDataSource —— 实时回传数据源（VarDataSource 实现）

	U12b：委托 DebugDataBus，为 VariablePlotUI / 动态分析表提供统一读取接口。
	VarDataSource 是 U13 定义的抽象接口，U19 的回放数据源也实现同一接口。

	注意：VarDataSource.h 含 <QtGlobal>，因此本文件用 quint8/quint16/quint32
	（= uint8_t/uint16_t/uint32_t）。DebugDataBus 用 C 类型，此处做薄转换。
*/

#include "VarDataSource.h"

class DebugDataBus;

class TxVarDataSource : public VarDataSource
{
public:
	explicit TxVarDataSource(const DebugDataBus *bus);
	~TxVarDataSource() override;

	/* VarDataSource 接口 */
	bool hasData(quint8 cpuId) const override;
	bool readSlot(quint8 cpuId, quint16 slot, quint32 &value) const override;
	bool isGap(quint8 cpuId, quint16 slot) const override;
	bool isSlotGap(quint8 cpuId, quint16 slot) const override;

private:
	const DebugDataBus *mp_bus;
};
