#include "BaseWidgetUI.h"

BaseWidgetUI::BaseWidgetUI(const QString & widgetTitle, QWidget *parent)
	: QWidget(parent)
{
	ui.setupUi(this);
	
	setWidgetTitile(widgetTitle);

	initUI();
	initConnects();
}

BaseWidgetUI::~BaseWidgetUI()
{

}

void BaseWidgetUI::setWidget(QWidget * widget)
{
	mp_widgetLayout->addWidget(widget);
}

void BaseWidgetUI::initUI()
{
	mp_widgetLayout = new QGridLayout;
	mp_widgetLayout->setMargin(0);
	ui.baseWidget->setLayout(mp_widgetLayout);
}


void BaseWidgetUI::initConnects()
{
	
}

void BaseWidgetUI::setWidgetTitile(const QString & widgetTitle /*= nullptr*/)
{
	if (widgetTitle.isEmpty())
	{
		ui.tiltleWidget->hide();
	}
	else
	{
		ui.tiltleWidget->show();
		ui.widgetTitileLabel->setText(widgetTitle);
	}
}

