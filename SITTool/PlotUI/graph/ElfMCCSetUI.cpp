#include <QEventLoop>
#include <QMessageBox>
#include <QStandardItemModel>
#include <QStandardItem>

#include "ElfMCCSetUI.h"

#include "../../data/DataManager.h"
#include "../../SITTool.h"
#include "../../Elf/ElfData/ElfDataManager.h"
#include "../../Elf/ElfData/ElfTool.h"
#include "variable/GVNameTypeSelectUI.h"

ElfMCCSetUI::ElfMCCSetUI(QWidget *parent)
	: QDialog(parent)
{
	ui.setupUi(this);
	
	initElfMCCItemList();
	initTaskName();
	initElfDataProc();

	initUI();
	initConnects();


	QSize screenSize = ApplicationTools::getPrimaryScreenSize();
	QSize size = this->size();
	move((screenSize.width() - size.width()) / 2, (screenSize.height() - size.height()) / 2);
}

ElfMCCSetUI::~ElfMCCSetUI()
{

}

bool ElfMCCSetUI::eventFilter(QObject *watched, QEvent *event)
{
	return QDialog::eventFilter(watched, event);
}

void ElfMCCSetUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
		
	if (button == ui.addMCCVar)
	{
		ElfMCCItem mccItem;
		if (mp_elfDataProc != nullptr)
		{
			/*QEventLoop *preEventLoop = gp_dialogEventLoop;
			QWidget *preCurDialog = gp_curDialog;

			QEventLoop eventLoop;
			gp_dialogEventLoop = &eventLoop;

			ElfMCCItemSetUI mccItemSetUI(&eventLoop, mccItem);
			gp_curDialog = &mccItemSetUI;
			mccItemSetUI.show();
			gp_dialogEventLoop->exec();

			gp_curDialog = preCurDialog;
			gp_dialogEventLoop = preEventLoop;

			if (mccItemSetUI.isOk())
			{
				m_elfMCCItemList.append(mccItemSetUI.getElfMCCItem());
				fillTableModel();
			}*/
		}
	}
	else if (button == ui.gvName)
	{
		if (mp_elfDataProc != nullptr)
		{
			/*QEventLoop *preEventLoop = gp_dialogEventLoop;
			QWidget *preCurDialog = gp_curDialog;

			QEventLoop eventLoop;
			gp_dialogEventLoop = &eventLoop;

			GVNameTypeShowUI gvNameTypeShowUI(&eventLoop, mp_elfDataProc);
			gp_curDialog = &gvNameTypeShowUI;
			gvNameTypeShowUI.show();
			gp_dialogEventLoop->exec();

			gp_curDialog = preCurDialog;
			gp_dialogEventLoop = preEventLoop;*/
		}
	}
	else if (button == ui.ok)
	{
		m_isOk = true;
		mp_eventLoop->quit();
	}
}

void ElfMCCSetUI::slotTableButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	int row;
	int type;
	getRowAndTypeWithTableButton(button, row, type);
	if (row < 0)
	{
		return;
	}

	// 0：modify, 1: remove
	if (type == 0)
	{		
		const ElfMCCItem &mccItem = m_elfMCCItemList[row];
		if (mp_elfDataProc != nullptr)
		{
			/*QEventLoop *preEventLoop = gp_dialogEventLoop;
			QWidget *preCurDialog = gp_curDialog;

			QEventLoop eventLoop;
			gp_dialogEventLoop = &eventLoop;

			ElfMCCItemSetUI mccItemSetUI(&eventLoop, mccItem);
			gp_curDialog = &mccItemSetUI;
			mccItemSetUI.show();
			gp_dialogEventLoop->exec();

			gp_curDialog = preCurDialog;
			gp_dialogEventLoop = preEventLoop;

			if (mccItemSetUI.isOk())
			{
				m_elfMCCItemList[row] = mccItemSetUI.getElfMCCItem();
				fillTableModel();
			}*/
		}
	}	
	else if (type == 1)
	{
		mp_tableModel->removeRow(row);
		m_elfMCCItemList.removeAt(row);
	}
}

void ElfMCCSetUI::slotCloseButtonClicked()
{
	m_isOk = false;
	mp_eventLoop->quit();
}

void ElfMCCSetUI::initUI()
{
	initTableView();
	fillTableModel();
}

void ElfMCCSetUI::initConnects()
{
	connect(ui.addMCCVar, &QPushButton::clicked, this, &ElfMCCSetUI::slotButtonClicked);
	connect(ui.gvName, &QPushButton::clicked, this, &ElfMCCSetUI::slotButtonClicked);
	connect(ui.ok, &QPushButton::clicked, this, &ElfMCCSetUI::slotButtonClicked);
}

void ElfMCCSetUI::initTaskName()
{
	
}

void ElfMCCSetUI::initElfMCCItemList()
{
	DataManager *dataManager = DataManager::getInstance();
	//m_elfMCCItemList = dataManager->m_curElfTaskDetailInfo.m_mccGraphList;
}

void ElfMCCSetUI::initElfDataProc()
{
	//DataManager *dataManager = DataManager::getInstance();
	////QString elfFile = dataManager->m_curElfTaskDetailInfo.m_elfFile;
	//
	//ElfDataManager *elfDataManager = ElfDataManager::getInstance();
	//if (!elfDataManager->m_elfFileDataProcMap.contains(elfFile))
	//{
	//	QString elfInfoXmlPath = getElfFileInfoXmlPath(elfFile);

	//	bool ok = QFile::exists(elfInfoXmlPath);
	//	if (!ok)
	//	{
	//		DataManager::getInstance()->mp_padFTI->disconnectPadFTIFocus();
	//		QString title = QString::fromLocal8Bit("Elf信息不存在");
	//		QString message = QString::fromLocal8Bit("Elf信息不存在，文件：%1").arg(elfInfoXmlPath);
	//		BaseMessageBox box(QMessageBox::Warning, title, message);
	//		box.exec();
	//		DataManager::getInstance()->mp_padFTI->connectPadFTIFocus();
	//		return;
	//	}

	//	ElfFileInfo elfFileInfo;
	//	ElfFileInfoXMLManager::parseFromXML(elfFileInfo, elfInfoXmlPath);
	//	elfDataManager->addElfFileInfo(elfFileInfo);
	//}
	//mp_elfDataProc = elfDataManager->m_elfFileDataProcMap[elfFile];
}

void ElfMCCSetUI::initTableView()
{
	// init mp_tableModel
	mp_tableModel = new QStandardItemModel();

	QList<QString> headerList;
	headerList
		<< QString::fromLocal8Bit("名称A")
		<< QString::fromLocal8Bit("类型A")
		<< QString::fromLocal8Bit("名称B")
		<< QString::fromLocal8Bit("类型B")
		<< QString::fromLocal8Bit("名称C")
		<< QString::fromLocal8Bit("类型C")
		<< QString::fromLocal8Bit("名称D")
		<< QString::fromLocal8Bit("类型D")
		<< QString::fromLocal8Bit("修改")
		<< QString::fromLocal8Bit("移除")
		;
	mp_tableModel->setColumnCount(headerList.size());
	mp_tableModel->setHorizontalHeaderLabels(headerList);

	ui.tableView->setModel(mp_tableModel);
	ui.tableView->setAlternatingRowColors(true);
	ui.tableView->verticalHeader()->setDefaultSectionSize(40); // 设置默认行高
	ui.tableView->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
	ui.tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
	ui.tableView->setSelectionMode(QAbstractItemView::SingleSelection);
}

void ElfMCCSetUI::fillTableModel()
{
	mp_tableModel->removeRows(0, mp_tableModel->rowCount());
	for (int i = 0; i < m_elfMCCItemList.size(); ++i)
	{
		appendRowForTable(m_elfMCCItemList[i]);
	}
}

void ElfMCCSetUI::appendRowForTable(const ElfMCCItem &mccItem)
{
	QStandardItem *varNameAItem = new QStandardItem("");
	QStandardItem *varTypeAItem = new QStandardItem("");
	if (mccItem.m_hasA)
	{
		varNameAItem->setText(mccItem.m_varNameA);
		varTypeAItem->setText(mccItem.m_varTypeA);
	}
	QStandardItem *varNameBItem = new QStandardItem("");
	QStandardItem *varTypeBItem = new QStandardItem("");
	if (mccItem.m_hasB)
	{
		varNameBItem->setText(mccItem.m_varNameB);
		varTypeBItem->setText(mccItem.m_varTypeB);
	}
	QStandardItem *varNameCItem = new QStandardItem("");
	QStandardItem *varTypeCItem = new QStandardItem("");
	if (mccItem.m_hasC)
	{
		varNameCItem->setText(mccItem.m_varNameC);
		varTypeCItem->setText(mccItem.m_varTypeC);
	}
	QStandardItem *varNameDItem = new QStandardItem("");
	QStandardItem *varTypeDItem = new QStandardItem("");
	if (mccItem.m_hasD)
	{
		varNameDItem->setText(mccItem.m_varNameD);
		varTypeDItem->setText(mccItem.m_varTypeD);
	}
	
	QPushButton *modifyButton = new QPushButton(QString::fromLocal8Bit("修改"));
	connect(modifyButton, &QPushButton::clicked, this, &ElfMCCSetUI::slotTableButtonClicked);
	QPushButton *removeButton = new QPushButton(QString::fromLocal8Bit("移除"));
	connect(removeButton, &QPushButton::clicked, this, &ElfMCCSetUI::slotTableButtonClicked);

	int row = mp_tableModel->rowCount();
	mp_tableModel->insertRow(row);

	int col = 0;
	mp_tableModel->setItem(row, col++, varNameAItem);
	mp_tableModel->setItem(row, col++, varTypeAItem);
	mp_tableModel->setItem(row, col++, varNameBItem);
	mp_tableModel->setItem(row, col++, varTypeBItem);
	mp_tableModel->setItem(row, col++, varNameCItem);
	mp_tableModel->setItem(row, col++, varTypeCItem);
	mp_tableModel->setItem(row, col++, varNameDItem);
	mp_tableModel->setItem(row, col++, varTypeDItem);
	QModelIndex modifyButtonIndex = mp_tableModel->index(row, col++);
	ui.tableView->setIndexWidget(modifyButtonIndex, modifyButton);
	QModelIndex removeButtonIndex = mp_tableModel->index(row, col++);
	ui.tableView->setIndexWidget(removeButtonIndex, removeButton);
}

void ElfMCCSetUI::getRowAndTypeWithTableButton(const QPushButton* button, int &row, int &type)
{
	// 0：modify, 1: remove
	row = -1;

	int modifyButtonCol = 8;
	int removeButtonCol = 9;
	for (int i = 0; i < mp_tableModel->rowCount(); ++i)
	{
		QModelIndex modifyButtonIndex = mp_tableModel->index(i, modifyButtonCol);
		if (button == ui.tableView->indexWidget(modifyButtonIndex))
		{
			row = i;
			type = 0;
			break;
		}

		QModelIndex removeButtonIndex = mp_tableModel->index(i, removeButtonCol);
		if (button == ui.tableView->indexWidget(removeButtonIndex))
		{
			row = i;
			type = 1;
			break;
		}
	}
}
