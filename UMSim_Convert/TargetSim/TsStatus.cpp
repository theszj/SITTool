#include "TsStatus.h"

#include "../../shared/proto/proto_def.h"

namespace ts
{

/* 本地枚举必须与协议同值：改 proto_def.h 而漏改这里，编译期就报错 */
SIT_STATIC_ASSERT(kStateBoot == SIT_DBG_STATE_BOOT, "state boot mismatch");
SIT_STATIC_ASSERT(kStateReady == SIT_DBG_STATE_READY, "state ready mismatch");
SIT_STATIC_ASSERT(kStateRun == SIT_DBG_STATE_RUN, "state run mismatch");
SIT_STATIC_ASSERT(kStateDegraded == SIT_DBG_STATE_DEGRADED, "state degraded mismatch");
SIT_STATIC_ASSERT(kStateSafeMode == SIT_DBG_STATE_SAFE_MODE, "state safe mismatch");
SIT_STATIC_ASSERT(kStateFault == SIT_DBG_STATE_FAULT, "state fault mismatch");

SIT_STATIC_ASSERT(kFlagConfigValid == SIT_DBG_FLAG_CONFIG_VALID, "flag config mismatch");
SIT_STATIC_ASSERT(kFlagDegraded == SIT_DBG_FLAG_DEGRADED, "flag degraded mismatch");
SIT_STATIC_ASSERT(kFlagSafeMode == SIT_DBG_FLAG_SAFE_MODE, "flag safe mismatch");
SIT_STATIC_ASSERT(kFlagNvmErr == SIT_DBG_FLAG_NVM_ERR, "flag nvm mismatch");
SIT_STATIC_ASSERT(kFlagPreErr == SIT_DBG_FLAG_PRE_ERR, "flag pre mismatch");
SIT_STATIC_ASSERT(kFlagHookErr == SIT_DBG_FLAG_HOOK_ERR, "flag hook mismatch");
SIT_STATIC_ASSERT(kFlagGoActive == SIT_DBG_FLAG_GO_ACTIVE, "flag go mismatch");

uint8_t statusFlags(bool rtLoaded, uint16_t unregMask, bool goActive, bool nvmOk)
{
	uint8_t flags = 0;

	if (!rtLoaded)
	{
		/* SAFE_MODE：配置没加载，既不置 CONFIG_VALID，也不置 DEGRADED */
		flags = (uint8_t)(flags | (uint8_t)kFlagSafeMode);
	}
	else
	{
		flags = (uint8_t)(flags | (uint8_t)kFlagConfigValid);
		if (unregMask != 0)
		{
			flags = (uint8_t)(flags | (uint8_t)kFlagDegraded);
		}
		if (goActive)
		{
			flags = (uint8_t)(flags | (uint8_t)kFlagGoActive);
		}
	}

	if (!nvmOk)
	{
		flags = (uint8_t)(flags | (uint8_t)kFlagNvmErr);
	}
	return flags;
}

uint8_t statusState(bool rtLoaded, uint16_t unregMask, bool goActive)
{
	if (!rtLoaded)
	{
		return (uint8_t)kStateSafeMode;
	}
	if (unregMask != 0)
	{
		return (uint8_t)kStateDegraded;
	}
	if (goActive)
	{
		return (uint8_t)kStateRun;
	}
	return (uint8_t)kStateReady;
}

/* ------------------------------------------------------------------
 * 持续漏命中
 * ------------------------------------------------------------------ */

MissWatch::MissWatch()
	: m_expected(0)
	, m_hitMask(0)
	, m_threshold((uint8_t)kDefaultThreshold)
{
	for (int i = 0; i < 16; ++i)
	{
		m_missCnt[i] = 0;
	}
}

void MissWatch::configure(uint16_t expectedMask, uint8_t threshold)
{
	m_expected = expectedMask;
	m_hitMask = 0;
	m_threshold = (threshold == 0) ? (uint8_t)kDefaultThreshold : threshold;
	for (int i = 0; i < 16; ++i)
	{
		m_missCnt[i] = 0;
	}
}

void MissWatch::resetCounters()
{
	m_hitMask = 0;
	for (int i = 0; i < 16; ++i)
	{
		m_missCnt[i] = 0;
	}
}

void MissWatch::onPointHit(uint8_t ppId)
{
	if (ppId >= 16)
	{
		return;
	}
	m_hitMask = (uint16_t)(m_hitMask | (uint16_t)(1u << ppId));
	m_missCnt[ppId] = 0;
}

void MissWatch::endCycle(uint16_t &missMask, uint16_t &newlyDegraded)
{
	missMask = 0;
	newlyDegraded = 0;

	for (uint8_t pp = 0; pp < 16; ++pp)
	{
		const uint16_t bit = (uint16_t)(1u << pp);
		if ((m_expected & bit) == 0)
		{
			continue;
		}

		if ((m_hitMask & bit) != 0)
		{
			m_missCnt[pp] = 0;
			continue;
		}

		missMask = (uint16_t)(missMask | bit);
		if (m_missCnt[pp] < 0xFFFFu)
		{
			++m_missCnt[pp];
		}
		if (m_missCnt[pp] >= (uint16_t)m_threshold)
		{
			/* 降级：移出 expected，之后不再计漏；单向，本次上电内不恢复 */
			m_expected = (uint16_t)(m_expected & (uint16_t)~bit);
			m_missCnt[pp] = 0;
			newlyDegraded = (uint16_t)(newlyDegraded | bit);
		}
	}

	m_hitMask = 0;
}

uint8_t MissWatch::missCount(uint8_t ppId) const
{
	if (ppId >= 16)
	{
		return 0;
	}
	return (m_missCnt[ppId] > 255u) ? 255u : (uint8_t)m_missCnt[ppId];
}

} /* namespace ts */
