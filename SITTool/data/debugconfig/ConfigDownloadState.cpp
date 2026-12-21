#include "ConfigDownloadState.h"

ConfigDownloadState::ConfigDownloadState()
	: m_state(DL_IDLE), m_failReason(DL_FAIL_NONE),
	  m_fragDone(0), m_fragTotal(0)
{
}

/* ---- 事件 ---- */

void ConfigDownloadState::onStart()
{
	if (m_state == DL_DOWNLOADING)
		return;	// 已在下发中，忽略重复 start
	m_state = DL_DOWNLOADING;
	m_failReason = DL_FAIL_NONE;
	m_fragDone = 0;
}

void ConfigDownloadState::onCommitResult(bool ok)
{
	if (m_state != DL_DOWNLOADING)
		return;
	if (ok)
		m_state = DL_AWAITING_REBOOT;
	else
	{
		m_state = DL_FAILED;
		m_failReason = DL_FAIL_COMMIT_NVM;
	}
}

void ConfigDownloadState::onTxFailed(int failReason)
{
	if (m_state != DL_DOWNLOADING)
		return;
	m_state = DL_FAILED;
	/* TxFailReason → DlFailReason 映射 */
	switch (failReason)
	{
	case 1: m_failReason = DL_FAIL_FRAG_TIMEOUT; break;
	case 2: m_failReason = DL_FAIL_NAK; break;
	case 3: m_failReason = DL_FAIL_COMMIT_TIMEOUT; break;
	case 4: m_failReason = DL_FAIL_COMMIT_NVM; break;
	case 5: m_failReason = DL_FAIL_COMMIT_CRC; break;
	case 6: m_failReason = DL_FAIL_BUSY; break;
	default: m_failReason = DL_FAIL_FRAG_TIMEOUT; break;
	}
}

void ConfigDownloadState::onBootSeqChanged()
{
	/* 硬约束：已生效只由 boot_seq 变化触发 */
	if (m_state == DL_AWAITING_REBOOT)
		m_state = DL_ACTIVE;
}

void ConfigDownloadState::onConfigMismatch()
{
	if (m_state == DL_AWAITING_REBOOT || m_state == DL_DOWNLOADING)
	{
		m_state = DL_FAILED;
		m_failReason = DL_FAIL_CONFIG_MISMATCH;
	}
}

void ConfigDownloadState::onRebootTimeout()
{
	if (m_state == DL_AWAITING_REBOOT)
	{
		m_state = DL_FAILED;
		m_failReason = DL_FAIL_REBOOT_TIMEOUT;
	}
}

void ConfigDownloadState::onReset()
{
	m_state = DL_IDLE;
	m_failReason = DL_FAIL_NONE;
	m_fragDone = 0;
	m_fragTotal = 0;
}

/* ---- 观测 ---- */

DlState ConfigDownloadState::state() const { return m_state; }
DlFailReason ConfigDownloadState::failReason() const { return m_failReason; }

bool ConfigDownloadState::canDownload() const
{
	return (m_state == DL_IDLE || m_state == DL_FAILED || m_state == DL_ACTIVE);
}

bool ConfigDownloadState::isTerminal() const
{
	return (m_state == DL_ACTIVE || m_state == DL_FAILED);
}

/* ---- 进度 ---- */

void ConfigDownloadState::setProgress(int fragDone, int fragTotal)
{
	m_fragDone = fragDone;
	m_fragTotal = fragTotal;
}

int ConfigDownloadState::fragDone() const { return m_fragDone; }
int ConfigDownloadState::fragTotal() const { return m_fragTotal; }

const char *ConfigDownloadState::stateName() const
{
	switch (m_state)
	{
	case DL_IDLE:				return "未下发";
	case DL_DOWNLOADING:		return "下发中";
	case DL_AWAITING_REBOOT:	return "已落盘 · 待下电重上电";
	case DL_ACTIVE:				return "已生效";
	case DL_FAILED:				return "失败";
	default:					return "未知";
	}
}
