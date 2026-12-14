#pragma once

#include <QtGlobal>

/*
	变量数据源抽象

	实时源（周期回传帧）与离线源（回放）共用同一接口，绘图与表格只认这个接口，
	避免两套显示逻辑给出不同结论。

	U13 只给出接口与空实现；U12 用回传帧实现，U19 用回放实现。
*/
class VarDataSource
{
public:
	virtual ~VarDataSource() {}

	//该 CPU 是否已有可用数据（未上电/未放行时为 false）
	virtual bool hasData(quint8 cpuId) const = 0;

	//按槽位取最近一次有效值；槽位无效返回 false
	virtual bool readSlot(quint8 cpuId, quint16 slot, quint32 &value) const = 0;

	//该槽位是否处于缺口（缺口只记录、不插值，绘图应断线）
	virtual bool isGap(quint8 cpuId, quint16 slot) const = 0;

	//S10：与 DebugDataBus::isSlotGap 同名，snapshotValue 直接调用
	virtual bool isSlotGap(quint8 cpuId, quint16 slot) const = 0;
};

/*
	空数据源：未接入回传帧时使用，任何查询都返回"无数据"。
*/
class NullVarDataSource : public VarDataSource
{
public:
	static NullVarDataSource *instance()
	{
		static NullVarDataSource s_instance;
		return &s_instance;
	}

	bool hasData(quint8) const override { return false; }
	bool readSlot(quint8, quint16, quint32 &) const override { return false; }
	bool isGap(quint8, quint16) const override { return true; }
	bool isSlotGap(quint8, quint16) const override { return true; }

private:
	NullVarDataSource() {}
};
