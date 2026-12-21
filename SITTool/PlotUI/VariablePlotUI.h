#pragma once

#include <QWidget>
#include <QMessageBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>
#include <QDateTime>
#include <QThread>
#include <QHash>
#include <QGridLayout>
#include <QSet>

#include "ui_VariablePlotUI.h"

#include "SITToolForward.h"
#include "SITToolTools.h"

#include "data/DataManager.h"
#include "data/DataSaveWorker.h"
#include "data/VarDataSource.h"			// S10：数据源抽象（实时 / 回放共用）
#include "../elf/ElfData/ElfDataManager.h"
#include "data/UDPSettingInfo.h"

#include "graph/variable/GVNameTypeSelectUI.h"
#include "graph/ElfMCCSetUI.h"
#include "graph/BaseGraphUI.h"

/*
	监控UI
*/
class SynchroDebugManagerUI;
class VariablePlotUI : public QWidget
{
	Q_OBJECT
public:
	
public:
	VariablePlotUI(SynchroDebugManagerUI *parent = 0);
	~VariablePlotUI();

	// 运行状态
	//RunStatus m_runState = RunStop;
	
	// 当前选择变量列表
	QList<GVNameType> m_chooseVarList;		

	//接收到数据
	void setDataReceive(const QString & cpuFullName, const QString & varName, double vlaue);
	// U12b: 带缺口标记的版本（isExcept=true → 绘图断线/异常矩形）
	void setDataReceiveEx(const QString & cpuFullName, const QString & varName, double vlaue, bool isExcept);

	/* S02：显式给时间轴的版本（x 单位 = 秒）。
	   原 setDataReceiveEx 的 x 取 m_simTimeInMS / 1000，而 m_simTimeInMS 由 1 s 定时器
	   每拍 +1000 —— 只有 1 秒分辨率。50 Hz 的快照点全落在同一个 x 上会画成一根竖线，
	   所以快照路径改走这个重载，x 用真实经过时间。 */
	void setDataReceiveAt(double x, const QString & cpuFullName, const QString & varName, double vlaue, bool isExcept);

	/* ---- S02：回传快照 → 绘图的数据通路 ----
	   一台 CPU 一份绑定：变量名 → (槽位, 类型)，外加通信线程里的回传数据桥。
	   映射由配置编译产物（SlotPlan::slotOfSample + samples 下标）生成，
	   在配置下发成功时由 SynchroDebugManagerUI 注入。

	   为什么不在这里自己找槽位：槽位是编译期分配的，绘图侧没有配置，
	   各算一遍必然与下发用的那份不同源 —— 那就是"看起来正常但完全错"的数据。 */
	struct VarSlot
	{
		quint16 slot = 0;	// 回传帧里的槽位号（首个槽）
		quint8  type = 0;	// sit_var_type_t
		quint8  width = 0;	// 字节宽度；>4 占多槽（f64 读 2 槽；array/struct 仍不画）
	};

	struct SnapshotBinding
	{
		QString cpuFullName;				// FCC1CPU1，与 GVNameType::m_cpuFullName 对齐
		QHash<QString, VarSlot> vars;		// varName → 槽位/类型
		VarDataSource *source = nullptr;	// S10：实时（TxVarDataSource）或回放（ReplayVarDataSource）
	};

	void setSnapshotBinding(int cpuId, const SnapshotBinding &binding);
	void clearSnapshotBindings();

	/* S10：换数据源（回放 ↔ 实时），返回旧 source（调用方负责保存/恢复） */
	VarDataSource *swapSnapshotSource(int cpuId, VarDataSource *newSource);

	/* R2/D5：整套绑定上下文切换（离线回放免在线绑定：先取走在线绑定，注入回放绑定；停止回放再恢复） */
	QMap<int, SnapshotBinding> copySnapshotBindings() const { return m_snapshotBindings; }
	QMap<int, SnapshotBinding> takeSnapshotBindings() { QMap<int, SnapshotBinding> copy = m_snapshotBindings; m_snapshotBindings.clear(); return copy; }
	void restoreSnapshotBindings(const QMap<int, SnapshotBinding> &bindings) { m_snapshotBindings = bindings; }
	QString snapshotCpuFullName(int cpuId) const;

	/* S10/D5：回放模式 —— 切换 x 轴时间基准（实时=真实经过时间，回放=录制时间） */
	void setReplayMode(bool on) { m_replayMode = on; m_snapshotBaseMs = -1; m_replayTimeSec = 0.0; }
	bool isReplayMode() const { return m_replayMode; }

	/* D5：清空全部绘图曲线并重置时间轴（回放前/停止回放时调用，不删除图控件） */
	void clearPlotData();
	/* D5：取某 CPU 的绑定是否存在、CPU 全名与 变量名→槽位 映射（回放校验用） */
	bool snapshotBindingVarSlots(int cpuId, QString &cpuFullName, QHash<QString, quint16> &varSlots) const;
	/* D5：某 CPU 当前绑定数据源是否已有实时/回放数据 */
	bool snapshotHasData(int cpuId) const;
	/* 回放时间（秒）。由 SynchroDebugManagerUI 的回放定时器在每步推进后调用 */
	void setReplayTime(double seconds) { m_replayTimeSec = seconds; }

	/* S03：动态分析表取同一路数据 —— 表格与曲线必须同源，不许各读各的 */
	bool snapshotValue(int cpuId, const QString &varName, double &value, bool &isGap) const;

	void start();
	void pause();
	void stop();

	/* ---- U47：绘图变量与布局 ----
	   「选择变量（勾了同时绘图）」与绘图界面的「变量配置」都走 applyVariableSelection，
	   保证列表、模式、行列、建图只在一个地方落地。 */
	void applyVariableSelection(const QList<GVNameType> &vars, bool compareMode, int rows, int cols);
	/* 「清除绘图」：清变量列表 + 删掉所有图，不动动态分析表 */
	void clearVariablePlot();

	bool plotCompareMode() const { return ui.mccRadioButton->isChecked(); }
	int  plotRowCount() const { return ui.rowSpinBox->value(); }
	int  plotColCount() const { return ui.colSpinBox->value(); }
	QList<GVNameType> currentPlotVarList() const { return m_chooseVarList; }

signals:
	// DataSaveWorker
	void signalStartDataSaveThread();
	void signalStopDataSaveThread();

	//命令发送线程
	void signalStartCmdSendThreadWork();

public slots:
	void slotButtonClicked();		// 按钮
	void slotRadioButtonClicked();	// QRadioButton

	void slotControlToolButtonClicked();	// toolButton
	void slotSplitScreenComboBoxChanged(int index); // splitScreen

	/* U47：变量列表区的两个新按钮 */
	void slotVariableConfigClicked();	// 变量配置（复用采集变量选择框，不改动态分析表）
	void slotClearPlotClicked();		// 清除绘图

	void slotUpdateSimTimeout();	// updateSim

	// U12b: 数据桥快照推送（50 Hz，读 DebugDataBus 快照更新绘图）
	void slotSnapshotPushed(int cpuId, quint32 dirtyCount);

	//绘图布局槽函数
	//void slotToolBarGalleryActionClicked(RibbonGalleryItem* item);

	// 绘图触发的slot函数（鼠标移动、xAxis范围变化、yAxis范围变化、关闭）
	void slotGraphMoveMove(int id, double xValue);
	void slotGraphXAxisRangeChanged(int id, const QCPRange &range);
	void slotGraphYAxisRangeChanged(int id, const QCPRange &range);

	

private:
	Ui::VariablePlotUI ui;
	SynchroDebugManagerUI * mp_parentUI = nullptr;

	// 初始化
	void initUI();
	void initConnects();
	void updateControlToolButtonText();
	/* U47：变量列表刷新 / 行列控件随绘图模式置灰（比较绘图只用 1 张图） */
	void updateVarListWidget();
	void updatePlotLayoutControlsEnabled();

	
	void updateRunOperButtonState();
	unsigned int m_count = 0; // 从开始，收到的数据数据量

	void dealHistoryData();

	// graphId, 每一个graph有一个唯一的id
	int m_graphId = 1;

	void connectForBaseGraphUI(BaseGraphUI *graphUI);
	void disconnectForBaseGraphUI(BaseGraphUI *graphUI);

	/*
	普通绘图: m_elfGGGraphList
	多通道比较绘图: m_elfMCCGraphList
	*/
	QList<BaseGraphUI *> m_elfGGGraphList;		// 普通绘图
	void resetElfGGGraphList();		
	void delteElfGGGraphList();

	QList<BaseGraphUI *> m_elfCGGraphList;		// 多变量比较绘图
	void resetElfCGGraphList();		
	void delteElfCGGraphList();

	// 0:1x1, 1:1x2, 2:2x1, 3:2x2
	int m_graphStartIndex = 0;		// 在QGridLayout中，BaseGraphUI*开始的索引
	int m_curPage = 1;
	int m_totalPage = 0;
	void changePageText();
	QGridLayout *mp_graphContainerLayout;
	void initGraphContainerLayout();
	void removeGraphContainerLayout();
	void updateGraphContainerLayout();
	int m_plotLayoutRowCount = 1;	// 画图行数量
	int m_plotLayoutColCount = 2;	// 画图列数量

	// DataSaveWorker，保存数据的线程
	DataSaveWorker *mp_dataSaveWorker;
	QThread *mp_dataSaveThread;
	void initDataSaveWorker();
	void connectDataSaveWorker(QThread *thread, DataSaveWorker *worker);
	void disconnectDataSaveWorker(QThread *thread, DataSaveWorker *worker);


	// 更新时间的QTimer
	QTimer *mp_updateSimTimer;	int m_updateSimTimeMS = 1000;
	int m_simTimeInMS = 0;	 // 仿真时长
	void initUpdateSimTimer();
	void startUpdateSimTimer();
	void stopUpdateSimTimer();
	void updateSimTimeEdit();

	void changeTestRunControlUIStatus(bool status);

	/* S02：cpuId → (变量名 → 槽位/类型, 数据桥)。下发成功时整台覆盖。 */
	QMap<int, SnapshotBinding> m_snapshotBindings;

	/* S02：快照时间轴基点（毫秒）。第一次收到快照时打点，start() 时复位。
	   不用 m_simTimeInMS 是因为它只按 1 s 精度累加，撑不起 50 Hz 的曲线。 */
	qint64 m_snapshotBaseMs = -1;

	/* S10：回放模式标志与回放时间（秒）。
	   回放时 x 轴用 m_replayTimeSec（录制时间），不用真实经过时间。 */
	bool   m_replayMode = false;
	double m_replayTimeSec = 0.0;

};
