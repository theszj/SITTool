#include "MainTabUI.h"
#include "../../SITTool.h"

MainTabUI::MainTabUI(QWidget *parent)
	: QWidget(parent)
{
	ui.setupUi(this);
	
	initUI();
	initConnects();
}

MainTabUI::~MainTabUI()
{

}

void MainTabUI::setCurrentTabIndex(int index)
{
	ui.mainTabWidget->setCurrentIndex(index);
}

void MainTabUI::addTabWidget(QWidget * widget, const QString & tabName)
{
	
	if (!m_tabWidgetList.contains(widget))
	{
		ui.mainTabWidget->addTab(widget, tabName);
	}
}

void MainTabUI::initUI()
{
	ui.mainTabWidget->tabBar()->hide();
}

void MainTabUI::initConnects()
{
	
}
