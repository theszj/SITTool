#ifndef TS_FAULT_PANEL_H
#define TS_FAULT_PANEL_H

/*
 * TsFaultPanel.h —— 故障注入面板（TS16c）
 *
 * 放在主窗口「故障注入」Tab 里（代码插入，不改 .ui）：
 *   · 目标 CPU：全部 / CPU0~CPU5；"全部"只是批量应用，不是共享状态；
 *   · 9 个开关：丢帧率、停发秒数、配置损坏、断点上限、抑制命中、
 *     NVM 半写、不应答（关/全部/仅第 N 片）、seq 错位、ack 延迟；
 *   · 面板按 CPU 暂存"上次应用的值"，切换 CPU 时显示该目标的值；
 *   · 点「应用」才下发；「全部关闭并恢复」把所有实例 resetFaults()。
 *
 * 本类只做 UI 与取值，不碰实例线程；下发由主窗口按 cpuSel 分发。
 * 开关不持久化：实例重建后面板回默认（resetToDefaults）。
 */

#include <QWidget>
#include <stdint.h>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

class TsFaultPanel : public QWidget
{
	Q_OBJECT

public:
	explicit TsFaultPanel(QWidget *parent = 0);
	~TsFaultPanel();

	int selectedCpu() const;			/* -1 = 全部；0~5 = CPU */
	void setSelectedCpu(int cpuId);		/* U1：卡片点击联动切换（0~5，-1 = 全部） */
	void setStatsText(const QString &text);
	void resetToDefaults();				/* 实例重建后调用：面板回默认，不下发 */

signals:
	/* noAckMode：0=关 / -1=全部不回 / 1..16=仅第 N 片一次 */
	void applyRequested(int cpuSel, int dropRate, int stopTxSec, int corruptMode,
						int bpLimit, uint32_t missMask, bool halfWrite,
						int noAckMode, bool wrongSeq, int ackDelayMs);
	void resetAllRequested();
	void cpuSelectionChanged(int cpuSel);

private slots:
	void onCpuChanged(int index);
	void onNoAckModeChanged(int index);
	void onApplyClicked();
	void onResetAllClicked();

private:
	struct Values
	{
		int dropRate;
		int stopTxSec;
		int corruptMode;
		int bpLimit;
		uint32_t missMask;
		bool halfWrite;
		int noAckMode;
		bool wrongSeq;
		int ackDelayMs;

		Values();
	};

	void buildUi();
	Values readWidgets() const;
	void writeWidgets(const Values &v);
	void loadValues(int sel);
	void storeValues(int sel);
	void setStatus(const QString &text);

	QComboBox *m_cpuCombo;
	QSpinBox *m_dropSpin;
	QSpinBox *m_stopTxSpin;
	QComboBox *m_corruptCombo;
	QSpinBox *m_bpSpin;
	QCheckBox *m_miss[5];
	QCheckBox *m_halfCheck;
	QComboBox *m_noAckCombo;
	QSpinBox *m_noAckFragSpin;
	QCheckBox *m_wrongSeqCheck;
	QSpinBox *m_delaySpin;
	QPushButton *m_applyButton;
	QPushButton *m_resetButton;
	QLabel *m_statusLabel;
	QLabel *m_statsLabel;

	Values m_values[7];		/* 0=全部，1..6=CPU0..5 */
	int m_lastSel;
};

#endif /* TS_FAULT_PANEL_H */
