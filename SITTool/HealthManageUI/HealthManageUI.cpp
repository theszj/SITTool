#include <QMessageBox>
#include "HealthManageUI.h"
#include "../StyleTools.h"
#include "../SITToolTools.h"


HealthManageUI::HealthManageUI(QWidget* parent)
	: QWidget(parent)
{
	ui.setupUi(this);
	this->setWindowTitle(QString::fromLocal8Bit("配置管理界面"));

	m_configDialog.getCurrentCheckConfig(m_checkInfoMap);
	
	initUI();
	initConnect();

	mp_threadPool = QThreadPool::globalInstance();
	mp_threadPool->setMaxThreadCount(32);

	startBootCheck();
}

HealthManageUI::~HealthManageUI()
{
	clearCheckItemMap();

	//等待线程池所有工作线程完成任务
	QThreadPool *threadPool = QThreadPool::globalInstance();
	threadPool->waitForDone();
}


void HealthManageUI::installToolBar(RibbonPage *page)
{
	int groupIndex = 0;

	//操作
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("操作"));
		page->insertGroup(groupIndex++, group);
		mp_configAction = new QAction(QString::fromLocal8Bit("配置检查项"));
		setMenuAction(mp_configAction, fa::gear);
		group->addAction(mp_configAction, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_configAction, group);
		mp_configAction->setCheckable(false);
		mp_configAction->setChecked(false);
		connect(mp_configAction, &QAction::triggered, this, &HealthManageUI::slotToolBarActionClicked);

		mp_reportAction = new QAction(QString::fromLocal8Bit("生成报告"));
		setMenuAction(mp_reportAction, fa::save);
		group->addAction(mp_reportAction, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_reportAction, group);
		mp_reportAction->setCheckable(false);
		mp_reportAction->setChecked(false);
		connect(mp_reportAction, &QAction::triggered, this, &HealthManageUI::slotToolBarActionClicked);
	}
}

void HealthManageUI::slotToolBarActionClicked()
{
	QAction* action = (QAction*)sender();

	if (action == mp_configAction)
	{
		int result = m_configDialog.exec();
		if (result == QDialog::Accepted)
		{
			m_configDialog.getCurrentCheckConfig(m_checkInfoMap);
			updateTreeView();
		}
	}
	else if (action == mp_actionSelectFileSavePath)
	{
		QString dir = ApplicationTools::getCurrentAppDir();
		QString selectDir = QFileDialog::getExistingDirectory(this, QString::fromLocal8Bit("请选择导出文件路径"), dir);
		if (!selectDir.isEmpty())
		{
			mp_fileSavePath->setText(selectDir);
		}

	}
	else if (action == mp_reportAction)
	{
		QString dir = ApplicationTools::getCurrentAppDir();
		QString selectDir = QFileDialog::getExistingDirectory(this, QString::fromLocal8Bit("请选择导出文件路径"), dir);
		if (selectDir.isEmpty())
		{
			return;
		}
		QString fileName = selectDir + "/" + "HealthCheckResult";
		QMap<unsigned int, QList<QPair<QString, QString>>> checkResutMap;
		for (auto it = m_checkItemMap.begin(); it != m_checkItemMap.end(); it++)
		{
			QList<QPair<QString, QString>> resList;
			it.value()->getResult(resList);
			checkResutMap[it.key()] = resList;
		}

		
	}
}

void HealthManageUI::slotStartCheck(unsigned int checkItemID)
{
	Log::info(QString("Start HealthCheck is %1").arg(HealthManageDialog::getCheckItemInfo(checkItemID)));

	QList<CheckTask*> taskList;
	switch (checkItemID)
	{
	case 0:
		taskList << CheckTaskFactory::createCheckTask(TN_SoftWareInfo, this, "slotRecvResult", checkItemID);
		break;
	case 1:
		taskList << CheckTaskFactory::createCheckTask(TN_CardConnectivity, this, "slotRecvResult", checkItemID);
	case 2:
		taskList << CheckTaskFactory::createCheckTask(TN_UDPConnectivity, this, "slotRecvResult", checkItemID);
		break;
	default:
		break;
	}

	for (int i = 0; i < taskList.size(); i++)
	{
		//线程池会帮我们释放任务对象，无需手动释放
		mp_threadPool->start(taskList[i]);
	}
}

void HealthManageUI::slotRecvResult(unsigned int checkItemID, QStringList resList)
{
	if (m_checkItemMap.contains(checkItemID))
	{
		QList<QPair<QString, QString>> checkResult;
		for (auto it : resList)
		{
			QStringList res = it.split("=");
			if (res.size() >= 2)
			{
				checkResult.append(QPair<QString, QString>(res[0], res[1]));
			}
		}
		m_checkItemMap[checkItemID]->updateResult(checkResult);
	}
}

void HealthManageUI::slotButtonClicked()
{
	QPushButton* button = (QPushButton*)(sender());
	if (button == ui.stopAllButton)
	{
		for (auto it : m_checkItemMap)
		{
			it->stopCheck();
		}
	}
}

void HealthManageUI::initUI()
{
	ui.topWidget->setFixedHeight(50);
	initTreeView();
}

void HealthManageUI::initConnect()
{
	connect(ui.stopAllButton,&QPushButton::clicked,this,&HealthManageUI::slotButtonClicked);
}


void HealthManageUI::setActionControl(QAction * action, RibbonGroup * group)
{
	RibbonControl* control = group->controlByAction(action);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);

}

void HealthManageUI::initTreeView()
{
	ui.treeView->setHeaderHidden(false);
	ui.treeView->setEditTriggers(QAbstractItemView::NoEditTriggers);
	ui.treeView->setSelectionMode(QAbstractItemView::NoSelection);	//设置不可选中
	ui.treeView->setLayoutDirection(Qt::RightToLeft);
	ui.treeView->setStyleSheet("QTreeView{border:1px solid lightgray;font: normal normal 20px \"Microsoft YaHei\";};QTreeView::item{height: 30px;}");
	ui.treeView->setFocusPolicy(Qt::NoFocus);
	ui.treeView->header()->setVisible(false);

	ItemTextLeftDelegate* delegate = new ItemTextLeftDelegate(ui.treeView);
	ui.treeView->setItemDelegate(delegate);

	if (!mp_treeModel)
	{
		mp_treeModel = new QStandardItemModel;
		ui.treeView->setModel(mp_treeModel);
	}
	updateTreeView();
}

void HealthManageUI::updateTreeView()
{
	
	clearTreeView();
	clearCheckItemMap();
	
	for (auto it = m_checkInfoMap.begin(); it != m_checkInfoMap.end(); it++)
	{

		QStandardItem* topLevelItem = new QStandardItem(HealthManageDialog::getCheckTypeName((HealthManageDialog::CheckType)it.key()));
		topLevelItem->setBackground(QBrush(QColor(230, 230, 230)));
		mp_treeModel->appendRow(QList<QStandardItem*>() << topLevelItem);
		

		const QVector<unsigned int>& vec = it.value();
		for (int i = 0; i < vec.size(); i++)
		{
			QStandardItem* item = new  QStandardItem();
			topLevelItem->appendRow(QList<QStandardItem*>() << item);
			
			CheckItem* checkItem = new CheckItem(vec[i]);
			ui.treeView->setIndexWidget(item->index(), checkItem->getWidget());
			m_checkItemMap[vec[i]] = checkItem;

			QLayoutItem* it = checkItem->getWidget()->layout()->itemAt(0);
			CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
			if (checkItemUI)
			{
				connect(checkItemUI, &CheckItemUI::signalStartCheck, this, &HealthManageUI::slotStartCheck);
			}
		}

	}

	ui.treeView->expandAll();
}

void HealthManageUI::clearTreeView()
{
	if (!mp_treeModel)
	{
		return;
	}
	mp_treeModel->removeRows(0, mp_treeModel->rowCount());	
	//非常重要，帮助view内嵌窗口指针指向空（否则会崩溃）
	mp_treeModel->clear();
}

int HealthManageUI::getTreeItemLevel(const QStandardItem * item)
{
	if (item == nullptr)
	{
		return -1;
	}

	int count = 0;
	while (item->parent())
	{
		item = item->parent();
		count++;
	}
	return count;
}

void HealthManageUI::clearCheckItemMap()
{
	for (auto it : m_checkItemMap)
	{
		if (it)
		{
			delete it;
			it = nullptr;
		}
	}
	m_checkItemMap.clear();
}

void HealthManageUI::startBootCheck()
{
	for (auto it : m_checkItemMap)
	{
		it->startCheck();
	}
}

CheckItem::CheckItem(unsigned int checkItemID): m_checkItemID(checkItemID)
{

}

QWidget* CheckItem::getWidget()
{
	if (!mp_checkItemUIPtr.data())
	{
		mp_checkItemUIPtr = QSharedPointer<QWidget>(new QWidget());
		QWidget* widget = mp_checkItemUIPtr.data();
		widget->setLayout(new QHBoxLayout());
		CheckItemUI* checkItemUI = new CheckItemUI(m_checkItemID, widget);
		widget->layout()->addWidget(checkItemUI);
	}
	return mp_checkItemUIPtr.data();
}



unsigned int CheckItem::getCheckStatus()
{
	QLayoutItem* it = mp_checkItemUIPtr.data()->layout()->itemAt(0);
	CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
	if (!checkItemUI)
	{
		return -1;
	}
	return checkItemUI->m_checkStatus;
}

void CheckItem::getResult(QList<QPair<QString, QString>>& resList)
{
	resList.clear();
	QLayoutItem* it = mp_checkItemUIPtr.data()->layout()->itemAt(0);
	CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
	if (!checkItemUI)
	{
		return;
	}

	for (int i = 0; i < checkItemUI->m_checkResult.size(); i++)
	{
		resList.append(checkItemUI->m_checkResult[i]);
	}
}

void CheckItem::updateResult(const QList<QPair<QString, QString>>& resList)
{
	QLayoutItem* it = mp_checkItemUIPtr.data()->layout()->itemAt(0);
	CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
	if (!checkItemUI)
	{
		return;
	}

	if (resList.empty())
	{
		checkItemUI->stopCheck();
		return;
	}

	int count = std::min(checkItemUI->m_checkResult.size(), resList.size());
	for (int i = 0; i < count; i++)
	{
		if (checkItemUI->m_checkResult[i].first.compare(resList[i].first) == 0)
		{
			checkItemUI->m_checkResult[i].second = resList[i].second;
		}
	}
	checkItemUI->finishCheck();
}

void CheckItem::startCheck()
{
	QLayoutItem* it = mp_checkItemUIPtr.data()->layout()->itemAt(0);
	CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
	if (!checkItemUI)
	{
		return;
	}
	checkItemUI->startCheck();
}

void CheckItem::stopCheck()
{
	QLayoutItem* it = mp_checkItemUIPtr.data()->layout()->itemAt(0);
	CheckItemUI* checkItemUI = qobject_cast<CheckItemUI *>(it->widget());
	if (!checkItemUI)
	{
		return;
	}
	checkItemUI->stopCheck();
}
