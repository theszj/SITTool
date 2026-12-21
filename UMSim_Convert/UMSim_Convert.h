#ifndef UMSIM_CONVERT_H
#define UMSIM_CONVERT_H

#include <QMainWindow>
#include <QVector>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <stdint.h>

#include "ui_UMSim_Convert.h"
#include "UMSimConvertForward.h"
#include "UMSimConvertTools.h"
#include "TargetSim/TsSimConfig.h"

class QCheckBox;
class QEvent;
class QGroupBox;
class QTimer;
class TsDiPanel;
class TsFaultPanel;

namespace ts
{
class TsInstance;
struct VarValueSnap;
}

/*
 * 目标机仿真程序主窗口（TS01b 建壳 / TS04 接实例）
 *
 * 历史名 UMSim_Convert 保留：改类名要同步改 4 处 moc 命令行与文件名，
 * 风险大于收益（见 00 号文 D1）。窗口标题已改为「目标机仿真程序」。
 *
 * 本类只做显示与控制：6 个 TsInstance 各自在自己的线程里收发，
 * 窗口每 500 ms 取一次快照刷新卡片，**不做协议解析、不碰 socket**。
 */
class UMSim_Convert : public QMainWindow
{
	Q_OBJECT

public:
	UMSim_Convert(QWidget *parent = 0);
	~UMSim_Convert();

private slots:
	void onInstanceLog(int cpuId, const QString &text);
	void refreshCards();
	void onDiscreteChanged(int device, bool gse, bool writeEnabled, int action);	/* TS15c */
	void onFaultApplyRequested(int cpuSel, int dropRate, int stopTxSec, int corruptMode,
							   int bpLimit, uint32_t missMask, bool halfWrite,
							   int noAckMode, bool wrongSeq, int ackDelayMs);	/* TS16c */
	void onFaultResetAllRequested();											/* TS16c */
	void onPacketLine(int cpuId, bool tx, uint16_t cmd, int len, const QString &hex);	/* TS17 */

private:
	Ui::UMSim_ConvertClass ui;

	/* U1：点击左侧 CPU 卡片（box/label）联动切换选中 CPU */
	bool eventFilter(QObject *watched, QEvent *event) override;

	/* 一张 CPU 卡上需要随状态刷新的控件。TS04 起由 refreshCards() 用实例快照填充。 */
	struct CpuCardUi
	{
		QGroupBox *box;
		QLabel *nameLabel;
		QLabel *stateLabel;
		QLabel *seqLabel;
		QLabel *statLabel;
		QPushButton *powerButton;
		QPushButton *clearNvmButton;
		QPushButton *stopRunButton;

		CpuCardUi()
			: box(nullptr)
			, nameLabel(nullptr)
			, stateLabel(nullptr)
			, seqLabel(nullptr)
			, statLabel(nullptr)
			, powerButton(nullptr)
			, clearNvmButton(nullptr)
			, stopRunButton(nullptr)
		{
		}
	};
	QVector<CpuCardUi> m_cpuCards;

	ts::TsSimConfig m_simConfig;
	QVector<ts::TsInstance *> m_instances;
	TsDiPanel *m_diPanel;			/* TS15c：虚拟 DI（dock） */
	TsFaultPanel *m_faultPanel;		/* TS16c：故障注入（Tab） */
	QTimer *m_refreshTimer;
	bool m_configLoaded;

	/* U1：当前选中的 CPU（0~5）、顶部固定仪表、按 CPU 分隔的事件日志/报文 */
	int m_selectedCpu;
	QPushButton *m_disconnectAllButton;
	QCheckBox *m_allowCfgInRunCheck;

	QGroupBox *m_dashBox;
	QLabel *m_dashTitleLabel;
	QLabel *m_dashStateLabel;
	QLabel *m_dashSeqLabel;
	QLabel *m_dashPpLabels[5];
	QLabel *m_dashActionLabel;

	QStringList m_cpuLogs[6];
	QStringList m_allLogs;
	QCheckBox *m_logCurrentOnlyCheck;
	QCheckBox *m_logHeartbeatCheck;
	QPushButton *m_logClearButton;
	QPushButton *m_logOpenDiagButton;

	/* U2：变量监视页顶部工具条（固有+动态三循环外部 ELF 变量） */
	QLabel *m_varSummaryLabel;
	QCheckBox *m_forceAllCyclicCheck;
	uint32_t m_lastVarSchemaVersion;
	int m_lastVarSchemaCpu;

	/* TS17：变量监视与报文日志 */
	struct VarRow
	{
		int cpuId;
		int varIdx;

		VarRow() : cpuId(0), varIdx(0) {}
		VarRow(int c, int v) : cpuId(c), varIdx(v) {}
	};
	struct PacketEntry
	{
		int cpuId;
		QStringList cols;
	};
	QVector<VarRow> m_varRows;
	QVector<PacketEntry> m_pendingPackets;
	QVector<QStringList> m_cpuPackets[6];
	QVector<PacketEntry> m_allPackets;
	QCheckBox *m_packetEnableCheck;
	QCheckBox *m_packetDetailCheck;
	QCheckBox *m_pktCurrentOnlyCheck;
	QPushButton *m_packetClearButton;
	QLabel *m_packetCountLabel;
	uint32_t m_packetDropped;

	void initUI();
	void initConnects();
	void initTargetSim();
	QWidget *createCpuCard(int cpuId);
	void selectCpu(int cpuId);
	void updateCardSelectionStyles();
	void updateDashboard();
	void appendLog(const QString &text);
	void reloadLogView();
	void setStatusSummary(const QString &text);
	void refreshFaultStats();		/* TS16c：把快照计数写到面板 */
	void reloadConfig();			/* TS17：停 → 载入 → 重建 → 启动 */
	void buildVarRows();			/* TS17/U1：按当前选中 CPU 的变量建表行 */
	void updateVarTable();			/* TS17：只在变量页可见时刷新 */
	void flushPackets();			/* TS17/U1：按 CPU 分桶入表 */
	void reloadPacketView();
	void applyPacketSettings();		/* TS17：把"记录/详细"推给所有实例 */
	void applyAllowCfgInRun();		/* U1：推送"允许运行中下发"到所有实例 */
	void applyHeartbeatLogSetting();/* U1：推送"显示周期心跳"到所有实例 */
	void applyForceAllCyclic();		/* U2：推送"固有桩变量也改用三循环"到所有实例 */
	QString formatVarValue(const ts::VarValueSnap &v, int type, int width) const;

	bool loadSimConfig(bool verbose);
	void rebuildInstances();
	void startAllInstances();
	void stopAllInstances();
	void powerOnAllInstances();		/* U1：一键全部上电（未启动先启动，已启动调 powerOn） */
	void stopCoreAllInstances();	/* U1：全部停核心进 STOP（保持 UDP 在线待下发） */
	void clearNvmOnCard(int cpuId);
	void powerOnOnCard(int cpuId);
	void updateSummary();
};

#endif // UMSIM_CONVERT_H
