#pragma once

/*
	ConfigDownloadState —— 配置下发状态机（U17a）

	对应 04 号文 U17 / 03 §3.2.4（两次上电引导）。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	状态机：
	  DL_IDLE ──start()──→ DL_DOWNLOADING ──commit OK──→ DL_AWAITING_REBOOT
	                              │                            │
	                              ├──commit fail──→ DL_FAILED  ├──boot_seq 变──→ DL_ACTIVE
	                              │                            └──超时/不匹配──→ DL_FAILED
	                              └──frag timeout──→ DL_FAILED

	硬约束：DL_ACTIVE 只由 boot_seq 变化或 cycle_counter 归零触发，不由上位机推断。
*/

#include <stdint.h>

/* 下发状态 */
enum DlState
{
	DL_IDLE = 0,			// 未下发
	DL_DOWNLOADING,			// 下发中
	DL_AWAITING_REBOOT,		// 已落盘 · 待下电重上电
	DL_ACTIVE,				// 已生效
	DL_FAILED				// 失败
};

/* 失败原因（映射 TxState/TxFailReason） */
enum DlFailReason
{
	DL_FAIL_NONE = 0,
	DL_FAIL_FRAG_TIMEOUT,
	DL_FAIL_NAK,
	DL_FAIL_COMMIT_TIMEOUT,
	DL_FAIL_COMMIT_NVM,
	DL_FAIL_COMMIT_CRC,
	DL_FAIL_CONFIG_MISMATCH,	// 配置序号不一致（设备仍在跑旧配置）
	DL_FAIL_REBOOT_TIMEOUT,		// 等待重上电超时
	DL_FAIL_BUSY				// 设备在运行/等待放行态拒绝下发（BUSY）
};

class ConfigDownloadState
{
public:
	ConfigDownloadState();

	/* ---- 事件 ---- */
	void onStart();					// 开始下发
	void onCommitResult(bool ok);	// 整包回执（ok=true → 已落盘）
	void onTxFailed(int failReason);	// 传输失败（TxFailReason 映射）
	void onBootSeqChanged();		// boot_seq 变化 → 已生效
	void onConfigMismatch();		// 回传配置序号不一致
	void onRebootTimeout();			// 等待重上电超时
	void onReset();					// 回到未下发

	/* ---- 观测 ---- */
	DlState state() const;
	DlFailReason failReason() const;
	bool canDownload() const;		// 是否可发起新下发
	bool isTerminal() const;		// 是否终态（ACTIVE/FAILED）

	/* ---- 进度 ---- */
	void setProgress(int fragDone, int fragTotal);
	int fragDone() const;
	int fragTotal() const;

	/* ---- 中文状态文本 ---- */
	const char *stateName() const;

private:
	DlState m_state;
	DlFailReason m_failReason;
	int m_fragDone;
	int m_fragTotal;
};
