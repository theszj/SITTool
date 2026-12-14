#include <QElapsedTimer>
#include <iostream>
#include <QStringListModel>
#include "CardControlUI.h"
#include "../StyleTools.h"
#include "Data/DataManager.h"
#include "SITToolTools.h"

CardControlUI::CardControlUI(QWidget* parent)
	: QWidget(parent)
{
	ui.setupUi(this);
	this->setWindowTitle(QString::fromLocal8Bit("任务运行界面"));

	initUI();
	initConnect();
}

CardControlUI::~CardControlUI()
{
	
}

void CardControlUI::initUI()
{
	mp_DODataUI = new DiscreteSignalDataUI();
	ui.tabWidget->addTab(mp_DODataUI, QString::fromLocal8Bit("离散量输出"));

	ui.tabWidget->tabBar()->hide();
}

void CardControlUI::initConnect()
{

}

void CardControlUI::setActionControl(QAction * action, RibbonGroup* group)
{
	RibbonControl* control = group->controlByAction(action);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
}

void CardControlUI::installToolBar(RibbonPage *page)
{
	int groupIndex = 0;

	QString iconName;
	QKeySequence shortcut;
	QString statusTip;
	QString toolTip;

	// 离散卡
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("离散卡"));
		page->insertGroup(groupIndex++, group);

		mp_actionDO = new QAction(QString::fromLocal8Bit("离散量输出"));
		setMenuAction(mp_actionDO, fa::gear);
		group->addAction(mp_actionDO, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionDO, group);
		mp_actionDO->setChecked(false);
		connect(mp_actionDO, &QAction::triggered, this, &CardControlUI::slotActionTriggered);
	}

	// 串口卡
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("串口卡"));
		page->insertGroup(groupIndex++, group);

		mp_actionRS422 = new QAction(QString::fromLocal8Bit("串口卡"));
		setMenuAction(mp_actionRS422, fa::gear);
		group->addAction(mp_actionRS422, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionRS422, group);
		mp_actionRS422->setChecked(false);
		connect(mp_actionRS422, &QAction::triggered, this, &CardControlUI::slotActionTriggered);
	}
}

void CardControlUI::slotActionTriggered()
{

}
