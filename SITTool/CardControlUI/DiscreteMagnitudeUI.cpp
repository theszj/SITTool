#include "DiscreteMagnitudeUI.h"
#include "Lib/Art_DAQ.h"

DiscreteMagnitudeUI::DiscreteMagnitudeUI(QWidget * parent)
	: QFrame(parent) 
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

DiscreteMagnitudeUI::~DiscreteMagnitudeUI() 
{
	
}

void DiscreteMagnitudeUI::setName(const QString &name)
{
	m_name = name; 
	ui.name->setText(name);
}

void DiscreteMagnitudeUI::setStatus(int status)
{
	if (status == 0)
	{
		m_status = status;
		ui.icon->setText(QString("%1").arg(m_status ? 1 : 0));
		ui.icon->setStyleSheet(QString("background-color: %1;border-radius: 15px; border-style: solid;	border-width: 0px;").arg(SwitchOffColor));
		
	}
	else if (status == 1)
	{
		m_status = status;
		ui.icon->setText(QString("%1").arg(m_status ? 1 : 0));
		ui.icon->setStyleSheet(QString("background-color: %1;border-radius: 15px; border-style: solid;	border-width: 0px;").arg(SwitchOnColor));
	}
}

void DiscreteMagnitudeUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.name)
	{
		setStatus(!m_status);
	}
	else if (button == ui.icon)
	{
		setStatus(!m_status);
	}
}


void DiscreteMagnitudeUI::initUI()
{
	
}

void DiscreteMagnitudeUI::initConnects()
{
	connect(ui.name, &QPushButton::clicked, this, &DiscreteMagnitudeUI::slotButtonClicked);
	connect(ui.icon, &QPushButton::clicked, this, &DiscreteMagnitudeUI::slotButtonClicked);

}
