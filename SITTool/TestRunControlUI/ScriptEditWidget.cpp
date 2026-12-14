#include "ScriptEditWidget.h"

#include "SITToolTools.h"
#include "data/DataManager.h"
#include "SITTool.h"

ScriptEditWidget::ScriptEditWidget(const QString &fileName, QWidget * parent) : QWidget(parent)
{
	ui.setupUi(this);
	
	initUI();
	initConnets();

	loadScriptFile(fileName);
	ui.scriptNameEdit->setText(fileName);
}

ScriptEditWidget::~ScriptEditWidget() 
{
	
}

void ScriptEditWidget::setTableWidgetResultItem(int index, QTableWidgetItem *resultItem, const QColor color)
{
	resultItem->setBackground(color);
	ui.tableWidget->setItem(index, 5, resultItem);
}

void ScriptEditWidget::setWidgetVisible(bool isShow)
{
	updateCpuStructrueList();
	this->setVisible(isShow);
}

void ScriptEditWidget::initUI()
{
	initTableWidget();
}

void ScriptEditWidget::initConnets()
{
	connect(ui.createButton, &QPushButton::clicked, this, &ScriptEditWidget::slotButtonClicked);
	connect(ui.deleteButton, &QPushButton::clicked, this, &ScriptEditWidget::slotButtonClicked);
	connect(ui.quickStart, &QPushButton::clicked, this, &ScriptEditWidget::slotButtonClicked);
	connect(ui.quickStop, &QPushButton::clicked, this, &ScriptEditWidget::slotButtonClicked);

	connect(ui.tableWidget, &QTableWidget::doubleClicked, this, &ScriptEditWidget::slotTableDoubleClicked);
}

void ScriptEditWidget::initTableWidget()
{
	//设置tableWidget共6列，且各列自适应宽
	ui.tableWidget->setColumnCount(6);
	ui.tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	ui.tableWidget->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

	//设置tablewidget列的索引名称
	QStringList verticalHeaderLabels = {
		QString::fromLocal8Bit("目标CPU"),
		QString::fromLocal8Bit("目标ELF"),
		QString::fromLocal8Bit("测试项"),
		QString::fromLocal8Bit("变量名称"),
		QString::fromLocal8Bit("写入(延时)值"),
		QString::fromLocal8Bit("执行结果") };
	ui.tableWidget->setHorizontalHeaderLabels(verticalHeaderLabels);

	ui.tableWidget->horizontalHeader()->setStyleSheet(
		"QHeaderView::section,QTableCornerButton:section{ \
        font-size:14pt; font-weight:bold; padding:3px; margin:0px; color:#DCDCDC;  border:1px solid #242424; \
		border-left-width:0px; border-right-width:1px; border-top-width:0px; border-bottom-width:1px; \
		background:qlineargradient(spread:pad,x1:0,y1:0,x2:0,y2:1,stop:0 #646464,stop:1 #525252); }"
	);

	//设置表格不可修改
	ui.tableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
}

void ScriptEditWidget::updateCpuStructrueList()
{
	m_cpuStructrueList.clear();
	for (auto it = gp_dataManager->m_cpuStructureStatusMap.begin(); it != gp_dataManager->m_cpuStructureStatusMap.end(); it++)
	{
		if (it.value())
		{
			m_cpuStructrueList.append(it.key());
		}
	}

	ui.cpuComboBox->clear();
	if (m_cpuStructrueList.isEmpty())
	{
		ui.cpuComboBox->addItem(QString::fromLocal8Bit("当前无CPU完成构型"));
		ui.cpuComboBox->setEnabled(false);
		ui.quickStart->setEnabled(false);
		ui.quickStop->setEnabled(false);
		ui.createButton->setEnabled(false);
		ui.deleteButton->setEnabled(false);
	}
	else
	{
		ui.cpuComboBox->addItems(m_cpuStructrueList);
		ui.cpuComboBox->setEnabled(true);
		ui.quickStart->setEnabled(true);
		ui.quickStop->setEnabled(true);
		ui.createButton->setEnabled(true);
		ui.deleteButton->setEnabled(true);
	}
}

void ScriptEditWidget::loadScriptFile(const QString &filePath)
{
	TestRunConfigInfoXMLManager::parseFromScriptXML(m_scriptInfoList, filePath);

	ui.tableWidget->setRowCount(m_scriptInfoList.size());

	for (int i = 0; i < m_scriptInfoList.size(); i++)
	{
		const ScriptInfo &info = m_scriptInfoList.at(i);
		QString typeName = getCmdTypeToStr(info.m_cmdType);
		QTableWidgetItem *cpuItem = new QTableWidgetItem(info.m_cpuName);
		QTableWidgetItem *elfItem = new QTableWidgetItem(info.m_elfName);
		QTableWidgetItem *typeItem = new QTableWidgetItem(typeName);
		//已停用的测试项（读取内存/写入内存）在载入历史脚本时显式标注，避免运行时静默跳过
		if (isDeprecatedScriptCmd(info.m_cmdType))
		{
			typeItem->setText(typeName + QString::fromLocal8Bit("（已停用）"));
			typeItem->setForeground(Qt::gray);
			typeItem->setToolTip(QString::fromLocal8Bit("该测试项已停用：变量读写改由调试配置下发与周期回传承担"));
		}
		QTableWidgetItem *varNameItem = new QTableWidgetItem(info.m_varName);
		QTableWidgetItem *parameterInfoItem = new QTableWidgetItem(info.m_parameterInfo);

		ui.tableWidget->setItem(i, 0, cpuItem);
		ui.tableWidget->setItem(i, 1, elfItem);
		ui.tableWidget->setItem(i, 2, typeItem);
		ui.tableWidget->setItem(i, 3, varNameItem);
		ui.tableWidget->setItem(i, 4, parameterInfoItem);
	}
}

void ScriptEditWidget::saveTableWidgetToXml()
{
	m_scriptInfoList.clear();
	for (int i = 0; i < ui.tableWidget->rowCount(); i++)
	{
		ScriptInfo info;
		info.m_cpuName = ui.tableWidget->item(i, 0)->text();
		info.m_elfName = ui.tableWidget->item(i, 1)->text();
		info.m_cmdType = QstringTotypeName(ui.tableWidget->item(i, 2)->text());
		info.m_varName = ui.tableWidget->item(i, 3)->text();
		info.m_parameterInfo = ui.tableWidget->item(i, 4)->text();

		m_scriptInfoList.append(info);
	}

	TestRunConfigInfoXMLManager::saveToScriptXML(m_scriptInfoList, ui.scriptNameEdit->text());
}

void ScriptEditWidget::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.createButton)
	{
		ScriptInfo scriptInfo;
		CreateScriptUI createScriptUI(scriptInfo,m_cpuStructrueList);
		if (createScriptUI.exec())
		{
			//当前表格新增一行数据
			ui.tableWidget->insertRow(ui.tableWidget->rowCount());
			//列添加内容
			QTableWidgetItem *firstColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_cpuName);
			ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 0, firstColItem);
			QTableWidgetItem *secondColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_elfName);
			ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 1, secondColItem);
			QTableWidgetItem *thirdColItem = new QTableWidgetItem(getCmdTypeToStr(createScriptUI.m_scriptInfo.m_cmdType));
			ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 2, thirdColItem);
			QTableWidgetItem *fourthColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_varName);
			ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 3, fourthColItem);
			QTableWidgetItem *fifthColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_parameterInfo);
			ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 4, fifthColItem);

			saveTableWidgetToXml();
		}
	}
	else if (button == ui.deleteButton)
	{
		ui.tableWidget->removeRow(ui.tableWidget->rowCount() - 1); // 删除最后一行
		saveTableWidgetToXml();
	}
	else if (button == ui.quickStart)
	{
		//当前表格新增一行数据
		ui.tableWidget->insertRow(ui.tableWidget->rowCount());
		//列添加内容
		QTableWidgetItem *firstColItem = new QTableWidgetItem(ui.cpuComboBox->currentText());
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 0, firstColItem);
		QTableWidgetItem *secondColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 1, secondColItem);
		QTableWidgetItem *thridColItem = new QTableWidgetItem(getCmdTypeToStr(CmdRun));
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 2, thridColItem);
		QTableWidgetItem *fourthColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 3, fourthColItem);
		QTableWidgetItem *fifthColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 4, fifthColItem);
		saveTableWidgetToXml();

	}
	else if (button == ui.quickStop)
	{
		//当前表格新增一行数据
		ui.tableWidget->insertRow(ui.tableWidget->rowCount());
		//列添加内容
		QTableWidgetItem *firstColItem = new QTableWidgetItem(ui.cpuComboBox->currentText());
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 0, firstColItem);
		QTableWidgetItem *secondColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 1, secondColItem);
		QTableWidgetItem *thridColItem = new QTableWidgetItem(getCmdTypeToStr(CmdStop));
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 2, thridColItem);
		QTableWidgetItem *fourthColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 3, fourthColItem);
		QTableWidgetItem *fifthColItem = new QTableWidgetItem("");
		ui.tableWidget->setItem(ui.tableWidget->rowCount() - 1, 4, fifthColItem);
		saveTableWidgetToXml();
	}
}

void ScriptEditWidget::slotTableDoubleClicked(const QModelIndex &index)
{
	ScriptInfo scriptInfo;

	int row = index.row();
	scriptInfo.m_cpuName = ui.tableWidget->item(row, 0)->text();
	scriptInfo.m_elfName = ui.tableWidget->item(row, 1)->text();
	scriptInfo.m_cmdType = QstringTotypeName(ui.tableWidget->item(row, 2)->text());
	scriptInfo.m_varName = ui.tableWidget->item(row, 3)->text();
	scriptInfo.m_parameterInfo = ui.tableWidget->item(row, 4)->text();

	CreateScriptUI createScriptUI(scriptInfo,m_cpuStructrueList);
	if (createScriptUI.exec())
	{
		//列添加内容
		QTableWidgetItem *firstColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_cpuName);
		ui.tableWidget->setItem(row, 0, firstColItem);
		QTableWidgetItem *secondColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_elfName);
		ui.tableWidget->setItem(row, 1, secondColItem);
		QTableWidgetItem *thirdColItem = new QTableWidgetItem(getCmdTypeToStr(createScriptUI.m_scriptInfo.m_cmdType));
		ui.tableWidget->setItem(row, 2, thirdColItem);
		QTableWidgetItem *fourthColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_varName);
		ui.tableWidget->setItem(row, 3, fourthColItem);
		QTableWidgetItem *fifthColItem = new QTableWidgetItem(createScriptUI.m_scriptInfo.m_parameterInfo);
		ui.tableWidget->setItem(row, 4, fifthColItem);

		saveTableWidgetToXml();
	}
}
