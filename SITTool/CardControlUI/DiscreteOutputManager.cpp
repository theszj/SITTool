#include "DiscreteOutputManager.h"
#include "DiscreteMap.h"

DiscreteOutputManager::DiscreteOutputManager()
	: mp_daq(nullptr), m_activeHigh(DISC_ACTIVE_HIGH_DEFAULT),
	  m_initialized(false), m_lastError(0)
{
	for (int i = 0; i < 4; i++) m_currentData[i] = 0;
}

void DiscreteOutputManager::setDaq(IDaqOut *daq) { mp_daq = daq; }
void DiscreteOutputManager::setActiveLevel(bool highIsActive) { m_activeHigh = highIsActive; }
bool DiscreteOutputManager::activeLevelHigh() const { return m_activeHigh; }
bool DiscreteOutputManager::isInitialized() const { return m_initialized; }
int  DiscreteOutputManager::lastError() const { return m_lastError; }

/* ---- 掩码 ↔ 端口数据 ----
 *  20 路掩码：bit0~4=FCC1, bit8~12=FCC2, bit16~20=FCC3, bit24~28=BFCC
 *  端口数据：每端口 8 位，低 5 位有效
 *  极性：activeHigh ? 写 1 = 有效 : 写 0 = 有效
 */
void DiscreteOutputManager::maskToPorts(uint32_t mask, uint8_t portData[4]) const
{
	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
	{
		uint8_t raw = 0;
		for (int sig = 0; sig < SIG_COUNT; sig++)
		{
			const int ch = DISC_CH(fcc, sig);
			if (mask & (1u << ch))
				raw |= (1u << sig);
		}
		// 极性转换：有效 → 实际电平
		portData[fcc] = m_activeHigh ? raw : uint8_t(~raw & 0x1F);
	}
}

uint32_t DiscreteOutputManager::portsToMask(const uint8_t portData[4]) const
{
	uint32_t mask = 0;
	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
	{
		uint8_t raw = m_activeHigh ? portData[fcc] : uint8_t(~portData[fcc] & 0x1F);
		for (int sig = 0; sig < SIG_COUNT; sig++)
		{
			if (raw & (1u << sig))
				mask |= (1u << DISC_CH(fcc, sig));
		}
	}
	return mask;
}

/* ---- 生命周期 ---- */

int DiscreteOutputManager::init()
{
	if (mp_daq == nullptr) return -1;
	m_lastError = 0;

	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
	{
		const int port = DISC_DAQ_PORT(fcc);
		const int rc = mp_daq->openPort(port);
		if (rc != 0)
		{
			m_lastError = rc;
			for (int j = 0; j < fcc; j++)
				mp_daq->closePort(DISC_DAQ_PORT(j));
			return rc;
		}
	}
	// 初始化为"全部无效"态（高有效=0x00，低有效=0x1F）
	const uint8_t inactive = m_activeHigh ? 0x00 : 0x1F;
	for (int i = 0; i < 4; i++) m_currentData[i] = inactive;
	m_initialized = true;
	return 0;
}

void DiscreteOutputManager::shutdown()
{
	if (mp_daq == nullptr) return;
	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
		mp_daq->closePort(DISC_DAQ_PORT(fcc));
	m_initialized = false;
}

/* ---- 通道操作 ---- */

bool DiscreteOutputManager::setChannel(int ch, bool active)
{
	if (ch < 0 || ch > DISC_MAX_CH) return false;
	if (!m_initialized) return false;

	// 读当前掩码 → 改单 bit → applyMask
	uint32_t mask = portsToMask(m_currentData);
	if (active)
		mask |= (1u << ch);
	else
		mask &= ~(1u << ch);
	return applyMask(mask);
}

bool DiscreteOutputManager::applyMask(uint32_t mask)
{
	if (!m_initialized || mp_daq == nullptr) return false;

	uint8_t portData[4];
	maskToPorts(mask, portData);

	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
	{
		const int port = DISC_DAQ_PORT(fcc);
		const int rc = mp_daq->writePort(port, portData[fcc]);
		if (rc != 0)
		{
			m_lastError = rc;
			return false;
		}
		m_currentData[fcc] = portData[fcc];
	}
	m_lastError = 0;
	return true;
}

int DiscreteOutputManager::readback(uint32_t expectedMask)
{
	if (!m_initialized || mp_daq == nullptr) return -1;

	uint8_t readData[4] = {0};
	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
	{
		const int rc = mp_daq->readPort(DISC_DAQ_PORT(fcc), readData[fcc]);
		if (rc != 0)
		{
			m_lastError = rc;
			return -1;
		}
	}
	m_lastError = 0;

	const uint32_t actualMask = portsToMask(readData);
	const uint32_t diff = actualMask ^ expectedMask;
	if (diff == 0) return 0;

	// 返回第一个不一致的通道号+1
	for (int ch = 0; ch < DISC_TOTAL_CHANNELS; ch++)
	{
		if (diff & (1u << ch))
			return ch + 1;
	}
	return 0;
}

uint32_t DiscreteOutputManager::readMask()
{
	if (!m_initialized || mp_daq == nullptr) return 0;
	uint8_t readData[4] = {0};
	for (int fcc = 0; fcc < DISC_DEV_COUNT; fcc++)
		mp_daq->readPort(DISC_DAQ_PORT(fcc), readData[fcc]);
	return portsToMask(readData);
}

uint32_t DiscreteOutputManager::currentMask() const
{
	return portsToMask(m_currentData);
}
