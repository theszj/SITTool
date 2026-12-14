#include "PlotUI.h"
#include "../SITTool.h"
#include "../Elf/ElfData/ElfTool.h"
#include "../SITToolTools.h"
#include "graph/CustomPlotWG.h"
#include "data/DataSaveWorker.h"
#include "data/ConfigInfo.h"
#include "Elf/ElfData/ElfDataManager.h"

PlotUI::PlotUI( QWidget *parent /*= 0*/)
	: QWidget(parent)
{
	ui.setupUi(this);

	initUI();

	initUpdateSimTimer();

	initConnects();

	// 初始化数据保存线程
	initDataSaveWorker();


	ui.graphUp->setVisible(true);
	ui.graphDown->setVisible(true);

	doChangeGraphType();

	ui.historyData->setEnabled(true);
	ui.start->setEnabled(true);
	ui.pause->setEnabled(false);
	ui.stop->setEnabled(false);
}

PlotUI::~PlotUI()
{
	if (mp_dataSaveThread)
	{
		mp_dataSaveThread->exit();
		mp_dataSaveThread->wait();

		mp_dataSaveThread = nullptr;
	}

	
}

void PlotUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();

	if (button == ui.ggSetButton)
	{
		ui.ggRadioButton->setChecked(true);
		/*GVNameTypeSelectUI gvNameTypeSelectUI(1,QList<QString>() << "FCC1", this);
		m_chooseVarList.clear();
		if (gvNameTypeSelectUI.exec())
		{
			m_chooseVarList = gvNameTypeSelectUI.getSelectGVNameTypeList();
		}*/
	}
	else if (button == ui.mccSetButton)
	{
		ui.mccRadioButton->setChecked(true);
		/*GVNameTypeSelectUI gvNameTypeSelectUI(1, QList<QString>() << "FCC1", this);
		m_chooseVarList.clear();
		if (gvNameTypeSelectUI.exec())
		{
			m_chooseVarList = gvNameTypeSelectUI.getSelectGVNameTypeList();
		}*/
	}
	else if (button == ui.historyData)
	{
		dealHistoryData();
	}
	else if (button == ui.start)
	{
		start();
	}
	else if (button == ui.pause)
	{
		pause();
	}
	else if (button == ui.stop)
	{
		stop();
	}
	else if (button == ui.graphUp)
	{
		m_curPage =  1 ? 1 : m_curPage - 1;

		if (m_graphStartIndex == 0)
		{
			return;
		}
		//// 0:1x1, 1:1x2, 2:2x1, 3:2x2
		//int layoutIndex = ui.splitScreenComboBox->currentIndex();
		//if (layoutIndex == 0)
		//{
		//	m_graphStartIndex -= 1;
		//}
		//else if (layoutIndex == 1)
		//{
		//	m_graphStartIndex -= 2;
		//}
		//else if (layoutIndex == 2)
		//{
		//	m_graphStartIndex -= 2;
		//}
		//else
		//{
		//	m_graphStartIndex -= 4;
		//}

		m_graphStartIndex -= m_plotLayoutRowCount * m_plotLayoutColCount;
		if (m_graphStartIndex < 0)
		{
			m_graphStartIndex = 0;
		}

		updateGraphContainerLayout();
	}
	else if (button == ui.graphDown)
	{
		m_curPage = m_curPage == m_totalPage ? m_curPage : m_curPage + 1;
		QList<BaseGraphUI *> *elfGraphList = &m_elfGGGraphList;
		if (ui.mccRadioButton->isChecked())
		{
			elfGraphList = &m_elfCGGraphList;
		}

		int startIndex = m_graphStartIndex;
		//// 0:1x1, 1:1x2, 2:2x1, 3:2x2
		//int layoutIndex = ui.splitScreenComboBox->currentIndex();
		//if (layoutIndex == 0)
		//{
		//	startIndex += 1;
		//}
		//else if (layoutIndex == 1)
		//{
		//	startIndex += 2;
		//}
		//else if (layoutIndex == 2)
		//{
		//	startIndex += 2;
		//}
		//else
		//{
		//	startIndex += 4;
		//}
		//if (startIndex >= elfGraphList->size())
		//{
		//	return;
		//}
		//m_graphStartIndex = startIndex;

		startIndex += m_plotLayoutRowCount * m_plotLayoutColCount;
		if (startIndex >= elfGraphList->size())
		{
			return;
		}
		m_graphStartIndex = startIndex;

		updateGraphContainerLayout();
	}
}

void PlotUI::slotRadioButtonClicked()
{
	QRadioButton *radioButton = (QRadioButton*)sender();
	if (radioButton == ui.ggRadioButton) // general graph
	{
		doChangeGraphType();
		updateGraphContainerLayout();
	}
	else if (radioButton == ui.mccRadioButton) // multi channel compare
	{
		doChangeGraphType();
		updateGraphContainerLayout();
	}
}

void PlotUI::slotControlToolButtonClicked()
{
	bool visible = ui.controlContainer->isVisible();

	visible = !visible;
	ui.controlContainer->setVisible(visible);

	updateControlToolButtonText();
}

void PlotUI::slotSplitScreenComboBoxChanged(int index)
{
	m_graphStartIndex = 0;
	updateGraphContainerLayout();
}

void PlotUI::slotUpdateSimTimeout()
{
	m_simTimeInMS += m_updateSimTimeMS;
	updateSimTimeEdit();
}

void PlotUI::slotToolBarGalleryActionClicked(RibbonGalleryItem* item)
{
	Q_UNUSED(item);
	RibbonGallery *gallery = (RibbonGallery*)sender();
	int items = gallery->isItemSelected() ? gallery->selectedItem() : -1;

	QRect rectItems = gallery->getItemsRect();
	QSize sizeItems = gallery->galleryGroup()->size();
	int itemsPerRow = rectItems.width() / sizeItems.width();

	int col = items < 1 ? 0 : (items - 1) % itemsPerRow + 1;
	int row = items < 1 ? 0 : (items - 1) / itemsPerRow + 1;

	if (m_plotLayoutRowCount == row && m_plotLayoutColCount == col)
	{
		return;
	}
	else
	{
		m_plotLayoutRowCount = row;
		m_plotLayoutColCount = col;
		m_graphStartIndex = 0;
		updateGraphContainerLayout();
	}
}

void PlotUI::slotDataReceive(short cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t adddress, QByteArray payload)
{
	//if (m_runState == Running)
	{
		QString result = QString::fromUtf8(payload).split(":").at(1);
		if (ui.ggRadioButton->isChecked())
		{
			m_elfGGGraphList.at(dataNumber)->slotAddPoint(m_simTimeInMS / 1000, result.toDouble());
			m_elfGGGraphList.at(dataNumber)->slotReplot();
		}
		else
		{
			m_elfCGGraphList.at(0)->slotAddPoints(m_simTimeInMS / 1000, result.toDouble(),dataNumber);
			m_elfCGGraphList.at(0)->slotReplot();
		}
	}
}

void PlotUI::slotGraphMoveMove(int id, double xValue)
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		m_elfGGGraphList[i]->slotXValueMouseMove(id, xValue);
	}
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		m_elfCGGraphList[i]->slotXValueMouseMove(id, xValue);
	}
}

void PlotUI::slotGraphXAxisRangeChanged(int id, const QCPRange &range)
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		m_elfGGGraphList[i]->slotXAxisRangeChanged(id, range);
	}
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		m_elfCGGraphList[i]->slotXAxisRangeChanged(id, range);
	}
}

void PlotUI::slotGraphYAxisRangeChanged(int id, const QCPRange &range)
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		m_elfGGGraphList[i]->slotYAxisRangeChanged(id, range);
	}
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		m_elfCGGraphList[i]->slotYAxisRangeChanged(id, range);
	}
}

void PlotUI::initUI()
{
	initGraphContainerLayout();
}

void PlotUI::initConnects()
{
	connect(ui.controlToolButton, &QToolButton::clicked, this, &PlotUI::slotControlToolButtonClicked);

	connect(ui.ggRadioButton, &QRadioButton::clicked, this, &PlotUI::slotRadioButtonClicked);
	connect(ui.mccRadioButton, &QRadioButton::clicked, this, &PlotUI::slotRadioButtonClicked);
	connect(ui.ggSetButton, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);
	connect(ui.mccSetButton, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);

	connect(ui.historyData, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);
	connect(ui.start, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);
	connect(ui.pause, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);
	connect(ui.stop, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);

	connect(ui.graphUp, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);
	connect(ui.graphDown, &QPushButton::clicked, this, &PlotUI::slotButtonClicked);

}

void PlotUI::updateControlToolButtonText()
{
	bool visible = ui.controlContainer->isVisible();

	QString toolButtonText = QString("<");
	if (visible)
	{
		toolButtonText = QString(">");
	}
	ui.controlToolButton->setText(toolButtonText);
}

void PlotUI::dealHistoryData()
{
	/*
	打开一个历史数据文件
	生成绘图

	*/

	// 打开文件
	QString dataDir;


	QString catpion = QString::fromLocal8Bit("Select Data file");
	QFileDialog fileDialog(nullptr, catpion, dataDir, tr("data (*.data)"));

	QSize size(1600, 1000);
	fileDialog.resize(size);
	QSize screenSize = ApplicationTools::getPrimaryScreenSize();
	fileDialog.move((screenSize.width() - size.width()) / 2, (screenSize.height() - size.height()) / 2);

	fileDialog.setFileMode(QFileDialog::ExistingFile);
	fileDialog.setOption(QFileDialog::DontResolveSymlinks);
	fileDialog.exec();

	QList<QString> filePathList = fileDialog.selectedFiles();
	QString dataPath;
	if (!filePathList.isEmpty() && !filePathList[0].isEmpty())
	{
		dataPath = filePathList[0];
	}
	else
	{
		return;
	}

	// 读取文件
	QFile dataFile(dataPath);
	dataFile.open(QIODevice::ReadOnly);

	removeGraphContainerLayout();
	
	// 创建画图界面

	m_graphStartIndex = 0;

	QElapsedTimer timer;
	timer.start();
	while (timer.elapsed() < 50)
	{
		qApp->processEvents();
	}

	// 填充数据
	QMap<QString, VarData> varNameVarDataMap; // key: varName, value: VarData(m_xVector, m_yVector, m_isExceptVector)

	// 给图像值m_elfGGGraphList, m_elfCGGraphList, m_elfMCCGraphList
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		BaseGraphUI *graphUI = m_elfGGGraphList[i];
		const QList<QString>& varNameList = graphUI->getVarNameList();
		const QString &varName = varNameList[0];
		if (varNameVarDataMap.contains(varName))
		{
			const VarData &varData = varNameVarDataMap[varName];
			graphUI->slotAddPointForHistory(varData);
			if (graphUI->isVisible())
			{
				graphUI->slotReplot();
		}
	}
		qDebug() << "Init m_elfGGGraphList: " << i << " Size: " << m_elfGGGraphList.size();
}
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		BaseGraphUI *graphUI = m_elfCGGraphList[i];
		QList<QString> varNameList = graphUI->getVarNameList();

		QList<VarData> varDataList;
		bool valid = true;
		for (int j = 0; j < varNameList.size(); ++j)
		{
			const QString &varName = varNameList[j];
			if (!varNameVarDataMap.contains(varName))
			{
				valid = false;
				break;
			}
			const VarData &varData = varNameVarDataMap[varName];
			varDataList.append(varData);
		}

		if (valid)
		{
			graphUI->slotAppPointsForHistory(varDataList);
			if (graphUI->isVisible())
			{
				graphUI->slotReplot();
			}
		}
		qDebug() << "Init m_elfMCCGraphList: " << i << " Size: " << m_elfCGGraphList.size();
	}

	updateRunOperButtonState();
	updateGraphContainerLayout();
	Log::info(QString("Deal history finished."));
}

void PlotUI::start()
{
	if (m_chooseVarList.isEmpty())
	{
		return;
	}

	//if (m_runState == RunPause)
	//{
	//	m_runState = Running;
	//	startUpdateSimTimer();		//开启仿真时长计时,发送命令查询变量值的timer
	//	updateRunOperButtonState();
	//	return;
	//}

	// 启动接收数据线程，存储数据线程
	signalStartDataSaveThread();

	// 创建画图界面
	bool ok = ui.ggRadioButton->isChecked();
	if (ok)
	{
		resetElfGGGraphList();
	}
	else
	{
		resetElfCGGraphList();
	}
	
	m_graphStartIndex = 0;


	//m_runState = Running;
	m_count = 0;
	updateRunOperButtonState();
	updateGraphContainerLayout();

	//开启获取变量数据查询指令Timer
	//mp_elfUpdateGraphTimer->start(m_elfUpdateGraphTimeMS);
	//emit signalStartCmdSendThreadWork();	//开启命令发送线程
	startUpdateSimTimer();//开启仿真时长计时,发送命令查询变量值的timer
}

void PlotUI::pause()
{
//	m_runState = RunPause;
	updateRunOperButtonState();
	stopUpdateSimTimer();
}

void PlotUI::stop()
{
	// 启动接收数据线程，存储数据线程
	signalStopDataSaveThread();

	/*
	移除QGridLayout中的Item
	*/
	QLayoutItem *child;
	while ((child = mp_graphContainerLayout->takeAt(0)) != 0)
	{
		delete child;
	}

	GraphDataManager *graphDataManager = GraphDataManager::getInstance();
	graphDataManager->removeAllElfVarName();



	m_runState = RunStop;
	updateRunOperButtonState();

	m_simTimeInMS = 0;
	stopUpdateSimTimer();
	updateSimTimeEdit();
}

void PlotUI::updateRunOperButtonState()
{
	/*if (m_runState == RunStop)
	{
		changeTestRunControlUIStatus(true);
		ui.historyData->setEnabled(true);
		ui.ggSetButton->setEnabled(true);
		ui.mccSetButton->setEnabled(true);
		ui.ggRadioButton->setEnabled(true);
		ui.mccRadioButton->setEnabled(true);
		ui.start->setEnabled(true);
		ui.pause->setEnabled(false);
		ui.stop->setEnabled(false);
	}
	else if (m_runState == Running)
	{
		changeTestRunControlUIStatus(false);
		ui.ggSetButton->setEnabled(false);
		ui.mccSetButton->setEnabled(false);
		ui.ggRadioButton->setEnabled(false);
		ui.mccRadioButton->setEnabled(false);
		ui.start->setEnabled(false);
		ui.pause->setEnabled(true);
		ui.stop->setEnabled(true);
	}
	else if (m_runState == RunPause)
	{
		changeTestRunControlUIStatus(true);
		ui.start->setEnabled(true);
		ui.pause->setEnabled(false);
		ui.stop->setEnabled(true);
	}*/
}

void PlotUI::connectForBaseGraphUI(BaseGraphUI *graphUI)
{
	if (graphUI)
	{
		connect(graphUI, &BaseGraphUI::signalMouseMove, this, &PlotUI::slotGraphMoveMove);
		connect(graphUI, &BaseGraphUI::signalXAxisRangeChanged, this, &PlotUI::slotGraphXAxisRangeChanged);
		connect(graphUI, &BaseGraphUI::signalYAxisRangeChanged, this, &PlotUI::slotGraphYAxisRangeChanged);
	}
}

void PlotUI::disconnectForBaseGraphUI(BaseGraphUI *graphUI)
{
	if (graphUI)
	{
		disconnect(graphUI, &BaseGraphUI::signalMouseMove, this, &PlotUI::slotGraphMoveMove);
		disconnect(graphUI, &BaseGraphUI::signalXAxisRangeChanged, this, &PlotUI::slotGraphXAxisRangeChanged);
		disconnect(graphUI, &BaseGraphUI::signalYAxisRangeChanged, this, &PlotUI::slotGraphYAxisRangeChanged);
	}
}


void PlotUI::changeTestRunControlUIStatus(bool status)
{
	//gp_SITTool->mp_testRunControlUI->changeUIStatus(status);
}

void PlotUI::resetElfGGGraphList()
{
	delteElfGGGraphList();

	for (int i = 0; i < m_chooseVarList.size(); i++)
	{
		QString varName = m_chooseVarList.at(i).m_elfBaseName + ":" + m_chooseVarList.at(i).m_varName;
		QList<QString> varNameList;
		varNameList.append(varName);
		BaseGraphUI *graphUI = new BaseGraphUI(m_graphId++, varName, varNameList, BaseGraphUI::OneGraph);
		connectForBaseGraphUI(graphUI);

		graphUI->setVisible(false);
		graphUI->setGraphVisible(false);
		m_elfGGGraphList.append(graphUI);

		graphUI->getPlot()->installEventFilter(this);
	}
}

void PlotUI::delteElfGGGraphList()
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		disconnectForBaseGraphUI(m_elfGGGraphList[i]);
		// TODO
		//m_elfGGGraphList[i]->deleteLater();
	}
	m_elfGGGraphList.clear();
}

void PlotUI::resetElfCGGraphList()
{
	delteElfCGGraphList();

	QStringList varNameList;
	for (int i = 0; i < m_chooseVarList.size(); i++)
	{
		varNameList.append(m_chooseVarList.at(i).m_varName);
	}

	QString graphName = varNameList.join("-");
	BaseGraphUI *graphUI = new BaseGraphUI(m_graphId++, graphName, varNameList, BaseGraphUI::MultiGraph);
	connectForBaseGraphUI(graphUI);

	graphUI->setVisible(false);
	graphUI->setGraphVisible(false);
	m_elfCGGraphList.append(graphUI);

	//graphUI->installEventFilter(this);
	graphUI->getPlot()->installEventFilter(this);
}

void PlotUI::delteElfCGGraphList()
{
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		disconnectForBaseGraphUI(m_elfCGGraphList[i]);
		//m_elfCGGraphList[i]->deleteLater();
	}
	m_elfCGGraphList.clear();
}

void PlotUI::changePageText()
{
	QList<BaseGraphUI *> *elfGraphList = &m_elfGGGraphList;

	if (ui.mccRadioButton->isChecked())
	{
		elfGraphList = &m_elfCGGraphList;
	}

	m_totalPage = (elfGraphList->size() /(m_plotLayoutColCount * m_plotLayoutRowCount)) + (elfGraphList->size() % (m_plotLayoutColCount * m_plotLayoutRowCount) ? 1 : 0);
	ui.pageLineEdit->setText(QString::fromLocal8Bit("%1 页/ 共 %2 页").arg(m_curPage).arg(m_totalPage));
}

void PlotUI::initGraphContainerLayout()
{
	mp_graphContainerLayout = new QGridLayout(ui.graphContainer);
	ui.graphContainer->setLayout(mp_graphContainerLayout);
}

void PlotUI::removeGraphContainerLayout()
{
	QLayoutItem *child;
	while ((child = mp_graphContainerLayout->takeAt(0)) != 0)
	{
		QWidget *widget = child->widget();
		if (widget)
		{
			widget->setVisible(false);
		}
		delete child;
	}
}

void PlotUI::updateGraphContainerLayout()
{
	QList<BaseGraphUI *> *elfGraphList = &m_elfGGGraphList;

	if (ui.mccRadioButton->isChecked())
	{
		elfGraphList = &m_elfCGGraphList;
	}


	int startIndex = m_graphStartIndex;
	int endIndex;
	endIndex = startIndex + m_plotLayoutColCount * m_plotLayoutRowCount - 1;
	endIndex = qMin(endIndex, elfGraphList->size() - 1);
	int row = 0;
	int col = 0;
	if (startIndex > endIndex)
	{
		return;
	}

	//清空布局
	QLayoutItem *child;
	while ((child = mp_graphContainerLayout->takeAt(0)) != 0)
	{
		QWidget *widget = child->widget();
		if (widget)
		{
			widget->setVisible(false);
		}
		delete child;
	}

	for (int i = startIndex; i <= endIndex; ++i)
	{
		BaseGraphUI *graphUI = elfGraphList->at(i);
		graphUI->setVisible(true);
		graphUI->setGraphVisible(true);
		mp_graphContainerLayout->addWidget(graphUI, row, col);
		col++;
		if (col == m_plotLayoutColCount)
		{
			row++;
			col = 0;
		}
	}
	changePageText();
	//// 0:1x1, 1:1x2, 2:2x1, 3:2x2
	//int layoutIndex = ui.splitScreenComboBox->currentIndex();

	//// []
	//int startIndex = m_graphStartIndex;
	//int endIndex;
	//if (layoutIndex == 0) // 1x1
	//{
	//	endIndex = startIndex;
	//	endIndex = qMin(endIndex, elfGraphList->size() - 1);
	//	int row = 0;
	//	int col = 0;
	//	for (int i = startIndex; i <= endIndex; ++i)
	//	{
	//		BaseGraphUI *graphUI = elfGraphList->at(i);
	//		graphUI->setVisible(true);
	//		graphUI->setGraphVisible(true);
	//		mp_graphContainerLayout->addWidget(graphUI, row, col);
	//	}
	//}
	//else if (layoutIndex == 1) // 1x2
	//{
	//	endIndex = startIndex + 1;
	//	endIndex = qMin(endIndex, elfGraphList->size() - 1);
	//	int row = 0;
	//	int col = 0;
	//	for (int i = startIndex; i <= endIndex; ++i)
	//	{
	//		BaseGraphUI *graphUI = elfGraphList->at(i);
	//		graphUI->setVisible(true);
	//		graphUI->setGraphVisible(true);
	//		mp_graphContainerLayout->addWidget(graphUI, row, col);
	//		col++;
	//	}
	//}
	//else if (layoutIndex == 2) // 2x1
	//{
	//	endIndex = startIndex + 1;
	//	endIndex = qMin(endIndex, elfGraphList->size() - 1);
	//	int row = 0;
	//	int col = 0;
	//	for (int i = startIndex; i <= endIndex; ++i)
	//	{
	//		BaseGraphUI *graphUI = elfGraphList->at(i);
	//		graphUI->setVisible(true);
	//		graphUI->setGraphVisible(true);
	//		mp_graphContainerLayout->addWidget(graphUI, row, col);
	//		row++;
	//	}
	//}
	//else if (layoutIndex == 3) // 2x2
	//{
	//	endIndex = startIndex + 3;
	//	endIndex = qMin(endIndex, elfGraphList->size() - 1);
	//	int row = 0;
	//	int col = 0;
	//	for (int i = startIndex; i <= endIndex; ++i)
	//	{
	//		BaseGraphUI *graphUI = elfGraphList->at(i);
	//		graphUI->setVisible(true);
	//		graphUI->setGraphVisible(true);
	//		mp_graphContainerLayout->addWidget(graphUI, row, col);

	//		col++;
	//		if (col == 2)
	//		{
	//			row++;
	//			col = 0;
	//		}
	//	}
	//}

}

void PlotUI::doChangeGraphType()
{
	if (ui.ggRadioButton->isChecked())
	{
		ui.ggSetButton->setEnabled(true);
		ui.mccSetButton->setEnabled(false);
	}
	else if (ui.mccRadioButton->isChecked())
	{
		ui.ggSetButton->setEnabled(false);
		ui.mccSetButton->setEnabled(true);
	}
}

void PlotUI::initDataSaveWorker()
{
	mp_dataSaveThread = new QThread(this);
	mp_dataSaveWorker = new DataSaveWorker(nullptr);
	mp_dataSaveWorker->moveToThread(mp_dataSaveThread);
	connectDataSaveWorker(mp_dataSaveThread, mp_dataSaveWorker);
	mp_dataSaveThread->start();

	emit signalStartDataSaveThread();
}

void PlotUI::connectDataSaveWorker(QThread *thread, DataSaveWorker *worker)
{
	connect(this, &PlotUI::signalStartDataSaveThread, worker, &DataSaveWorker::slotStartSave);
	connect(this, &PlotUI::signalStopDataSaveThread, worker, &DataSaveWorker::slotStopSave);

	connect(thread, &QThread::finished, worker, &DataSaveWorker::deleteLater);
}

void PlotUI::disconnectDataSaveWorker(QThread *thread, DataSaveWorker *worker)
{
	disconnect(this, &PlotUI::signalStartDataSaveThread, worker, &DataSaveWorker::slotStartSave);
	disconnect(this, &PlotUI::signalStopDataSaveThread, worker, &DataSaveWorker::slotStopSave);

	disconnect(thread, &QThread::finished, worker, &DataSaveWorker::deleteLater);
}

void PlotUI::initUpdateSimTimer()
{
	mp_updateSimTimer = new QTimer(this);
	connect(mp_updateSimTimer, &QTimer::timeout, this, &PlotUI::slotUpdateSimTimeout);
}

void PlotUI::startUpdateSimTimer()
{
	mp_updateSimTimer->start(m_updateSimTimeMS);
}

void PlotUI::stopUpdateSimTimer()
{
	mp_updateSimTimer->stop();
}

void PlotUI::updateSimTimeEdit()
{
	emit signalStartCmdSendThreadWork();	//开启命令发送线程

	int temp = m_simTimeInMS;
	QString timeStr;

	if (temp <= 0)
	{
		timeStr.prepend("00:00:00.000");
	}
	else
	{
		// ms, s, m, h
		timeStr.prepend(QString(".%1").arg(temp % 1000, 3, 10, QChar('0')));
		temp = temp / 1000;

		timeStr.prepend(QString(":%1").arg(temp % 60, 2, 10, QChar('0')));
		temp = temp / 60;

		timeStr.prepend(QString(":%1").arg(temp % 60, 2, 10, QChar('0')));
		temp = temp / 60;

		timeStr.prepend(QString("%1").arg(temp, 2, 10, QChar('0')));
	}

	ui.simTimeEdit->setText(timeStr);
}
