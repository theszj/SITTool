#include "TsDiscrete.h"

namespace ts
{

DiEvent::DiEvent()
	: device(0)
	, signal(0)
	, action(DiActionNone)
	, masked(false)
	, effective(false)
{
}

DiscreteBank::DiscreteBank()
{
	reset();
}

void DiscreteBank::reset()
{
	/* 初始：GSE 与 FLASH_WR_EN 高，其余低（见头文件"初始电平"） */
	for (int d = 0; d < kDiDeviceCount; ++d)
	{
		m_bits[d] = (uint8_t)((1u << SIG_GSE) | (1u << SIG_FLASH_WR_EN));
	}
}

bool DiscreteBank::valid(uint8_t device, uint8_t signal) const
{
	return device < (uint8_t)kDiDeviceCount && signal < (uint8_t)kDiSignalCount;
}

bool DiscreteBank::setLevel(uint8_t device, uint8_t signal, bool levelIn, DiEvent *ev)
{
	if (!valid(device, signal))
	{
		return false;
	}

	const uint8_t bit = (uint8_t)(1u << signal);
	const bool old = (m_bits[device] & bit) != 0;
	if (old == levelIn)
	{
		return false;		/* 电平没变：不产生边沿，也不写 ev */
	}

	if (levelIn)
	{
		m_bits[device] = (uint8_t)(m_bits[device] | bit);
	}
	else
	{
		m_bits[device] = (uint8_t)(m_bits[device] & (uint8_t)~bit);
	}

	DiEvent e;
	e.device = device;
	e.signal = signal;

	if (signal == (uint8_t)SIG_GSE)
	{
		/* GSE 本身不产生动作；但它会改变写使能的有效值，必须通知调用方 */
		const bool wr = level(device, (uint8_t)SIG_FLASH_WR_EN);
		const bool oldEnabled = old && wr;
		const bool newEnabled = levelIn && wr;
		if (oldEnabled != newEnabled)
		{
			e.action = DiActionFlashWrEnChanged;
			e.effective = newEnabled;
		}
		else
		{
			e.effective = effective(device, signal);
		}
	}
	else if (signal == (uint8_t)SIG_FLASH_WR_EN)
	{
		if (gse(device))
		{
			e.action = DiActionFlashWrEnChanged;
			e.effective = writeEnabled(device);
		}
		else
		{
			e.masked = true;	/* GSE 低：开关动作被忽略，有效值仍为 false */
			e.effective = false;
		}
	}
	else
	{
		/* RESET / ATT / FAIL_RESET：只在上升沿 + GSE 高时产生一次动作。
		   GSE 低时按下只记 masked，不在 GSE 恢复时补发。 */
		if (levelIn && gse(device))
		{
			e.action = actionForSignal(signal);
			e.effective = true;
		}
		else if (levelIn)
		{
			e.masked = true;
			e.effective = false;
		}
		else
		{
			e.effective = false;
		}
	}

	if (ev != NULL)
	{
		*ev = e;
	}
	return true;
}

bool DiscreteBank::setMask(uint8_t device, uint8_t maskIn, DiEvent *events, size_t maxEvents)
{
	if (device >= (uint8_t)kDiDeviceCount)
	{
		return false;
	}

	const uint8_t target = (uint8_t)(maskIn & (uint8_t)kDiBitMask);
	const int order[kDiSignalCount] = { SIG_GSE, SIG_RESET, SIG_ATT, SIG_FAIL_RESET, SIG_FLASH_WR_EN };

	bool changed = false;
	size_t n = 0;
	for (int i = 0; i < kDiSignalCount; ++i)
	{
		const uint8_t sig = (uint8_t)order[i];
		DiEvent e;
		if (setLevel(device, sig, (target & (uint8_t)(1u << sig)) != 0, &e))
		{
			changed = true;
			if (events != NULL && n < maxEvents)
			{
				events[n++] = e;
			}
		}
	}
	return changed;
}

bool DiscreteBank::level(uint8_t device, uint8_t signal) const
{
	if (!valid(device, signal))
	{
		return false;
	}
	return (m_bits[device] & (uint8_t)(1u << signal)) != 0;
}

bool DiscreteBank::effective(uint8_t device, uint8_t signal) const
{
	if (!valid(device, signal))
	{
		return false;
	}
	if (signal == (uint8_t)SIG_GSE)
	{
		return gse(device);
	}
	return gse(device) && level(device, signal);
}

bool DiscreteBank::gse(uint8_t device) const
{
	return level(device, (uint8_t)SIG_GSE);
}

bool DiscreteBank::writeEnabled(uint8_t device) const
{
	if (device >= (uint8_t)kDiDeviceCount)
	{
		return false;
	}
	return gse(device) && level(device, (uint8_t)SIG_FLASH_WR_EN);
}

uint8_t DiscreteBank::mask(uint8_t device) const
{
	if (device >= (uint8_t)kDiDeviceCount)
	{
		return 0;
	}
	return (uint8_t)(m_bits[device] & (uint8_t)kDiBitMask);
}

const char *DiscreteBank::deviceName(uint8_t device)
{
	/* DiscreteMap.h 增删设备时这里会编译失败，提醒同步面板行数与映射 */
	static_assert(kDiDeviceCount == 4, "DISC_DEV_COUNT changed: update deviceName() and DI panel");
	static const char *kNames[4] = { "FCC1", "FCC2", "FCC3", "BFCC" };
	return device < (uint8_t)kDiDeviceCount ? kNames[device] : "?";
}

const char *DiscreteBank::signalName(uint8_t signal)
{
	static_assert(kDiSignalCount == 5, "SIG_COUNT changed: update signalName() and DI panel");
	static const char *kNames[5] = { "GSE", "DIF_RESET", "DIF_ATT", "DIF_FAIL_RESET", "DIF_FLASH_WR_EN" };
	return signal < (uint8_t)kDiSignalCount ? kNames[signal] : "?";
}

const char *DiscreteBank::actionName(uint8_t action)
{
	switch (action)
	{
	case DiActionReset:				return "reset";
	case DiActionStop:				return "stop";
	case DiActionFailReset:			return "fail_reset";
	case DiActionFlashWrEnChanged:	return "flash_wr_en";
	default:						return "none";
	}
}

int DiscreteBank::channel(uint8_t device, uint8_t signal)
{
	if (device >= (uint8_t)kDiDeviceCount || signal >= (uint8_t)kDiSignalCount)
	{
		return -1;
	}
	return (int)DISC_CH(device, signal);
}

uint8_t DiscreteBank::actionForSignal(uint8_t signal)
{
	switch (signal)
	{
	case SIG_RESET:			return (uint8_t)DiActionReset;
	case SIG_ATT:			return (uint8_t)DiActionStop;
	case SIG_FAIL_RESET:	return (uint8_t)DiActionFailReset;
	default:				return (uint8_t)DiActionNone;
	}
}

} /* namespace ts */
