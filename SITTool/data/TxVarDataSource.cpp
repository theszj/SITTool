#include "TxVarDataSource.h"
#include "debugconfig/DebugDataBus.h"

TxVarDataSource::TxVarDataSource(const DebugDataBus *bus)
	: mp_bus(bus)
{
}

TxVarDataSource::~TxVarDataSource()
{
}

bool TxVarDataSource::hasData(quint8 cpuId) const
{
	if (mp_bus == nullptr) return false;
	return mp_bus->hasData((uint8_t)cpuId);
}

bool TxVarDataSource::readSlot(quint8 cpuId, quint16 slot, quint32 &value) const
{
	if (mp_bus == nullptr) return false;
	if (!mp_bus->isSlotValid((uint8_t)cpuId, (uint16_t)slot))
		return false;
	value = (quint32)mp_bus->readSlot((uint8_t)cpuId, (uint16_t)slot);
	return true;
}

bool TxVarDataSource::isGap(quint8 cpuId, quint16 slot) const
{
	if (mp_bus == nullptr) return true;	// 无数据源 = 全部视为缺口
	return mp_bus->isSlotGap((uint8_t)cpuId, (uint16_t)slot);
}

bool TxVarDataSource::isSlotGap(quint8 cpuId, quint16 slot) const
{
	return isGap(cpuId, slot);
}
