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

#include "ui_PlotUI.h"

#include "SITToolForward.h"
#include "SITToolTools.h"

#include "data/DataManager.h"
#include "data/DataSaveWorker.h"
#include "../elf/ElfData/ElfDataManager.h"
#include "data/UDPSettingInfo.h"

#include "graph/variable/GVNameTypeSelectUI.h"
#include "graph/ElfMCCSetUI.h"
#include "graph/BaseGraphUI.h"

/*
	监控UI
*/

class PlotUI : public QWidget
{
	Q_OBJECT
public:
	
public:
	PlotUI( QWidget *parent = 0);
	~PlotUI();

	// 运行状态
	ErrorStatus m_runState = RunStop;
	
	// 当前选择变量列表
	QList<GVNameType> m_chooseVarList;			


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

	void slotUpdateSimTimeout();	// updateSim

	//绘图布局槽函数
	void slotToolBarGalleryActionClicked(RibbonGalleryItem* item);

	// 绘图触发的slot函数（鼠标移动、xAxis范围变化、yAxis范围变化、关闭）
	void slotGraphMoveMove(int id, double xValue);
	void slotGraphXAxisRangeChanged(int id, const QCPRange &range);
	void slotGraphYAxisRangeChanged(int id, const QCPRange &range);

	//接收到数据
	void slotDataReceive(short cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t adddress, QByteArray payload);

private:
	Ui::PlotUI ui;

	// 初始化
	void initUI();
	void initConnects();
	void updateControlToolButtonText();

	void start();
	void pause();
	void stop();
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
	void doChangeGraphType();
	int m_plotLayoutRowCount = 1;	// 画图行数量
	int m_plotLayoutColCount = 2;	// 画图列数量

	// DataSaveWorker，保存数据的线程
	DataSaveWorker *mp_dataSaveWorker;
	QThread *mp_dataSaveThread;
	void initDataSaveWorker();
	void connectDataSaveWorker(QThread *thread, DataSaveWorker *worker);
	void disconnectDataSaveWorker(QThread *thread, DataSaveWorker *worker);


	// 更新时间的QTimer
	QTimer *mp_updateSimTimer;
	int m_updateSimTimeMS = 1000;
	int m_simTimeInMS = 0;	 // 仿真时长
	void initUpdateSimTimer();
	void startUpdateSimTimer();
	void stopUpdateSimTimer();
	void updateSimTimeEdit();


	void changeTestRunControlUIStatus(bool status);
};
