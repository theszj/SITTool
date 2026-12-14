#include <QStandardItemModel>
#include <QStandardItem>
#include <QItemSelectionModel>
#include "GVNameTypeSelectUI.h"
//#include "EditArrayRangeUI.h"
#include "../../../SITToolTools.h"
#include "data/ConfigInfo.h"
#include "data/DataManager.h"
#include "Elf/ElfData/GlobalVarInfo.h"

GVNameTypeSelectUI::GVNameTypeSelectUI(int UIType , QWidget *parent /*= 0*/)
	: QDialog(parent),m_UIType(UIType)
{
	ui.setupUi(this);

	initElfDataManager();

	initConnects();
	initUI();
	
}

GVNameTypeSelectUI::~GVNameTypeSelectUI()
{

}

void GVNameTypeSelectUI::setSelectGVNameList(const FccSyncConfigInfo &currentFccSyncConfigInfo)
{
	for (auto cpuItem = currentFccSyncConfigInfo.m_cpuSyncConfigInfoMap.begin(); cpuItem != currentFccSyncConfigInfo.m_cpuSyncConfigInfoMap.end(); ++cpuItem)
	{
		const CpuSyncConfigInfo &cpuSyncConfigInfo = cpuItem.value();

		for (GVNameType gvNameItem : cpuSyncConfigInfo.m_gvInfoList)
		{
			MulticastPortInfo portInfo;
			bool ok = gp_dataManager->getCpuInfo(gvNameItem.m_cpuFullName, portInfo);
			if (!ok)
			{
				continue;
			}

			addRowForSelectVarTable(gvNameItem);
		}
	}
	
}

bool GVNameTypeSelectUI::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == ui.varFilter || watched == ui.selectVarFilter)
	{
		if (event->type() == QEvent::MouseButtonPress)
		{
			QMouseEvent *mouseEvent = static_cast<QMouseEvent*>(event);
			if (mouseEvent->button() == Qt::LeftButton)
			{
				/*if (!gp_keyBoard->isVisible())
				{
					gp_keyBoard->setCurFouceWidget((QWidget*)watched);
					gp_keyBoard->slotShow();
				}*/
				return false; // 需要返回false, 这样watched继续处理鼠标事件
			}
			else
			{
				return false;
			}
		}
		else
		{
			return false;
		}
	}
	else
	{
		return QDialog::eventFilter(watched, event);
	}
}

void GVNameTypeSelectUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.ok)
	{
		getSelectGVBaseInfoList();

		m_isOk = true;
		accept();
		//this->close();
	}
	else if (button == ui.cancel)
	{
		m_isOk = false;
		reject();
		//this->close();
	}
	else if (button == ui.toRight)
	{
		if (m_currentCpuFullName.isEmpty() || m_currentElfName.isEmpty())
		{
			QMessageBox::warning(nullptr, QString::fromLocal8Bit("警告"), QString::fromLocal8Bit("参数错误，请检查是否正确选择CPU和ELF文件"));
			return;
		}
		disconnect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
		toRight();
		connect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);

		updateUI();
	}
	else if (button == ui.toLeft)
	{
		toLeft();
		updateUI();
	}
	else if (button == ui.check)
	{
		updateUI();
	}
}

void GVNameTypeSelectUI::slotFilterTextChanged(const QString &text)
{
	QLineEdit *lineEdit = (QLineEdit*)sender();

	QSet<int> selectIndexSet = getSelectGVTreeIndexSet();

	if (lineEdit == ui.varFilter) // 变量filter
	{
		QString elfBaseName = m_currentElfName.mid(0,m_currentElfName.indexOf("."));
		const QList<QString> &gvShowNameList = mp_elfDataManager->m_elfFileDataProcMap[m_currentCpuFullName].value(elfBaseName)->m_gvNameList;
		int size = gvShowNameList.size();

		QModelIndex rootIndex = ui.varTreeView->rootIndex();
		if (text.isEmpty())
		{
			for (int i = 0; i < size; ++i)
			{
				if (selectIndexSet.contains(i))
				{
					ui.varTreeView->setRowHidden(i, rootIndex, true);
				}
				else
				{
					ui.varTreeView->setRowHidden(i, rootIndex, false);
				}				
			}
		}
		else
		{
			for (int i = 0; i < size; ++i)
			{
				if (gvShowNameList[i].contains(text, Qt::CaseInsensitive) && !selectIndexSet.contains(i))
				{
					ui.varTreeView->setRowHidden(i, rootIndex, false);
				}
				else
				{
					ui.varTreeView->setRowHidden(i, rootIndex, true);
				}
			}
		}
	}
	else if (lineEdit == ui.selectVarFilter) // selectVarFilter
	{
		if (text.isEmpty())
		{
			int count = mp_selectVarTableModel->rowCount();
			for (int i = 0; i < count; ++i)
			{
				ui.selectVarTableView->showRow(i);
			}
		}
		else
		{
			int count = mp_selectVarTableModel->rowCount();
			for (int i = 0; i < count; ++i)
			{
				QStandardItem *item = mp_selectVarTableModel->item(i, 0);
				if (item->text().contains(text, Qt::CaseInsensitive))
				{
					ui.selectVarTableView->showRow(i);
				}
				else
				{
					ui.selectVarTableView->hideRow(i);
				}
			}
		}
	}
}

void GVNameTypeSelectUI::slotSelectVarTableButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	int row = getRowForSelectVarTableButton(button);
	if (row < 0)
	{
		return;
	}
	
	mp_selectVarTableModel->removeRow(row);
	emit ui.varFilter->textChanged(ui.varFilter->text());
}

void GVNameTypeSelectUI::slotComboBoxTextChanged(const QString &text)
{
	QComboBox *box = (QComboBox *)sender();
	QString cpuFullName;
	for (auto fccItem = m_fccSyncConfigInfoMap.begin(); fccItem != m_fccSyncConfigInfoMap.end(); ++fccItem)
	{
		const FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();
		//如果被选中，更改CPU名称
		if (fccSyncConfigInfo.m_checkedConfig)
		{
			cpuFullName = QString("%1%2").arg(fccSyncConfigInfo.m_fccName).arg(text);
			break;
		}
	}
	
	if (box == ui.cpuComboBox)
	{
		ui.elfComboBox->clear();		
		m_currentElfName = "";

		if (!mp_elfDataManager->m_elfFileDataProcMap.contains(cpuFullName))
		{
			return;
		}
		m_currentCpuFullName = cpuFullName;
		QHash<QString, ElfDataProc*> &tempMap = mp_elfDataManager->m_elfFileDataProcMap[cpuFullName];

		QStringList elfFileList;
		for (auto it = tempMap.begin(); it != tempMap.end(); it++)
		{
			elfFileList.append(it.value()->m_elfFileInfo.m_baseInfo.m_fileName);
		}
		
		if (!elfFileList.isEmpty())
		{
			ui.elfComboBox->addItems(elfFileList);
			ui.elfComboBox->setCurrentText(m_currentElfName);	
			m_currentElfName = ui.elfComboBox->currentText();
		}
	}
	
	updateVarTreeView();	
	
}

void GVNameTypeSelectUI::slotCloseButtonClicked()
{
	m_isOk = false;
	this->close();
}

void GVNameTypeSelectUI::slotSelectVarTableModelItemChanged(QStandardItem *item)
{
	updateUI();
}

void GVNameTypeSelectUI::initUI()
{
	configUiType();
	initVarTreeView();
	initSelectVarTableView();

	updataCpuCombobox();		//初始化CPU构型成功参数

}

void GVNameTypeSelectUI::initConnects()
{
	connect(ui.ok, &QPushButton::clicked, this, &GVNameTypeSelectUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &GVNameTypeSelectUI::slotButtonClicked);
	connect(ui.check, &QPushButton::clicked, this, &GVNameTypeSelectUI::slotButtonClicked);

	connect(ui.toRight, &QPushButton::clicked, this, &GVNameTypeSelectUI::slotButtonClicked);
	connect(ui.toLeft, &QPushButton::clicked, this, &GVNameTypeSelectUI::slotButtonClicked);

	connect(ui.varFilter, &QLineEdit::textChanged, this, &GVNameTypeSelectUI::slotFilterTextChanged);
	connect(ui.selectVarFilter, &QLineEdit::textChanged, this, &GVNameTypeSelectUI::slotFilterTextChanged);

	connect(ui.cpuComboBox, QOverload<const QString &>::of(&QComboBox::activated),this, &GVNameTypeSelectUI::slotComboBoxTextChanged);
	connect(ui.elfComboBox, QOverload<const QString &>::of(&QComboBox::activated), this, &GVNameTypeSelectUI::slotComboBoxTextChanged);

	connect(ui.FCC1CheckBox, &QCheckBox::stateChanged, this, &GVNameTypeSelectUI::slotQCheckBoxStateChanged);
	connect(ui.FCC2CheckBox, &QCheckBox::stateChanged, this, &GVNameTypeSelectUI::slotQCheckBoxStateChanged);
	connect(ui.FCC3CheckBox, &QCheckBox::stateChanged, this, &GVNameTypeSelectUI::slotQCheckBoxStateChanged);
	connect(ui.FCC4CheckBox, &QCheckBox::stateChanged, this, &GVNameTypeSelectUI::slotQCheckBoxStateChanged);
}

void GVNameTypeSelectUI::configUiType()
{
	//界面设置
	if (m_UIType == 0)
	{
		this->setWindowTitle(QString::fromLocal8Bit("同步配置"));
		ui.syncroDebugConfigGroupBox->show();
		ui.gvSelectGroupBox->setTitle(QString::fromLocal8Bit("变量下发配置"));
		ui.cpu1CheckBox->setEnabled(true);
		ui.cpu2CheckBox->setEnabled(true);
		ui.FCC1CheckBox->setEnabled(true);
		ui.FCC2CheckBox->setEnabled(true);
		ui.FCC3CheckBox->setEnabled(true);
		ui.FCC4CheckBox->setEnabled(true);
	}
	else if (m_UIType == 1)
	{
		this->setWindowTitle(QString::fromLocal8Bit("变量读取"));
		ui.syncroDebugConfigGroupBox->show();
		ui.gvSelectGroupBox->setTitle(QString::fromLocal8Bit("读取变量选择"));
		ui.cpu1CheckBox->setEnabled(false);
		ui.cpu2CheckBox->setEnabled(false);
		ui.FCC1CheckBox->setEnabled(true);
		ui.FCC2CheckBox->setEnabled(true);
		ui.FCC3CheckBox->setEnabled(true);
		ui.FCC4CheckBox->setEnabled(true);
	}
	else if (m_UIType == 2)
	{
		this->setWindowTitle(QString::fromLocal8Bit("脚本变量选择"));
		ui.syncroDebugConfigGroupBox->show();
		ui.gvSelectGroupBox->setTitle(QString::fromLocal8Bit("变量选择"));
		ui.cpu1CheckBox->setEnabled(false);
		ui.cpu2CheckBox->setEnabled(false);
		ui.FCC1CheckBox->setEnabled(true);
		ui.FCC2CheckBox->setEnabled(true);
		ui.FCC3CheckBox->setEnabled(true);
		ui.FCC4CheckBox->setEnabled(true);
	}
}

void GVNameTypeSelectUI::updateUI()
{
	QString message;
	bool result = check(message);

	QString styleSheet;
	bool enable;
	if (result)
	{
		styleSheet = "color:green";
		enable = true;
	}
	else
	{
		styleSheet = "color:red";
		enable = false;
	}
	
	ui.info->setStyleSheet(styleSheet);
	ui.info->setText(message);

	ui.ok->setEnabled(enable);
}

ElfDataProc::VarCheckState GVNameTypeSelectUI::check(const QString &varName, const QString &varType, const QString &varValue, QString &message)
{
	return mp_elfDataProc->doVarCheck(varName, varType, varValue, message);
}

bool GVNameTypeSelectUI::check(QString &message)
{
	QItemSelectionModel* selectionModel = ui.selectVarTableView->selectionModel();

	// 获取当前选中的行号
	QModelIndexList selectedIndexes = selectionModel->selectedIndexes();
	int selectRow = 0;
	if (selectedIndexes.isEmpty()) 
	{
		return false;
	}

	QModelIndex index = selectedIndexes.first(); // 获取第一个选中的索引
	selectRow = index.row(); // 获取行号
	QString varName = mp_selectVarTableModel->item(selectRow, 0)->text();
	QString varType = mp_selectVarTableModel->item(selectRow, 1)->text();

	ElfDataProc::VarCheckState vcs = check(varName, varType, QString(), message);

	if (vcs != ElfDataProc::VCSSuccess)
	{
		message = QString::fromLocal8Bit("行：%1。变量名称：%2。%3").arg(selectRow + 1).arg(varName).arg(message);
		return false;
	}
	message = QString::fromLocal8Bit("校验成功");
	return true;
}

void GVNameTypeSelectUI::toRight()
{
	QList<QModelIndex> selectedList;
	if (m_UIType == 2)
	{
		if (mp_selectVarTableModel->rowCount())
		{
			if (QMessageBox::Cancel == QMessageBox::question(this, QString::fromLocal8Bit("警告"), QString::fromLocal8Bit("当前已有选择变量，是否覆盖？"), QMessageBox::Ok, QMessageBox::Cancel))
			{
					return;
			}
		}
		mp_selectVarTableModel->setRowCount(0);
		selectedList.append(mp_varTreeSelectionModel->selectedRows(0).at(0));
	}
	else
	{
		selectedList.append(mp_varTreeSelectionModel->selectedRows(0));
	}
	
	bool ok;
	for (int i = 0; i < selectedList.size(); ++i)
	{
		const QModelIndex &selectedIndex = selectedList[i];
		QStandardItem *item = mp_varTreeModel->itemFromIndex(selectedIndex);

		// 获取默认的变量名称
		QString varName;
		ok = itemToDefaultVarName(item, varName);
		if (!ok)
		{
			continue;
		}

		// 是否是结构体
		bool isStruct;
		ok = mp_elfDataProc->isVarNameStruct(varName, isStruct);
		if (!ok)
		{
			continue;
		}
		if (isStruct)
		{
			continue;
		}

		// 是否是数组
		bool isArray;
		ok = mp_elfDataProc->isVarNameArray(varName, isArray);
		if (!ok)
		{
			continue;
		}

		////对数组不设置
		//if (isArray)
		//{
		//	EditArrayRangeUI editArrayRangeUI(varName, mp_elfDataProc);
		//	if (!editArrayRangeUI.exec())
		//	{
		//		continue;
		//	}
		//	
		//	// 获取最终生成的变量名称
		//	varName = editArrayRangeUI.getFinalVarName();
		//}
		
		QString typeName;
		mp_elfDataProc->getTypeNameWithVarName(varName, typeName);
		QString value("0");

		addRowForSelectVarTable(varName, typeName);
	}
	emit ui.varFilter->textChanged(ui.varFilter->text());
}

void GVNameTypeSelectUI::toLeft()
{
	QList<QModelIndex> selectedList = mp_selectVarSelectionModel->selectedRows(0);
	
	for (int i = selectedList.size() - 1; i >= 0; --i)
	{
		const QModelIndex &selectedIndex = selectedList[i];
		mp_selectVarTableModel->removeRow(selectedIndex.row());
	}
	emit ui.varFilter->textChanged(ui.varFilter->text());
}

QSet<int> GVNameTypeSelectUI::getSelectGVTreeIndexSet()
{
	QSet<int> set;

	for (int i = 0; i < mp_selectVarTableModel->rowCount(); ++i)
	{
		QString varName = mp_selectVarTableModel->item(i, 0)->text();
		QString gvName;
		bool ok = mp_elfDataProc->getGVNameWithVarName(varName, gvName);
		if (ok)
		{
			int index = mp_elfDataProc->m_gvNameTreeIndexMap[gvName];
			int mode = mp_elfDataProc->m_gvNameModeMap[gvName];

			/* 
				第0位：0（非结构体），1（结构体）
				第1位：0（非数组），1（数组）
				第2位：0（非指针），1（指针）
			*/
			if (mode == 0) 
			{
				set.insert(index);
			}
		}
	}

	return set;
}

bool GVNameTypeSelectUI::itemToDefaultVarName(QStandardItem *item, QString &varName)
{
	if (item == nullptr)
	{
		return false;
	}

	varName.clear();
	while (item != nullptr)
	{
		QString text = item->text();
		int leftBracketCount = text.count("[");
		for (int i = 0; i < leftBracketCount; ++i)
		{
			varName.prepend("[]");
		}
		int leftBracketIndex = text.indexOf("[");
		varName.prepend(text.mid(0, leftBracketIndex));
		if (item->parent() != nullptr)
		{
			varName.prepend(".");
		}
		item = item->parent();
	}

	return true;
}

void GVNameTypeSelectUI::initVarTreeView()
{
	mp_varTreeModel = new QStandardItemModel();
	QList<QString> headerList;
	headerList
		<< QString::fromLocal8Bit("变量名称")
		<< QString::fromLocal8Bit("类型")
		;
	mp_varTreeModel->setColumnCount(headerList.size());
	mp_varTreeModel->setHorizontalHeaderLabels(headerList);

	ui.varTreeView->setModel(mp_varTreeModel);
	ui.varTreeView->setSelectionMode(QAbstractItemView::ExtendedSelection);
	ui.varTreeView->setSelectionBehavior(QAbstractItemView::SelectRows);


	ui.varTreeView->setColumnWidth(0, 200);
	ui.varTreeView->setColumnWidth(1, 150);

	mp_varTreeSelectionModel = ui.varTreeView->selectionModel();
}

void GVNameTypeSelectUI::updateVarTreeView()
{
	if (m_syncFccNameList.isEmpty())
	{
		return;
	}
	
	if (!mp_elfDataManager->m_elfFileDataProcMap.contains(m_currentCpuFullName))
	{
		return;
	}
	// key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
	QHash<QString, ElfDataProc*> &tempMap = mp_elfDataManager->m_elfFileDataProcMap[m_currentCpuFullName];
	if (tempMap.isEmpty())
	{
		ui.varTreeView->setModel(nullptr);
		return;
	}

	QFileInfo info(ui.elfComboBox->currentText());
	QString elfBaseName = info.baseName();

	if (tempMap.contains(elfBaseName))
	{
		mp_elfDataProc = tempMap[elfBaseName];

		mp_varTreeModel = mp_elfDataProc->mp_varNameTreeModel;

		ui.varTreeView->setModel(mp_varTreeModel);
		ui.varTreeView->setColumnWidth(0, 400);
		ui.varTreeView->setEditTriggers(QAbstractItemView::NoEditTriggers);
		ui.varTreeView->setSelectionMode(QAbstractItemView::ExtendedSelection);

		mp_varTreeSelectionModel = ui.varTreeView->selectionModel();
	}
}

void GVNameTypeSelectUI::initSelectVarTableView()
{
	mp_selectVarTableModel = new QStandardItemModel();
	QList<QString> headerList;

	if (m_UIType == 0)
	{
		headerList
			<< QString::fromLocal8Bit("变量名称")
			<< QString::fromLocal8Bit("类型")
			<< QString::fromLocal8Bit("值输入")
			<< QString::fromLocal8Bit("CPU名称")
			<< QString::fromLocal8Bit("ELF文件")
			;
	}
	else
	{
		headerList
			<< QString::fromLocal8Bit("变量名称")
			<< QString::fromLocal8Bit("类型")
			<< QString::fromLocal8Bit("CPU名称")
			<< QString::fromLocal8Bit("ELF文件")
			;
	}
	
	mp_selectVarTableModel->setColumnCount(headerList.size());
	mp_selectVarTableModel->setHorizontalHeaderLabels(headerList);
	connect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
		
	ui.selectVarTableView->setModel(mp_selectVarTableModel);
	ui.selectVarTableView->verticalHeader()->setVisible(true);	// 显示首行
	ui.selectVarTableView->verticalHeader()->setDefaultSectionSize(40); // 设置默认行高
	ui.selectVarTableView->setSelectionMode(QAbstractItemView::ExtendedSelection);
	ui.selectVarTableView->setSelectionBehavior(QAbstractItemView::SelectRows);

	ui.selectVarTableView->setColumnWidth(0, 220);
	ui.selectVarTableView->setColumnWidth(1, 150);
	mp_selectVarSelectionModel = ui.selectVarTableView->selectionModel();
}

void GVNameTypeSelectUI::addRowForSelectVarTable(const GVNameType &gvInfo)
{
	disconnect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
	QStandardItem *varNameItem = new QStandardItem(gvInfo.m_varName);
	QStandardItem *varTypeItem = new QStandardItem(gvInfo.m_varType);
	QStandardItem *varValueInputItem = new QStandardItem(QString::number(gvInfo.m_inputValue,'g',2));

	MulticastPortInfo portInfo;
	bool ok = gp_dataManager->getCpuInfo(gvInfo.m_cpuFullName, portInfo);
	if (!ok)
	{
		return;
	}
	QStandardItem *cpuNameItem = new QStandardItem(portInfo.m_cpuName);	//cpu
	QStandardItem *elfNameItem = new QStandardItem(gvInfo.m_elfBaseName);	//cpu

	int col = 0;
	int insertRow = mp_selectVarTableModel->rowCount();
	mp_selectVarTableModel->setItem(insertRow, col++, varNameItem);
	mp_selectVarTableModel->setItem(insertRow, col++ , varTypeItem);
	if (m_UIType == 0)
	{
		mp_selectVarTableModel->setItem(insertRow, col++, varValueInputItem);
	}
	mp_selectVarTableModel->setItem(insertRow, col++ , cpuNameItem);	//cpu
	mp_selectVarTableModel->setItem(insertRow, col++ , elfNameItem);	//elf

	connect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
}

void GVNameTypeSelectUI::addRowForSelectVarTable(const QString &varName, const QString &typeName)
{
	disconnect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
	QStandardItem *varNameItem = new QStandardItem(varName);
	QStandardItem *varTypeItem = new QStandardItem(typeName);
	QStandardItem *varValueInputItem = new QStandardItem("0");
	QStandardItem *cpuNameItem = new QStandardItem(ui.cpuComboBox->currentText());	//cpu
	QStandardItem *elfNameItem = new QStandardItem(ui.elfComboBox->currentText());	//cpu

	int col = 0;
	int insertRow = mp_selectVarTableModel->rowCount();
	mp_selectVarTableModel->setItem(insertRow, col++, varNameItem);
	mp_selectVarTableModel->setItem(insertRow, col++, varTypeItem);
	if (m_UIType == 0)
	{
		mp_selectVarTableModel->setItem(insertRow, col++, varValueInputItem);
	}
	mp_selectVarTableModel->setItem(insertRow, col++, cpuNameItem);	//cpu
	mp_selectVarTableModel->setItem(insertRow, col++, elfNameItem);	//elf

	//该行选中
	QModelIndex index = mp_selectVarTableModel->index(insertRow, 0);
	ui.selectVarTableView->setCurrentIndex(index);

	connect(mp_selectVarTableModel, &QStandardItemModel::itemChanged, this, &GVNameTypeSelectUI::slotSelectVarTableModelItemChanged);
}

int GVNameTypeSelectUI::getRowForSelectVarTableButton(QPushButton *button)
{
	int buttonCol = 2;
	int row = -1;

	for (int i = 0; i < mp_selectVarTableModel->rowCount(); ++i)
	{
		QModelIndex modelIndex = mp_selectVarTableModel->index(i, buttonCol);
		QWidget *widget = ui.selectVarTableView->indexWidget(modelIndex);
		if (widget == button)
		{
			row = i;
			break;
		}
	}

	return row;
}

void GVNameTypeSelectUI::initElfDataManager()
{
	mp_elfDataManager = ElfDataManager::getInstance();
}

void GVNameTypeSelectUI::getSelectGVBaseInfoList()
{
	//获取当前选择的是FCC还是BFCC
	QString fccName;
	for (auto fccItem = m_fccSyncConfigInfoMap.begin(); fccItem != m_fccSyncConfigInfoMap.end(); ++fccItem)
	{
		FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();

		if (fccSyncConfigInfo.m_checkedConfig)
		{
			fccName = fccSyncConfigInfo.m_fccName;
		}
	}

	//获取当前选择的全局变量表格信息
	QMap<QString, QList<GVNameType>> currentSelectGVNameTypeMap;
	for (int i = 0; i < mp_selectVarTableModel->rowCount(); ++i)
	{
		int col = 0;
		QString varName = mp_selectVarTableModel->item(i, col++)->text();
		QString varType = mp_selectVarTableModel->item(i, col++)->text();
		GVNameType gvNameTypeinfo(varName, varType);
		if (m_UIType == 0)
		{
			QString inputValue = mp_selectVarTableModel->item(i, col++)->text();
			gvNameTypeinfo.m_inputValue = inputValue.toDouble();
		}
		gvNameTypeinfo.m_cpuFullName = QString("%1%2").arg(fccName).arg(mp_selectVarTableModel->item(i, col)->text());
		gvNameTypeinfo.m_cpuBaseName = mp_selectVarTableModel->item(i, col++)->text();
		QString elfName = mp_selectVarTableModel->item(i, col++)->text();
		gvNameTypeinfo.m_elfBaseName = elfName.mid(0, elfName.indexOf("."));
		
		if (currentSelectGVNameTypeMap.contains(gvNameTypeinfo.m_cpuBaseName))
		{
			QList<GVNameType> & tempGvInfoList = currentSelectGVNameTypeMap[gvNameTypeinfo.m_cpuBaseName];
			tempGvInfoList << gvNameTypeinfo;
		}
		else
		{
			currentSelectGVNameTypeMap.insert(gvNameTypeinfo.m_cpuBaseName, QList<GVNameType>() << gvNameTypeinfo);
		}
	}

	//解析elf文件，获取全局变量地址信息
	ElfDataManager *elfDataManager = ElfDataManager::getInstance();
	for (auto cpuItem = currentSelectGVNameTypeMap.begin(); cpuItem != currentSelectGVNameTypeMap.end(); ++cpuItem)
	{
		QString cpuName = cpuItem.key();
		QList<GVNameType> &gvInfoList = cpuItem.value();
		QMap <QString, QMap<QString, ElfVarProtocolInfo>> elfVarPrototolInfoMap;
		elfDataManager->getElfVarProtocolInfoMap(gvInfoList, elfVarPrototolInfoMap);
		//将解析到的elf信息放入GVNameType中
		for (GVNameType &gvNameItem : gvInfoList)
		{
			if (elfVarPrototolInfoMap.contains(gvNameItem.m_elfBaseName))
			{
				QMap<QString, ElfVarProtocolInfo> &elfItem = elfVarPrototolInfoMap[gvNameItem.m_elfBaseName];
				if (elfItem.contains(gvNameItem.m_varName))
				{
					gvNameItem.m_elfVarProtocolInfo = elfItem[gvNameItem.m_varName];
					continue;
				}
			}
		}
	}

	//放入map中
	for (auto fccItem = m_fccSyncConfigInfoMap.begin(); fccItem != m_fccSyncConfigInfoMap.end(); ++fccItem)
	{
		FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();
		
		if (fccSyncConfigInfo.m_checkedConfig)
		{
			//将已选择的全局变量放入map中
			for (auto cpuItem = currentSelectGVNameTypeMap.begin(); cpuItem != currentSelectGVNameTypeMap.end(); ++cpuItem)
			{
				QString cpuName = cpuItem.key();
				if (fccSyncConfigInfo.m_cpuSyncConfigInfoMap.contains(cpuName))
				{
					CpuSyncConfigInfo &cpuSyncConfigInfo = fccSyncConfigInfo.m_cpuSyncConfigInfoMap[cpuName];

					//将全局变量信息更换为真正fcccpu信息（上面查找变量详细地址时，因为同步配置的原因只取了其中一个CPU的变量，所以变量中的CPU名称需要改为正确的）
					QList<GVNameType> &gvInfoList = cpuItem.value();
					for (int i = 0; i <gvInfoList.size(); ++i)
					{
						GVNameType &gvInfo = gvInfoList[i];
						if (gvInfo.m_cpuBaseName == cpuSyncConfigInfo.m_cpuName)
						{
							gvInfo.m_cpuFullName = cpuSyncConfigInfo.m_cpuFullName;
							cpuSyncConfigInfo.m_gvInfoList << gvInfo;
						}						
					}
				}
			}
		}
	}
}

void GVNameTypeSelectUI::initFccSyncConfigInfoMap(const QList<QString> &syncFccNameList)
{
	m_syncFccNameList = syncFccNameList;

	m_fccSyncConfigInfoMap.clear();

	//获取界面FCC和CPU复选框
	QList<QCheckBox*> fccCheckBoxList;
	fccCheckBoxList
		<< ui.FCC1CheckBox
		<< ui.FCC2CheckBox
		<< ui.FCC3CheckBox
		<< ui.FCC4CheckBox;

	int fccCounts = 0;	//已配置FCC个数

						//根据配置文件初始化
	MulticastConfigInfo &info = gp_dataManager->m_configInfo.m_multicastConfigInfo;
	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		MulticastPortInfo tempPortInfo = info.m_portInfoList[i];
		if (!m_fccSyncConfigInfoMap.contains(tempPortInfo.m_fccName))
		{
			//初始化FCC信息
			FccSyncConfigInfo fccSyncConfigInfo;
			fccSyncConfigInfo.m_fccName = tempPortInfo.m_fccName;
			fccSyncConfigInfo.m_checkedConfig = m_syncFccNameList.contains(tempPortInfo.m_fccName);
			if (fccCounts < 4)
			{
				fccSyncConfigInfo.mp_fccCheckBox = fccCheckBoxList[fccCounts++];
				fccSyncConfigInfo.mp_fccCheckBox->setChecked(fccSyncConfigInfo.m_checkedConfig);
				fccSyncConfigInfo.mp_fccCheckBox->setText(fccSyncConfigInfo.m_fccName);
			}
			else
			{
				return;
			}

			//初始化CPU信息
			CpuSyncConfigInfo cpuSyncInfo;
			cpuSyncInfo.m_cpuName = tempPortInfo.m_cpuName;
			cpuSyncInfo.m_fccName = tempPortInfo.m_fccName;
			cpuSyncInfo.m_cpuFullName = QString("%1%2").arg(tempPortInfo.m_fccName).arg(tempPortInfo.m_cpuName);
			cpuSyncInfo.m_checkedConfig = true;
			cpuSyncInfo.m_gvInfoList.clear();

			fccSyncConfigInfo.m_cpuSyncConfigInfoMap.insert(cpuSyncInfo.m_cpuName, cpuSyncInfo);
			m_fccSyncConfigInfoMap.insert(tempPortInfo.m_fccName, fccSyncConfigInfo);
		}
		else
		{
			FccSyncConfigInfo &fccSyncConfigInfo = m_fccSyncConfigInfoMap[tempPortInfo.m_fccName];

			if (!fccSyncConfigInfo.m_cpuSyncConfigInfoMap.contains(tempPortInfo.m_cpuName))
			{
				CpuSyncConfigInfo cpuSyncInfo;
				cpuSyncInfo.m_cpuName = tempPortInfo.m_cpuName;
				cpuSyncInfo.m_fccName = tempPortInfo.m_fccName;
				cpuSyncInfo.m_cpuFullName = QString("%1%2").arg(tempPortInfo.m_fccName).arg(tempPortInfo.m_cpuName);
				cpuSyncInfo.m_checkedConfig = true;
				cpuSyncInfo.m_gvInfoList.clear();

				fccSyncConfigInfo.m_cpuSyncConfigInfoMap.insert(cpuSyncInfo.m_cpuName, cpuSyncInfo);
			}
		}
	}

	//更新CPU名称
	for (auto fccItem = m_fccSyncConfigInfoMap.begin(); fccItem != m_fccSyncConfigInfoMap.end(); ++fccItem)
	{
		const FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();
		//如果被选中，更改CPU名称
		if (fccSyncConfigInfo.m_checkedConfig)
		{
			setCPUCheckBoxText(fccSyncConfigInfo.m_fccName);
			break;
		}
	}
}

void GVNameTypeSelectUI::setFccChekeBoxState(const QString & fccName, bool isChecked)
{
	if (m_fccSyncConfigInfoMap.contains(fccName))
	{
		FccSyncConfigInfo &fccSyncConfigInfo = m_fccSyncConfigInfoMap[fccName];
		fccSyncConfigInfo.mp_fccCheckBox->setChecked(isChecked);
		fccSyncConfigInfo.m_checkedConfig = isChecked;
	}
}

void GVNameTypeSelectUI::setCPUCheckBoxText(const QString & fccName)
{
	QList<QCheckBox*> cpuCheckBoxList;
	cpuCheckBoxList
		<< ui.cpu1CheckBox
		<< ui.cpu2CheckBox;

	if (!m_fccSyncConfigInfoMap.contains(fccName))
	{
		return;
	}

	FccSyncConfigInfo &fccSyncConfigInfo = m_fccSyncConfigInfoMap[fccName];
	QList<QString> fccWithCpuNameList = fccSyncConfigInfo.m_cpuSyncConfigInfoMap.keys();
	for (int i = 0; i < fccWithCpuNameList.size(); ++i)
	{
		if (i > 2)
		{
			break;
		}

		cpuCheckBoxList[i]->setText(fccWithCpuNameList.at(i));
		cpuCheckBoxList[i]->setChecked(true);
	}

	updataCpuCombobox();
}

void GVNameTypeSelectUI::updataCpuCombobox()
{
	ui.cpuComboBox->clear();

	//更新CPU名称
	for (auto fccItem = m_fccSyncConfigInfoMap.begin(); fccItem != m_fccSyncConfigInfoMap.end(); ++fccItem)
	{
		const FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();
		//如果被选中，更改CPU名称
		if (fccSyncConfigInfo.m_checkedConfig)
		{
			QList<QString> fccWithCpuNameList = fccSyncConfigInfo.m_cpuSyncConfigInfoMap.keys();
			for (int i = 0; i < fccWithCpuNameList.size(); ++i)
			{
				if (i > 2)
				{
					break;
				}

				ui.cpuComboBox->addItem(fccWithCpuNameList.at(i));
			}

			ui.cpuComboBox->setCurrentIndex(0);
			emit ui.cpuComboBox->activated(ui.cpuComboBox->currentText());
			return;
		}
	}

	
}

void GVNameTypeSelectUI::getSelectVarList(QStringList &list)
{
	int rowCount = mp_selectVarTableModel->rowCount();

	for (int row = 0; row < rowCount; ++row) {
		// 获取第一列的数据
		QModelIndex index = mp_selectVarTableModel->index(row, 0);
		QString text = mp_selectVarTableModel->data(index, Qt::DisplayRole).toString();
		list.append(text);
	}
}

void GVNameTypeSelectUI::slotQCheckBoxStateChanged(int state)
{
	QCheckBox * checkBox = (QCheckBox *)(sender());
	
	
	if (checkBox == ui.FCC1CheckBox || checkBox == ui.FCC2CheckBox || checkBox == ui.FCC3CheckBox)
	{
		setFccChekeBoxState(checkBox->text().trimmed(), state);

		if (ui.FCC1CheckBox->isChecked() || ui.FCC2CheckBox->isChecked() || ui.FCC3CheckBox->isChecked())
		{
			ui.FCC4CheckBox->setEnabled(false);
		}
		else
		{
			ui.FCC4CheckBox->setEnabled(true);
		}
		
		setCPUCheckBoxText(checkBox->text().trimmed());
		
	}	
	else if (checkBox == ui.FCC4CheckBox)
	{
		setFccChekeBoxState(checkBox->text().trimmed(), state);
		state ? ui.FCC1CheckBox->setEnabled(false) : ui.FCC1CheckBox->setEnabled(true);
		state ? ui.FCC2CheckBox->setEnabled(false) : ui.FCC2CheckBox->setEnabled(true);
		state ? ui.FCC3CheckBox->setEnabled(false) : ui.FCC3CheckBox->setEnabled(true);
		setCPUCheckBoxText(checkBox->text().trimmed());
		
	}
	else if (checkBox == ui.cpu1CheckBox || checkBox == ui.cpu2CheckBox)
	{
		updataCpuCombobox();		//初始化CPU构型成功参数
	}

}
