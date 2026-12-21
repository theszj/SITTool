#include "VariablePlotUI.h"
#include "../SITTool.h"
#include "../Elf/ElfData/ElfTool.h"
#include "../SITToolTools.h"
#include "graph/CustomPlotWG.h"
#include "data/DataSaveWorker.h"
#include "data/ConfigInfo.h"
#include "Elf/ElfData/ElfDataManager.h"
#include "SynchroDebug/SynchroDebugManagerUI.h"
// S02：回传快照读值（读 DebugDataBus 的槽位快照 + 按变量类型还原数值）
#include "data/debugconfig/DebugDataBus.h"
#include "data/debugconfig/DebugConfigCodec.h"

VariablePlotUI::VariablePlotUI(SynchroDebugManagerUI *parent /*= 0*/)
	:mp_parentUI(parent)
{
	ui.setupUi(this);

	initUI();

	initUpdateSimTimer();

	initConnects();

	// 初始化数据保存线程
	initDataSaveWorker();

	ui.graphUp->setVisible(true);
	ui.graphDown->setVisible(true);

	/*ui.historyData->setEnabled(true);
	ui.start->setEnabled(true);
	ui.pause->setEnabled(false);
	ui.stop->setEnabled(false);*/
}

VariablePlotUI::~VariablePlotUI()
{
	if (mp_dataSaveThread)
	{
		mp_dataSaveThread->exit();
		mp_dataSaveThread->wait();

		mp_dataSaveThread = nullptr;
	}

}

void VariablePlotUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();

	if (button == ui.plotButton)
	{
		/* U47：绘图变量只从本页的变量列表取（由「选择变量 → 同时绘图」或「变量配置」写入），
		   不再回头读动态分析表的勾选列 —— 那张表的勾选列已经取消。 */
		if (m_chooseVarList.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("绘图"),
				QString::fromLocal8Bit(
					"绘图变量列表为空。\n请先在动态分析页点「选择变量」（勾选“同时绘图”），"
					"或点本页「变量配置」选择变量。"));
			return;
		}

		applyVariableSelection(m_chooseVarList,
							   ui.mccRadioButton->isChecked(),
							   ui.rowSpinBox->value(),
							   ui.colSpinBox->value());
	}
	/*else if (button == ui.historyData)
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
	}*/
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

void VariablePlotUI::slotRadioButtonClicked()
{
	QRadioButton *radioButton = (QRadioButton*)sender();
	if (radioButton == ui.ggRadioButton) // general graph
	{
		updatePlotLayoutControlsEnabled();
		updateGraphContainerLayout();
	}
	else if (radioButton == ui.mccRadioButton) // multi channel compare
	{
		updatePlotLayoutControlsEnabled();
		updateGraphContainerLayout();
	}
}

/* U47：比较绘图把全部变量叠在 1 张图里，行列不起作用 → 置灰，避免"设了却没效果" */
void VariablePlotUI::updatePlotLayoutControlsEnabled()
{
	const bool general = ui.ggRadioButton->isChecked();
	ui.label->setEnabled(general);		// "行:"
	ui.label_2->setEnabled(general);	// "- 列:"
	ui.rowSpinBox->setEnabled(general);
	ui.colSpinBox->setEnabled(general);
}

void VariablePlotUI::updateVarListWidget()
{
	ui.gvListWidget->clear();
	for (int i = 0; i < m_chooseVarList.size(); ++i)
	{
		const GVNameType &gvInfo = m_chooseVarList.at(i);
		ui.gvListWidget->addItem(QString::fromLocal8Bit("%1: %2")
			.arg(gvInfo.m_cpuFullName).arg(gvInfo.m_varName));
	}
}

void VariablePlotUI::applyVariableSelection(const QList<GVNameType> &vars, bool compareMode, int rows, int cols)
{
	m_chooseVarList = vars;

	// 行列：夹在控件范围内，比较绘图下只是显示值（不生效）
	m_plotLayoutRowCount = qBound(1, rows, ui.rowSpinBox->maximum());
	m_plotLayoutColCount = qBound(1, cols, ui.colSpinBox->maximum());
	ui.rowSpinBox->setValue(m_plotLayoutRowCount);
	ui.colSpinBox->setValue(m_plotLayoutColCount);

	ui.ggRadioButton->setChecked(!compareMode);
	ui.mccRadioButton->setChecked(compareMode);
	updatePlotLayoutControlsEnabled();

	m_graphStartIndex = 0;
	m_curPage = 1;

	updateVarListWidget();

	// 建图：普通 = 每变量一张；比较 = 全部叠一张（沿用原 resetElfCGGraphList 口径）
	if (compareMode)
	{
		resetElfCGGraphList();
	}
	else
	{
		resetElfGGGraphList();
	}

	updateGraphContainerLayout();
}

void VariablePlotUI::clearVariablePlot()
{
	m_chooseVarList.clear();
	ui.gvListWidget->clear();

	/* 先把图从布局里摘掉再 deleteLater：直接删控件会留下空布局项，
	   下次 updateGraphContainerLayout 会把已删除的 widget 再加回去。 */
	removeGraphContainerLayout();
	delteElfGGGraphList();
	delteElfCGGraphList();

	m_graphStartIndex = 0;
	m_curPage = 1;
	m_totalPage = 0;
	ui.pageLineEdit->setText(QString::fromLocal8Bit("0 页/ 共 0 页"));
}

void VariablePlotUI::slotVariableConfigClicked()
{
	if (mp_parentUI == nullptr)
	{
		return;
	}

	QList<GVNameType> picked;
	// 预勾选当前已绘图变量；返回 false = 取消 / 去配置页，此时什么都不动
	if (!mp_parentUI->pickPlotVariables(m_chooseVarList, picked))
	{
		return;
	}

	if (picked.isEmpty())
	{
		// 一个都没勾 = 清空绘图（与「清除绘图」等价）
		clearVariablePlot();
		return;
	}

	applyVariableSelection(picked,
						   ui.mccRadioButton->isChecked(),
						   ui.rowSpinBox->value(),
						   ui.colSpinBox->value());

	/* R1：回放期间重新选变量后，按当前步立即刷新动态表与绘图 */
	if (mp_parentUI != nullptr && mp_parentUI->isReplaying())
	{
		mp_parentUI->refreshReplayVariableView();
	}
}

void VariablePlotUI::slotClearPlotClicked()
{
	clearVariablePlot();
}

void VariablePlotUI::slotControlToolButtonClicked()
{
	bool visible = ui.controlContainer->isVisible();

	visible = !visible;
	ui.controlContainer->setVisible(visible);

	updateControlToolButtonText();
}

void VariablePlotUI::slotSplitScreenComboBoxChanged(int index)
{
	m_graphStartIndex = 0;
	updateGraphContainerLayout();
}

void VariablePlotUI::slotUpdateSimTimeout()
{
	m_simTimeInMS += m_updateSimTimeMS;
	updateSimTimeEdit();
}

//void VariablePlotUI::slotToolBarGalleryActionClicked(RibbonGalleryItem* item)
//{
//	Q_UNUSED(item);
//	RibbonGallery *gallery = (RibbonGallery*)sender();
//	int items = gallery->isItemSelected() ? gallery->selectedItem() : -1;
//
//	QRect rectItems = gallery->getItemsRect();
//	QSize sizeItems = gallery->galleryGroup()->size();
//	int itemsPerRow = rectItems.width() / sizeItems.width();
//
//	int col = items < 1 ? 0 : (items - 1) % itemsPerRow + 1;
//	int row = items < 1 ? 0 : (items - 1) / itemsPerRow + 1;
//
//	if (m_plotLayoutRowCount == row && m_plotLayoutColCount == col)
//	{
//		return;
//	}
//	else
//	{
//		m_plotLayoutRowCount = row;
//		m_plotLayoutColCount = col;
//		m_graphStartIndex = 0;
//		updateGraphContainerLayout();
//	}
//}

//void VariablePlotUI::slotDataReceive(short cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t adddress, QByteArray payload)
//{
//	
//}

void VariablePlotUI::slotGraphMoveMove(int id, double xValue)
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

void VariablePlotUI::slotGraphXAxisRangeChanged(int id, const QCPRange &range)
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

void VariablePlotUI::slotGraphYAxisRangeChanged(int id, const QCPRange &range)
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

void VariablePlotUI::initUI()
{
	initGraphContainerLayout();
	updatePlotLayoutControlsEnabled();	// U47：比较绘图下行列置灰
}

void VariablePlotUI::initConnects()
{
	connect(ui.controlToolButton, &QToolButton::clicked, this, &VariablePlotUI::slotControlToolButtonClicked);

	connect(ui.ggRadioButton, &QRadioButton::clicked, this, &VariablePlotUI::slotRadioButtonClicked);
	connect(ui.mccRadioButton, &QRadioButton::clicked, this, &VariablePlotUI::slotRadioButtonClicked);
	connect(ui.plotButton, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);
	//connect(ui.mccSetButton, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);

	/*connect(ui.historyData, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);
	connect(ui.start, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);
	connect(ui.pause, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);
	connect(ui.stop, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);*/

	connect(ui.graphUp, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);
	connect(ui.graphDown, &QPushButton::clicked, this, &VariablePlotUI::slotButtonClicked);

	// U47：变量列表区新增「变量配置」「清除绘图」
	connect(ui.variableConfigButton, &QPushButton::clicked, this, &VariablePlotUI::slotVariableConfigClicked);
	connect(ui.clearPlotButton, &QPushButton::clicked, this, &VariablePlotUI::slotClearPlotClicked);

}

void VariablePlotUI::updateControlToolButtonText()
{
	bool visible = ui.controlContainer->isVisible();

	QString toolButtonText = QString("<");
	if (visible)
	{
		toolButtonText = QString(">");
	}
	ui.controlToolButton->setText(toolButtonText);
}

void VariablePlotUI::dealHistoryData()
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

void VariablePlotUI::setDataReceive(const QString & cpuFullName, const QString & varName, double vlaue)
{
	setDataReceiveEx(cpuFullName, varName, vlaue, false);
}

void VariablePlotUI::setDataReceiveEx(const QString & cpuFullName, const QString & varName, double vlaue, bool isExcept)
{
	// 旧口径：x 取"仿真时长"（1 s 分辨率），保留给非快照路径
	setDataReceiveAt(m_simTimeInMS / 1000.0, cpuFullName, varName, vlaue, isExcept);
}

void VariablePlotUI::setDataReceiveAt(double x, const QString & cpuFullName, const QString & varName, double vlaue, bool isExcept)
{
	int varIndex = -1;
	for ( int i = 0; i <  m_chooseVarList.size(); ++i)
	{
		GVNameType gvInfo = m_chooseVarList[i];
		if (gvInfo.m_cpuFullName == cpuFullName && gvInfo.m_varName == varName)
		{
			varIndex = i;
			break;
		}
	}

	if (varIndex >= 0)
	{
		if (ui.ggRadioButton->isChecked())
		{
			if (!m_elfGGGraphList.isEmpty())
			{
				m_elfGGGraphList.at(varIndex)->slotAddPoint(x, vlaue, isExcept);
				m_elfGGGraphList.at(varIndex)->slotReplot();
			}

		}
		else
		{
			if (!m_elfCGGraphList.isEmpty())
			{
				// 多变量合并图：isExcept 只作用于对应 item（slotAddPoints 当前不支持，
				// U12b 先用 slotAddPoint 逐点推；多变量 isExcept 映射留 U15 补）
				m_elfCGGraphList.at(0)->slotAddPoints(x, vlaue, varIndex);
				m_elfCGGraphList.at(0)->slotReplot();
			}

		}
	}
}

// U12b: 快照推送处理（50 Hz）——读 DebugDataBus 快照，逐变量调 setDataReceiveEx
// S02：映射由 SynchroDebugManagerUI 在配置下发成功时注入（setSnapshotBinding）
void VariablePlotUI::setSnapshotBinding(int cpuId, const SnapshotBinding &binding)
{
	m_snapshotBindings.insert(cpuId, binding);
}

void VariablePlotUI::clearSnapshotBindings()
{
	m_snapshotBindings.clear();
}

VarDataSource *VariablePlotUI::swapSnapshotSource(int cpuId, VarDataSource *newSource)
{
	QMap<int, SnapshotBinding>::iterator it = m_snapshotBindings.find(cpuId);
	if (it == m_snapshotBindings.end())
	{
		return nullptr;
	}
	VarDataSource *old = it->source;
	it->source = newSource;
	return old;
}

/* D5：清空全部曲线并重置时间轴（不删除图控件，保留变量列表与布局） */
void VariablePlotUI::clearPlotData()
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		if (m_elfGGGraphList.at(i) != nullptr)
		{
			m_elfGGGraphList.at(i)->clearGraphData();
		}
	}
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		if (m_elfCGGraphList.at(i) != nullptr)
		{
			m_elfCGGraphList.at(i)->clearGraphData();
		}
	}
	m_snapshotBaseMs = -1;
	m_replayTimeSec = 0.0;
}

bool VariablePlotUI::snapshotBindingVarSlots(int cpuId, QString &cpuFullName, QHash<QString, quint16> &varSlots) const
{
	varSlots.clear();
	cpuFullName.clear();
	const QMap<int, SnapshotBinding>::const_iterator it = m_snapshotBindings.constFind(cpuId);
	if (it == m_snapshotBindings.constEnd())
	{
		return false;
	}
	cpuFullName = it->cpuFullName;
	for (QHash<QString, VarSlot>::const_iterator vit = it->vars.constBegin(); vit != it->vars.constEnd(); ++vit)
	{
		varSlots.insert(vit.key(), vit.value().slot);
	}
	return true;
}

QString VariablePlotUI::snapshotCpuFullName(int cpuId) const
{
	const QMap<int, SnapshotBinding>::const_iterator it = m_snapshotBindings.constFind(cpuId);
	if (it == m_snapshotBindings.constEnd())
	{
		return QString();
	}
	return it->cpuFullName;
}

bool VariablePlotUI::snapshotHasData(int cpuId) const
{
	const QMap<int, SnapshotBinding>::const_iterator it = m_snapshotBindings.constFind(cpuId);
	if (it == m_snapshotBindings.constEnd() || it->source == nullptr)
	{
		return false;
	}
	return it->source->hasData((quint8)cpuId);
}

void VariablePlotUI::slotSnapshotPushed(int cpuId, quint32 dirtyCount)
{
	Q_UNUSED(dirtyCount);	// 只有脏槽位计数，不区分具体槽位 —— 全量遍历已选变量即可

	/* D5：回放期间屏蔽实时快照混入，只允许回放步进（m_replayStepPushing）驱动的刷新 */
	if (m_replayMode && (mp_parentUI == nullptr || !mp_parentUI->isReplayStepPushing()))
	{
		return;
	}

	const QMap<int, SnapshotBinding>::const_iterator bit = m_snapshotBindings.constFind(cpuId);
	if (bit == m_snapshotBindings.constEnd())
	{
		return;
	}

	const SnapshotBinding &binding = bit.value();
	if (binding.source == nullptr || binding.vars.isEmpty())
	{
		return;
	}

	// 一帧都没收到过：不画（此时 readSlot 全是 0，画出来是一条假零线）
	if (!binding.source->hasData((quint8)cpuId))
	{
		return;
	}

	// x 轴：回放用录制时间，实时用真实经过时间（快照 20 ms 一拍，m_simTimeInMS 只有 1 s 分辨率）
	double x;
	if (m_replayMode)
	{
		x = m_replayTimeSec;
	}
	else
	{
		const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
		if (m_snapshotBaseMs < 0)
		{
			m_snapshotBaseMs = nowMs;
		}
		x = double(nowMs - m_snapshotBaseMs) / 1000.0;
	}

	for (int i = 0; i < m_chooseVarList.size(); ++i)
	{
		const GVNameType &gv = m_chooseVarList.at(i);
		if (gv.m_cpuFullName != binding.cpuFullName)
		{
			continue;
		}

		double value = 0.0;
		bool isGap = false;
		if (!snapshotValue(cpuId, gv.m_varName, value, isGap))
		{
			continue;	// 未映射 / 类型不支持（array、struct 占多槽且无元素类型）
		}

		setDataReceiveAt(x, gv.m_cpuFullName, gv.m_varName, value, isGap);
	}
}

bool VariablePlotUI::snapshotValue(int cpuId, const QString &varName, double &value, bool &isGap) const
{
	value = 0.0;
	isGap = false;

	const QMap<int, SnapshotBinding>::const_iterator bit = m_snapshotBindings.constFind(cpuId);
	if (bit == m_snapshotBindings.constEnd())
	{
		return false;
	}

	const SnapshotBinding &binding = bit.value();
	if (binding.source == nullptr)
	{
		return false;
	}

	const QHash<QString, VarSlot>::const_iterator vit = binding.vars.constFind(varName);
	if (vit == binding.vars.constEnd())
	{
		return false;
	}

	const VarSlot &vs = vit.value();

	/* P1-2：按 width 读够槽位再解码。f64 占 2 槽，只读 1 槽会得到半截值。
	   width 未知（0）时按单槽处理，与旧行为一致；上限 16 槽是防御（数组最大 56 B = 14 槽），
	   超出说明配置异常，不猜。 */
	int need = (vs.width > 0) ? ((int(vs.width) + 3) / 4) : 1;
	if (need > 16)
	{
		return false;
	}

	quint32 words[16];
	for (int i = 0; i < need; ++i)
	{
		if (!binding.source->readSlot((quint8)cpuId, (quint16)(vs.slot + i), words[i]))
		{
			return false;
		}
	}

	/* 任一槽缺口 → 整条算缺口：多槽变量半新半旧没有意义（03 §3.4.2「缺口只记录不推测」） */
	isGap = false;
	for (int i = 0; i < need; ++i)
	{
		if (binding.source->isSlotGap((quint8)cpuId, (quint16)(vs.slot + i)))
		{
			isGap = true;
			break;
		}
	}

	return DebugConfigCodec::multiSlotValueToDouble(words, need, vs.type, value);
}


void VariablePlotUI::start()
{
	/*if (m_chooseVarList.isEmpty())
	{
		return;
	}*/

	//if (m_runState == RunPause)
	//{
	//	m_runState = Running;
	//	startUpdateSimTimer();		//开启仿真时长计时,发送命令查询变量值的timer
	//	updateRunOperButtonState();
	//	return;
	//}

	// 启动接收数据线程，存储数据线程
	signalStartDataSaveThread();

	
	m_graphStartIndex = 0;


	//m_runState = Running;
	m_count = 0;
	// U51/S02：新一轮配置下发开始，清空上一轮旧曲线并重置快照时间轴（防止 X 轴归零后重叠回折）
	clearPlotData();
	m_snapshotBaseMs = -1;
	updateRunOperButtonState();
	updateGraphContainerLayout();

	//开启获取变量数据查询指令Timer
	//mp_elfUpdateGraphTimer->start(m_elfUpdateGraphTimeMS);
	//emit signalStartCmdSendThreadWork();	//开启命令发送线程
	startUpdateSimTimer();//开启仿真时长计时,发送命令查询变量值的timer
}

void VariablePlotUI::pause()
{
	//m_runState = RunPause;
	updateRunOperButtonState();
	stopUpdateSimTimer();
}

void VariablePlotUI::stop()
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



//	m_runState = RunStop;
	updateRunOperButtonState();

	m_simTimeInMS = 0;
	// S02：时间轴基点一起清，下次 start 后第一拍重新打点
	m_snapshotBaseMs = -1;
	stopUpdateSimTimer();
	updateSimTimeEdit();
}

void VariablePlotUI::updateRunOperButtonState()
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

void VariablePlotUI::connectForBaseGraphUI(BaseGraphUI *graphUI)
{
	if (graphUI)
	{
		connect(graphUI, &BaseGraphUI::signalMouseMove, this, &VariablePlotUI::slotGraphMoveMove);
		connect(graphUI, &BaseGraphUI::signalXAxisRangeChanged, this, &VariablePlotUI::slotGraphXAxisRangeChanged);
		connect(graphUI, &BaseGraphUI::signalYAxisRangeChanged, this, &VariablePlotUI::slotGraphYAxisRangeChanged);
	}
}

void VariablePlotUI::disconnectForBaseGraphUI(BaseGraphUI *graphUI)
{
	if (graphUI)
	{
		disconnect(graphUI, &BaseGraphUI::signalMouseMove, this, &VariablePlotUI::slotGraphMoveMove);
		disconnect(graphUI, &BaseGraphUI::signalXAxisRangeChanged, this, &VariablePlotUI::slotGraphXAxisRangeChanged);
		disconnect(graphUI, &BaseGraphUI::signalYAxisRangeChanged, this, &VariablePlotUI::slotGraphYAxisRangeChanged);
	}
}


void VariablePlotUI::changeTestRunControlUIStatus(bool status)
{
	//gp_SITTool->mp_testRunControlUI->changeUIStatus(status);
}

void VariablePlotUI::resetElfGGGraphList()
{
	delteElfGGGraphList();

	for (int i = 0; i < m_chooseVarList.size(); i++)
	{
		QString varName = m_chooseVarList.at(i).m_cpuFullName + ":" + m_chooseVarList.at(i).m_varName;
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

void VariablePlotUI::delteElfGGGraphList()
{
	for (int i = 0; i < m_elfGGGraphList.size(); ++i)
	{
		disconnectForBaseGraphUI(m_elfGGGraphList[i]);
		// TODO
		m_elfGGGraphList[i]->deleteLater();
	}
	m_elfGGGraphList.clear();
}

void VariablePlotUI::resetElfCGGraphList()
{
	delteElfCGGraphList();

	QStringList varNameList;
	for (int i = 0; i < m_chooseVarList.size(); i++)
	{
		varNameList.append(QString("%1:%2").arg(m_chooseVarList.at(i).m_cpuFullName).arg(m_chooseVarList.at(i).m_varName));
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

void VariablePlotUI::delteElfCGGraphList()
{
	for (int i = 0; i < m_elfCGGraphList.size(); ++i)
	{
		disconnectForBaseGraphUI(m_elfCGGraphList[i]);
		m_elfCGGraphList[i]->deleteLater();
	}
	m_elfCGGraphList.clear();
}

void VariablePlotUI::changePageText()
{
	QList<BaseGraphUI *> *elfGraphList = &m_elfGGGraphList;

	if (ui.mccRadioButton->isChecked())
	{
		elfGraphList = &m_elfCGGraphList;
	}

	m_totalPage = (elfGraphList->size() /(m_plotLayoutColCount * m_plotLayoutRowCount)) + (elfGraphList->size() % (m_plotLayoutColCount * m_plotLayoutRowCount) ? 1 : 0);
	ui.pageLineEdit->setText(QString::fromLocal8Bit("%1 页/ 共 %2 页").arg(m_curPage).arg(m_totalPage));
}

void VariablePlotUI::initGraphContainerLayout()
{
	mp_graphContainerLayout = new QGridLayout(ui.graphContainer);
	ui.graphContainer->setLayout(mp_graphContainerLayout);
}

void VariablePlotUI::removeGraphContainerLayout()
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

void VariablePlotUI::updateGraphContainerLayout()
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

void VariablePlotUI::initDataSaveWorker()
{
	mp_dataSaveThread = new QThread(this);
	mp_dataSaveWorker = new DataSaveWorker(nullptr);
	mp_dataSaveWorker->moveToThread(mp_dataSaveThread);
	connectDataSaveWorker(mp_dataSaveThread, mp_dataSaveWorker);
	mp_dataSaveThread->start();

	emit signalStartDataSaveThread();
}

void VariablePlotUI::connectDataSaveWorker(QThread *thread, DataSaveWorker *worker)
{
	connect(this, &VariablePlotUI::signalStartDataSaveThread, worker, &DataSaveWorker::slotStartSave);
	connect(this, &VariablePlotUI::signalStopDataSaveThread, worker, &DataSaveWorker::slotStopSave);

	connect(thread, &QThread::finished, worker, &DataSaveWorker::deleteLater);
}

void VariablePlotUI::disconnectDataSaveWorker(QThread *thread, DataSaveWorker *worker)
{
	disconnect(this, &VariablePlotUI::signalStartDataSaveThread, worker, &DataSaveWorker::slotStartSave);
	disconnect(this, &VariablePlotUI::signalStopDataSaveThread, worker, &DataSaveWorker::slotStopSave);

	disconnect(thread, &QThread::finished, worker, &DataSaveWorker::deleteLater);
}

void VariablePlotUI::initUpdateSimTimer()
{
	mp_updateSimTimer = new QTimer(this);
	connect(mp_updateSimTimer, &QTimer::timeout, this, &VariablePlotUI::slotUpdateSimTimeout);
}

void VariablePlotUI::startUpdateSimTimer()
{
	mp_updateSimTimer->start(m_updateSimTimeMS);
}

void VariablePlotUI::stopUpdateSimTimer()
{
	mp_updateSimTimer->stop();
}

void VariablePlotUI::updateSimTimeEdit()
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
