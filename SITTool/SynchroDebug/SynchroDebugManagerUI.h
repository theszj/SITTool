#pragma once

#include <QWidget>
#include <QAction>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QStyledItemDelegate>
#include <QItemDelegate>
#include <QAbstractItemModel>
#include <QModelIndex> 
#include <QInputDialog>
#include <QMessageBox>
#include <QPixmap>
#include <QThread>
#include <QTimer>
#include <QMutex>
#include <QSet>
#include <QHash>

#include "ui_SynchroDebugManagerUI.h"
#include "SITToolForward.h"
#include "Data/DataManager.h"
#include "../SITToolTools.h"
#include "../RibbonWindow/GalleryItems.h"
#include "TestRunControlUI/Setting/ConnectConfigUI.h"
#include "../Elf/ElfData/GlobalVarInfo.h"
#include "PlotUI/graph/variable/GVNameTypeSelectUI.h"
#include "../PlotUI/VariablePlotUI.h"		// R2/D5：绑定上下文快照类型 SnapshotBinding

// U15b: 离散量输出管理器（纯 C++，无 Q_OBJECT，不含 proto_def.h）
#include "../CardControlUI/DiscreteOutputManager.h"
// S08: IDaqOut 的 Art_DAQ 实现（补上 U15 只有抽象、没有实现的缺口）
#include "../CardControlUI/ArtDaqOut.h"
// 00c Step 6: 采集变量选择结果（DcPickedSample 需要完整类型）
#include "../DebugConfigUI/DcSamplePicker.h"
// S07: 四类异常判定与五元组日志（纯 C++，无 Qt，可直接做成员）
#include "../data/debugconfig/ExceptionLog.h"
// S04: 0x14 状态帧结构 + 每台的下发状态机（两次上电判据）
#include "../data/debugconfig/DebugStatusMeta.h"
#include "../data/debugconfig/ConfigDownloadState.h"
// S09: 存盘（二进制 + CSV + meta）
#include "../data/debugconfig/DebugRecorder.h"
// S10: 回放数据源
#include "../data/ReplayVarDataSource.h"

class VariablePlotUI;
class SolidifyUI;
class MulticastThreadWork;
class CPURunControlManager;
class UDPOperWorker;
class DcPreviewPanel;
class DebugConfigUI;
class SynchroDebugManagerUI : public QWidget
{
	Q_OBJECT

public:


public:
	SynchroDebugManagerUI(QWidget* parent = nullptr);
	~SynchroDebugManagerUI();

	//主类调用生成工具栏
	void installToolBar(RibbonPage *page);

	//根据配置文件更新界面FCC名称 key:FCCname value:配置信息  fccNameList：按照文本顺序的Fccname
	void initFccNameUI(const QMap<QString, QList<MulticastPortInfo>> &fccMulticastPortInfoMap,const QList<QString> &fccNameList);

	//获取当前动态分析表的变量（U47：取消勾选列后，表内全部行即为绘图集合）
	QList<GVNameType> currentDynamicGvInfoList() const;

	/* U47：绘图界面「变量配置」共用同一个采集变量选择框（不带绘图配置区）。
	   preselect = 当前已绘图变量（用于预勾选）；out = 用户新选的变量。
	   返回 false 表示取消 / 空态跳转，调用方不要动绘图。 */
	bool pickPlotVariables(const QList<GVNameType> &preselect, QList<GVNameType> &out);

	/* 00c Step 4：由主窗口喂配置数据刷新本页预览面板（跨 CPU，4 列） */
	void syncPreviewFrom(DebugConfigUI *src);
	/* 00c Step 4/6：绑定调试配置页。"选择变量"与"配置下发"都要从它取 configStore，
	   不绑定就会报"调试配置页尚未初始化"。 */
	void setConfigPage(DebugConfigUI *debugConfigUI);
	/* 00c Step 6：把选中的采集变量填进动态分析表（同时更新 m_currentReadDataGvInfoList） */
	void fillDynamicTableFromSamples(const QList<DcPickedSample> &samples);

	/* ---- D1：数据记录状态（常驻状态区三态：未记录 / 记录中 / 已停止） ---- */
	enum RecordState
	{
		RecordIdle = 0,		// 未记录
		RecordActive,		// ● 记录中
		RecordStopped		// 已停止
	};
	RecordState recordState() const { return m_recordState; }

public slots:

	void slotToolBarActionClicked();									//工具栏槽函数
	
	void slotChangeStructure(const QString &cpuName, const QColor &color);
	//void slotDataReceive(int cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t adddress, QByteArray payload);

	void slotButtonClicked();

	/* 构型状态按钮（每台 CPU 右侧那个 20×20 的小圆点）：
	   灰 = 未构型 → 点击单独构型该 CPU；
	   绿 = 已构型 → 点击取消构型状态（协议无取消命令，只复位上位机状态）；
	   红 = 构型失败 → 点击重新构型。 */
	void slotStructureButtonClicked();
	
	//执行状态反馈
	void slotRunStateFeedback(const CmdType &cmdType, const QString & cpuName, bool isSuccess);

	/* 00c Step 7：单台配置下发结果（成功=已落盘待重上电，失败=原因码）
	   由 CPURunControlManager 转发 MulticastThreadWork::signalConfigDownloadResult 而来
	   S07：lastFragNo = 失败时最后处理到的片号（1 基），用于定位"卡在第几片" */
	void slotConfigDownloadResult(const QString &cpuFullName, bool success, int failReason, int lastFragNo);

	/* S06：单台下发进度（fragNo 为 1 基当前片号），由 CPURunControlManager 转发而来 */
	void slotConfigDownloadProgress(const QString &cpuFullName, int fragNo, int fragCnt);

	/* S03：回传快照 → 动态分析表"值"列。与绘图读同一份绑定，保证表与曲线同源。 */
	void slotRefreshDynamicTableValues(int cpuId, quint32 dirtyCount);

	/* S05：1 s 一次的链路统计（在线数 / 丢包率 / 数据中断）。 */
	void slotRefreshLinkStatus();

	/* S04（A-2）：0x14 调试状态帧到达（已解析，CPU 号已与帧头交叉校验）。
	   职责：判"已生效"（boot_seq 变化 + config_seq 对上）、填断点 k/m、
	   记上电次数与时间、以及给"目标机无响应"异常提供时间戳。 */
	void slotDebugStatus(const QString &cpuFullName, const DebugStatus &st);

	/* ---- S09：数据记录（存盘） ---- */

	/* 开始记录。前置：① 下发过配置（有槽位清单）；② 各台配置序号一致（03 §3.4.2 硬规则 4）。
	   不满足时弹提示并拒绝 —— 存一张"看起来正常但完全错"的数据比不存更糟。
	   silent=true：R4 自动记录触发时静默开始（不弹成功模态框）。 */
	void startRecording(bool silent = false);
	/* 停止记录：每台写一个 <cpu>.bin + 一份 record.json，并**读回自检**逐点一致。 */
	void stopRecording();
	/* 导出 CSV（每台一个 <cpu>.csv，列：变量名,周期,值）。 */
	void exportRecordingCsv();
	bool isRecording() const { return m_recording; }

	/* 每拍从数据桥取一次全量槽位值（由 signalDataSnapshotPushed 驱动） */
	void slotRecordSample(int cpuId, quint32 dirtyCount);

	/* ---- S10：回放 ---- */

	/* 加载录制文件（选目录或选 record.json）并开始回放 */
	void loadReplay();
	/* 播放 / 暂停 */
	void toggleReplayPlay();
	/* 停止回放，恢复实时数据源 */
	void stopReplay();
	/* 回放倍速（1× / 2× / 4×） */
	void setReplaySpeed(int speed);
	bool isReplaying() const { return m_replaying; }
	/* D5：回放步进驱动中（供绘图/动态表屏蔽实时快照混入） */
	bool isReplayStepPushing() const { return m_replayStepPushing; }
	/* R3：离线对齐保存后应用到当前回放（同一目录才生效；立即按新 shiftK 重放到第 0 步并刷新） */
	void applyReplayAlignmentToActive(const QString &recordDir, const QMap<int, int> &shifts);
	/* R1：回放期间重新选变量后，按当前步立即刷新动态表与绘图 */
	void refreshReplayVariableView();

	/* ---- D3：记录设置 ---- */

	/* 记录范围摘要（只读）：CPU 台数 / 变量数 / 槽位数；未下发时给出提示 */
	QString recordScopeSummary() const;
	/* 打开「记录设置」对话框（记录根目录、停止后自动导出 CSV、历史记录列表） */
	void openRecordSettingDialog();
	/* 历史记录导出 CSV：选输出目录，读取该目录 record.json + 各台 .bin 解码（不依赖进程内存） */
	void exportHistoryRecordingCsv(const QString &recordDir);
	/* 从历史记录目录进入回放（D3 先定位到该目录选 bin；D5 扩展为目录/record.json 多 CPU 同步回放） */
	void loadReplayFromRecordDir(const QString &recordDir);

	/* ---- S11：离线对齐 ---- */
	void openTimeAlignDialog();

	//反馈日志信息 logState:0:NormalText  1:WarnText  2:ErrorText
	void slotSendLogInfo(const CmdType &cmdType, const QString & logInfo, int logState = 0);


signals:
	void signalStartUDPWorker();		//启动线程
	void signalStopUDPWorker();		//停止线程
	void signalGotoDebugConfigPage();	//请求主窗口切到"调试配置"页（原同步配置区已删）
	/* D1：数据记录状态变化（0=未记录 1=记录中 2=已停止）—— 供按钮联动等使用 */
	void signalRecordStateChanged(int state);
	/* 00c Step 5：配置下发状态变化（主窗口转给顶部状态条常驻显示）
	   level：0=普通 1=待重上电 2=已生效 3=失败 4=下发中 */
	void signalConfigStatusChanged(const QString &status, int level);

	/* S05：顶部状态条补充指标（03 §3.6）
	   · 在线数按"最近 3 s 内收到回传帧"算，只统计有以太网通道的 6 台（BFCC 无以太网）
	   · 丢包率 = ΣgapPackets / (ΣtotalFrames + ΣgapPackets)；lossPercent < 0 表示还没有样本
	   · rxAlive：从没来过数据时恒 true（还没开始，不是中断） */
	void signalOnlineCountChanged(int online, int total);
	void signalLinkStatsChanged(double lossPercent, bool rxAlive, const QString &lastOkText);

	/* S04：断点登记 k/m（来自 0x14 状态帧）。
	   limit < 0 = 设备报告"不适用"（走插桩方式，没有断点数概念），状态条显示"不适用（插桩）"。 */
	void signalBreakpointsChanged(int used, int limit);

private:
	Ui::SynchroDebugManagerUI ui;

	void initUI();
	void initConnect();
	
	QList<FccConfigUIInfo> m_fccConfigUIInfoList;
	/*
	工具栏
	*/
	QAction* mp_actionSetting = nullptr;					//通信配置	
	QAction* mp_actionElf = nullptr;						//ELF
	QAction* mp_actionSolidify = nullptr;					//固化
	QAction* mp_oneClickStructure = nullptr;				//一键构型
	QAction* mp_cancelStructure = nullptr;					//取消构型（U53）
	QAction *mp_actionPlotLayout = nullptr;					//绘图布局
	QAction* mp_actionDo = nullptr;							//离散量

	/*
		FCC(1-4)CPU(1-2)执行管理
	*/
	QList<QAction *>m_actionList;
	QMap<QString, CPURunControlManager*> m_CPURunControlManagerMap;	//key:cpuFullName(FCCName+CPUName) value:FCC(1-4)CPU(1-2)执行管理类

	// U15b: 离散量输出管理器（停止/复位改离散量后使用）
	DiscreteOutputManager *mp_discreteOut = nullptr;
	/* S08：离散量板卡的 DAQ 实现。**U15b 遗留缺陷**：管理器此前从未被 new 过，
	   所以 applyDiscreteToSelected 每台都在 `mp_discreteOut == nullptr` 处 continue，
	   "停止/复位改离散量"实际一直是空转。这里补实例化 + 注入 Art_DAQ 实现。 */
	ArtDaqOut *mp_daqOut = nullptr;
	void initDiscreteOutput();

	/* S08：readback 校验的期望掩码（setChannel 之后的上位机侧状态） */
	uint32_t m_pendingDiscreteMask = 0;
	/* S08：延时读回校验（输出建立需要时间，立即读会读到旧电平） */
	void slotVerifyDiscreteOutput();

	/* 按 FCC 名往对应控制台打一行（离散量是设备级异常，没有单一 CPU） */
	void appendFccLog(const QString &fccName, const QString &text, int logState,
		const QString &channel = QString());

	/* ---- S09：记录 ----
	   RecordEntry 只有 (pktSeq, slot, value)、**没有 cpuId**，多台混一个文件 slot 会重复。
	   所以一台一份 DebugRecorder，落盘成 <时间戳>/ 目录：每台一个 .bin + 一份 record.json。 */
	bool m_recording = false;
	/* D1/D2：记录状态（三态；显示在 Ribbon「数据记录」组末尾的状态区，由主窗口刷新） */
	RecordState m_recordState = RecordIdle;
	void setRecordState(RecordState state);
	/* D1：停止记录内部实现（不含权限门禁；供 stopRecording 与「结束测试(清配置)」自动停止共用） */
	void stopRecordingInternal();
	/* D4：导出结果统一弹窗（输出目录/文件数/总条数/覆盖数/失败项，可选「打开目录」） */
	void showCsvExportResult(const QString &outDir, int written, int totalEntries,
		int overwritten, const QStringList &failed);
	/* D5：停止回放内部实现（showFeedback=false 用于「加载回放」切新记录前静默停旧回放） */
	void stopReplayInternal(bool showFeedback);
	QString m_recordDir;
	QString m_recordTimeText;
	QString m_recordStartTimeText;	// R1/R4：格式化后的开始时间（yyyy-MM-dd HH:mm:ss）
	QMap<int, DebugRecorder> m_recorders;
	/* R1：下发时刻冻结的配置快照（每台 CPU 完整 DebugConfig + varDefs + 控制周期） */
	QMap<int, DebugConfig> m_deployedConfigs;
	QMap<int, QVector<DeployedVarDef>> m_deployedVarDefs;
	quint32 m_deployedCycleUs = 10000;
	/* R4：下发配置后自动开始记录（时机 4A） */
	bool m_autoRecordArmed = false;
	QMap<int, quint32> m_autoRecordTargetSeqs;
	QMap<int, quint32> m_autoRecordBaselineValidFrames;	// R4 兜底：预约时有效匹配帧基线
	void tryFireAutoRecord(const QString &cpuFullName);
	/* 下发成功时登记，记录就按这些槽位取数（与下发的数据同源） */
	QMap<int, QVector<quint16>> m_recordSlotsByCpu;
	QMap<int, QHash<quint16, QString>> m_slotVarNameByCpu;
	QMap<int, quint32> m_configSeqByCpu;
	QMap<int, quint32> m_clearSeqByCpu;	/* U3：记录主动下发空配置的 seq（0 = 正常测试配置） */

	/* ---- S04：0x14 调试状态的每台跟踪 ----
	   为什么按 cpuId 存：状态帧里自报的 cpu_id 已与帧头交叉校验过，比名字可靠；
	   名字只在打日志时用。 */
	struct DbgStatusTrack
	{
		bool    seen = false;			// 是否收到过状态帧（没收到过就不该判"目标机无响应"）
		qint64  lastStatusMs = 0;		// 最近一帧状态帧时刻
		quint32 bootSeq = 0;			// 当前上电序号
		quint32 configSeq = 0;			// 当前生效配置序号
		uint8_t lastState = 0xFF;		// 上一次状态（0xFF = 还没报过），用于"变化才打日志"
		uint8_t lastFlags = 0xFF;
		quint16 lastUnregMask = 0;		// 未登记程序点掩码（变化才打）
		quint16 lastMissMask = 0;		// 持续漏命中掩码（变化才打）
		bool    announcedActive = false;	// 本轮是否已经报过"已生效"（避免每秒刷一次）
		quint32 announcedMismatchSeq = 0;	// 已报过的"旧配置 seq"（同一值不重复报）
	};
	QMap<int, DbgStatusTrack> m_dbgTrack;
	/* 已向哪些台发过"启周期上报"（每台一次，避免每秒重发） */
	QSet<int> m_statusRequested;

	/* 每台一份下发状态机（S04 起真正用上：onBootSeqChanged 是"已生效"的唯一入口） */
	QMap<int, ConfigDownloadState> m_dlState;

	/* 上电记录落盘（F-11：次数 + 时间）。只有 boot_seq 变化才写一行。 */
	void appendPowerOnRecord(const QString &cpuFullName, const DebugStatus &st);
	/* 已生效台数汇总（避免 6 台各自刷一遍状态条 —— 与 S19 下发进度同一思路） */
	void refreshActiveAggregate();
	/* 状态帧掩码 → "0(表决前),3(输出前)" 这种可读串（查不到描述就只给编号） */
	QString dbgMaskText(quint16 mask) const;

	/* ---- S10 / D5 / R1-R3 / R6：回放（多 CPU 同步、离线配置快照、对齐偏置） ---- */
	bool m_replaying = false;
	bool m_replayPlaying = false;	// 播放中 / 暂停
	int  m_replaySpeed = 1;			// 倍速 1/2/4
	QString m_replayBrowseDir;		// D3/D5：历史记录进入回放时的默认浏览目录
	QTimer *mp_replayTimer = nullptr;
	double m_replayTimeSec = 0.0;	// 当前回放时间（秒）
	/* 每台已加载 CPU 一条回放流（一台一个 ReplayVarDataSource，步进独立 + 对齐偏置） */
	struct ReplayCpuStream
	{
		int cpuId = -1;
		QString cpuFullName;
		ReplayVarDataSource *source = nullptr;
		int totalEntries = 0;
		int totalSteps = 0;
		int currentStep = -1;
		int shiftK = 0;			// R3：相对基准机的偏移拍数
		QVector<DeployedVarDef> varDefs;	// 回放绑定用变量定义
	};
	QMap<int, ReplayCpuStream> m_replayStreams;
	int  m_replayTotalSteps = 0;	// 全局总步数（按 shiftK 修正后的最大值）
	int  m_replayCurrentStep = -1;	// 全局当前步（0 基）
	bool m_replayStepPushing = false;	// 回放步进驱动中（屏蔽实时快照混入）
	QLabel *mp_replayProgressLabel = nullptr;	// 回放进度提示条
	/* R1/R2：回放上下文（配置快照 + CPU 名称 + 周期 + 对齐偏移） */
	QMap<int, DebugConfig> m_replayConfigStore;
	QMap<int, QString> m_replayCpuNames;
	QMap<int, QVector<DeployedVarDef>> m_replayVarDefs;
	quint32 m_replayCycleUs = 10000;
	QString m_replayRecordDir;
	bool m_replayHasSnapshot = false;
	bool m_replayLegacyFallbackWarned = false;
	QMap<int, int> m_replayShiftByCpu;
	/* R2：进入回放前保存在线上下文（冷启动时为空，合法） */
	struct SavedOnlineContext
	{
		bool hasContext = false;
		QMap<int, VariablePlotUI::SnapshotBinding> bindings;
		QList<GVNameType> dynamicGvList;
		QList<GVNameType> plotVars;
		QList<QStringList> tableRows;
		bool plotCompare = false;
		int plotRows = 0;
		int plotCols = 0;
	};
	SavedOnlineContext m_savedOnline;

	/* D5/R1-R3 回放内部辅助 */
	void initReplayProgressBar();
	void clearReplayStreams();
	void clearDynamicTableValues();
	void advanceReplayStep();
	bool stepReplayOneFrame();
	void refreshReplayCurrentView();
	int  replayStepsPerTick() const;
	void applyReplayAlignmentInternal(const QMap<int, int> &shifts);
	void updateReplayProgressLabel(const QString &suffix = QString());
	void saveOnlineContextBeforeReplay();
	void restoreOnlineContextAfterReplay(bool showFeedback);
	bool openReplayVariablePicker();
	void setDynamicTablePlaceholder(int cpuId, const QString &text);
	void loadReplayPath(const QString &path);
	QString replayCpuNameById(int cpuId) const;
	int replayCpuIdByName(const QString &cpuFullName) const;
	QStringList replayKnownCpuNames() const;

	/* cpuId → 管理对象（记录/校验按 cpuId 找台） */
	CPURunControlManager *cpuManagerById(int cpuId) const;
	void initCPURunControlManagerMap();

	/*
		绘图布局
	*/
	RibbonGallery *mp_plotLayoutGallery = nullptr;
	RibbonGalleryGroup *mp_plotLayoutTable = nullptr;
	void createPlotLayoutTable();
	int m_plotLayoutRowCount = 1;	// 画图行数量
	int m_plotLayoutColCount = 2;	// 画图列数量

	void setActionControl(QAction * action, RibbonGroup* group);

	//VariablePlotUI
	VariablePlotUI * mp_variablePlotUI = nullptr;
	void initVariablePlotUI();
	
	//更新构型状态
	void setStructureState(const QString & cpuName, bool isSuccess);

	/* 构型状态按钮：状态、绑定与两个动作 */
	enum { CpuStructNone = 0, CpuStructOk = 1, CpuStructFailed = 2 };
	QHash<QPushButton *, QString> m_structBtnCpu;	// 按钮 → CPU 全名（如 FCC1CPU1）
	QHash<QString, int> m_cpuStructState;			// CPU 全名 → CpuStructNone/Ok/Failed
	void bindStructureButtons();					// 建映射 + 连 clicked（initFccNameUI 末尾调用）
	void applyStructureState(const QString &cpuFullName);	// 按状态刷图标与 tooltip
	void oneClickStructureAll();					// U52：无弹窗一键全部构型
	void oneClickCancelStructureAll();				// U53：弹窗确认后一键全部取消构型（0x15）
	void configureSingleCpu(const QString &cpuFullName);	// 灰/红点击：单独发 0x08
	void cancelCpuStructure(const QString &cpuFullName);	// U53：绿点击弹窗确认后单独发 0x15
	void applyCancelStructureResult(const QString &cpuName, bool isSuccess);	// U53：收到 0x15 回执后更新绿/灰状态与日志

	//配置预览（替代原同步配置区，00c 界面改版清单 Step 2）
	DcPreviewPanel *mp_configPreview = nullptr;
	void initConfigPreview();
	void slotGotoDebugConfigPage();
	void slotConfigDownloadClicked();
	void slotClearConfigClicked();		/* U3：结束测试(清配置) -> 0x12 下发空配置 */
	bool selectTargetCpusDialog(const QString &title, const QString &hint,
								const QString &okText, QStringList &targetsOut);
	QPushButton *mp_clearConfigBtn = nullptr;
	//对 m_selectedCpuNames 内的每台施加离散量动作（替代原同步配置的勾选逻辑）
	//S08：补 failReset（DIF_FAIL_RESET，故障复位）；动作完成后延时读回校验
	void applyDiscreteToSelected(bool att, bool reset, bool failReset, const QString &actionText);
	DebugConfigUI *mp_debugConfigUI = nullptr;		//由主窗口 setConfigPage() 注入

	//参与下发 / 停止 / 复位的 CPU（cpuFullName，如 FCC1CPU1）
	//默认全部；将来由"配置下发"的 CPU 选择框改写。替代原同步配置的勾选状态。
	QSet<QString> m_selectedCpuNames;
	void initSelectedCpuNames();

	//配置下发的目标 CPU（6 台，不含 BFCC —— 03 §3.2.1：BFCC 无以太网，不下发不期待回传）
	QSet<QString> m_downloadCpuNames;
	void initDownloadCpuNames();

	/* 每台 CPU 上一次打印的状态；相同状态不重复打（Q4：同一状态只打一遍） */
	QMap<QString, QString> m_lastCpuStateLog;
	/* S06：上一次显示过的下发进度文案。进度 50 ms 一拍，同文案不重复刷状态条 */
	QString m_lastDownloadProgressText;

	/* S19（C-2）：本轮下发的逐台状态。
	   原来状态条只有“下发中 <某台>（i/N 片）”一行，6 台并行时文案在各台之间来回切，
	   看不出整体走到哪。这里按台记账，统一算成“x/y 台完成（a/b 片）”。
	   状态：0=待发 1=分片中 2=已落盘 3=失败 */
	struct DownloadAgg
	{
		int state = 0;
		int fragNo = 0;
		int fragCnt = 0;
		int loggedPct = 0;	// 已打进控制台的里程碑（25/50/75/100），防停等重传重复打
	};
	QMap<QString, DownloadAgg> m_downloadAgg;
	int m_downloadTargetCount = 0;		// 本轮勾选的台数（map 可能被别处的进度事件插花）
	/* 汇总后发状态条：level 4=下发中 / 1=全部落盘 / 3=有失败 */
	void refreshDownloadAggregateText();

	/* S01：cpuId → CPU 全名（FCC1CPU1）。只在下发时登记，供 S03 按 cpuId 找表里的行。 */
	QMap<int, QString> m_cpuFullNameById;

	/* S05：1 s 链路统计定时器；m_everHadRx 用于区分"还没开始"与"曾经有、现在断了" */
	QTimer *mp_linkStatusTimer = nullptr;
	void initLinkStatusTimer();
	bool m_everHadRx = false;

	/* S07：四类异常的判定与五元组日志（03 §3.7）。四类全接：
	   下发超时、回传中断、板卡读回不一致，以及 S04 起可区分的"目标机无响应"
	   （状态帧与回传帧均超时 —— 在此之前只能记成回传中断）。 */
	ExceptionLog m_exceptionLog;

	/* 链路断的三态（S04）：只在状态切换那一刻记一条，不每秒刷 */
	enum LinkDownKind
	{
		LINK_UP = 0,
		LINK_TX_INTERRUPTED,	// 回传中断（状态帧还在 → 目标机活着）
		LINK_NO_RESPONSE		// 目标机无响应（状态帧与回传帧都超时）
	};
	QMap<int, LinkDownKind> m_linkDownByCpu;

	/* cpuFullName → 协议 CPU 号（组播配置优先，退化用下发时登记的 m_cpuFullNameById） */
	int cpuIdOf(const QString &cpuFullName) const;
	/* 把一条异常按五元组打到该 CPU 所属 FCC 的控制台（logState=2 错误色） */
	void writeExceptionLog(const QString &cpuFullName, const ExceptionEntry &entry);
	/* 往该 CPU 所属 FCC 的控制台打一行状态（同状态自动去重） */
	void logCpuState(const QString &cpuFullName, const QString &state);
	/* S04：同上但**不去重、前缀自定** —— 状态帧的 state/flags 变化、上电记录要逐条留痕 */
	void logCpuLine(const QString &cpuFullName, const QString &text, int logState);

	/*
	更新按钮状态
	*/
	void  runStart();
	void updateButtonStatus();

	/*
		动态分析
	*/
	// 变量表格
	void initDynamicAnalysisTableWidget();
	void updataDynamicAnalysisTableWidget(const QMap<QString, FccSyncConfigInfo> &fccSyncConfigInfoMap,bool isAppend = false);
	QList<GVNameType> m_currentReadDataGvInfoList;	
	void startVariablePlot();
	void stopVariablePlot();

	/*
		子系统间通信
	*/
	QThread* mp_subSystemUDPComThread = nullptr;
	UDPOperWorker *mp_subSystemUDPComWorker = nullptr;
	void initSubSystemUDPComWorker();
	void connectSubSystemUDPComWorker(QThread *thread, UDPOperWorker *worker);
	void disconnectSubSystemUDPComWorker(QThread *thread, UDPOperWorker *worker);
};