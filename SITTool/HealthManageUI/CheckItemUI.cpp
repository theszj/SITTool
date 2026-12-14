#include <QSize>
#include <QSpacerItem>
#include <QEvent>
#include "CheckItemUI.h"

CheckItemUI::CheckItemUI(unsigned int checkItemID, QWidget* parent) : m_checkItemID(checkItemID), QWidget(parent)
{
	ui.setupUi(this);
	m_checkItemName = HealthManageDialog::getCheckItemInfo(m_checkItemID, m_checkResult);
	initUI();
	initConnect();
}

CheckItemUI::~CheckItemUI() 
{
	if (mp_movie)
	{
		mp_movie->stop();
		mp_movie->deleteLater();
		mp_movie = nullptr;
	}
}


void CheckItemUI::initUI()
{
	this->setFixedHeight(60);
	this->setAttribute(Qt::WA_StyledBackground);
	this->setStyleSheet("QWidget#centerWidget{border-top:1px solid lightgray;}");
	ui.statusLabel->setAlignment(Qt::AlignCenter);

	ui.centerWidget->setFixedHeight(50);
	this->layout()->setContentsMargins(10,0,10,0);
	ui.statusLabel->setFixedSize(40,40);
	ui.checkNameLabel->setFixedSize(this->width()/ 4,30);
	ui.resultButton->setFixedSize(this->width() / 8, 30);
	this->setLayoutDirection(Qt::LeftToRight);

	ui.checkNameLabel->setText(m_checkItemName);
	m_pix.load(":/Resources/staticCheck.png");
	int width = ui.statusLabel->width();
	int height = ui.statusLabel->height();
	m_pix = m_pix.scaled(width / 2, height / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	ui.statusLabel->setPixmap(m_pix);

	QString text = QString::fromLocal8Bit("%1的检查详情").arg(m_checkItemName);
	m_resDialog.setWindowTitle(text);
	m_resDialog.setLayout(new QGridLayout());
	m_resDialog.resize(400, 300);

	for (int i = 0; i < m_checkResult.size(); i++)
	{
		QString info = QString::fromLocal8Bit("%1:%2").arg(m_checkResult[i].first).arg(m_checkResult[i].second);
		QLabel* label = new QLabel(info, (QWidget*)&m_resDialog);
		label->setStyleSheet("QLabel{font: normal normal 15px \"Microsoft YaHei\";}");
		m_resDialog.layout()->addWidget(label);
	}
	QSpacerItem* sparcer_item = new QSpacerItem(0, 160, QSizePolicy::Expanding, QSizePolicy::Fixed);
	qobject_cast<QGridLayout*>(m_resDialog.layout())->addItem(sparcer_item, m_resDialog.layout()->count(),0);
}

void CheckItemUI::initConnect()
{
	connect(ui.checkButton, &QPushButton::clicked, this, &CheckItemUI::slotButtonClicked);
	connect(ui.resultButton, &QPushButton::clicked, this, &CheckItemUI::slotButtonClicked);
	connect(ui.skipButton, &QPushButton::clicked, this, &CheckItemUI::slotButtonClicked);
	connect(ui.inspectCheckBox, &QCheckBox::stateChanged, this, &CheckItemUI::slotStateChanged);
	connect(&m_checkTimer, &QTimer::timeout, this, &CheckItemUI::slotCheckTimeout);

}

void CheckItemUI::updateResult()
{

	int count = std::min(m_resDialog.layout()->count(), m_checkResult.size());
	for (int i = 0; i < count; i++)
	{
		QString info = QString::fromLocal8Bit("%1:%2").arg(m_checkResult[i].first).arg(m_checkResult[i].second);
		QLayoutItem *it = m_resDialog.layout()->itemAt(i);
		QLabel* label = qobject_cast<QLabel*>(it->widget());
		if (label)
		{
			label->setText(info);
		}
	}

}

void CheckItemUI::startCheck()
{
	if (!mp_movie)
	{
		mp_movie = new  QMovie(":/Resources/statusImg.gif");
		int width = ui.statusLabel->width();
		int height = ui.statusLabel->height();
		mp_movie->setScaledSize(QSize(width * 2 / 3, height * 2 / 3));
		ui.statusLabel->setMovie(mp_movie);
		mp_movie->start();
	}
	m_checkStatus = CS_Checking;
	emit signalStartCheck(m_checkItemID);
	
}

void CheckItemUI::stopCheck()
{

	if (mp_movie && !m_checkTimer.isActive())
	{
		mp_movie->stop();
		delete mp_movie;
		mp_movie = nullptr;
		
		m_pix.load(":/Resources/staticCheck.png");
		int width = ui.statusLabel->width();
		int height = ui.statusLabel->height();
		m_pix = m_pix.scaled(width / 2, height / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		ui.statusLabel->setPixmap(m_pix);
	}
	m_checkStatus = CS_Static;
}

void CheckItemUI::finishCheck()
{
	if (mp_movie && !m_checkTimer.isActive())
	{
		mp_movie->stop();
		delete mp_movie;
		mp_movie = nullptr;

		m_pix.load(":/Resources/checkFinish.png");
		int width = ui.statusLabel->width();
		int height = ui.statusLabel->height();
		m_pix = m_pix.scaled(width / 2, height / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		ui.statusLabel->setPixmap(m_pix);
	}

	if (m_checkStatus == CS_Checking)
	{
		m_checkStatus = CS_Finish;
		updateResult();
	}
}

void CheckItemUI::slotStateChanged()
{
	if (ui.inspectCheckBox->isChecked())
	{
		ui.checkButton->setEnabled(false);
		ui.skipButton->setEnabled(false);
		if (m_checkStatus == CS_Checking && m_checkTimer.isActive())
		{
			return;
		}
		m_checkTimer.start(m_checkTimeout);
		startCheck();
	}
	else
	{
		ui.checkButton->setEnabled(true);
		ui.skipButton->setEnabled(true);
		if (m_checkTimer.isActive())
		{
			m_checkTimer.stop();
			stopCheck();
		}
		
	}
}


void CheckItemUI::slotButtonClicked()
{
	QPushButton* button = (QPushButton*)(sender());
	if (button == ui.checkButton)
	{
		if (m_checkStatus == CS_Checking)
		{
			return;
		}
		
		startCheck();
	}

	else if (button == ui.resultButton)
	{
		if (m_resDialog.isVisible())
		{
			m_resDialog.hide();
		}
		else
		{
			m_resDialog.show();
		}
	}
	else if (button == ui.skipButton)
	{
		if (m_checkStatus == CS_Checking)
		{
			finishCheck();
		}
	}
}

void CheckItemUI::slotCheckTimeout()
{
	if (m_checkStatus != CS_Checking)
	{
		startCheck();
	}
}

void CheckItemUI::hideEvent(QHideEvent * event)
{
	if (m_resDialog.isVisible())
	{
		m_resDialog.hide();
	}
}
