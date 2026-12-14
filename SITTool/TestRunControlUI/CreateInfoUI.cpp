#include "CreateInfoUI.h"
#include "../SITToolTools.h"
#include "../StyleTools.h"

#include <QMessageBox>

CreateInfoUI::CreateInfoUI(QString titleName, QString lableName, QWidget *parent)
	: QDialog(parent), m_titleName(titleName), m_lableName(lableName)
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

CreateInfoUI::~CreateInfoUI()
{

}

void CreateInfoUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.ok)
	{
		//获取LineEdit信息
		//nameComboBox

		QString nameInfo = ui.nameLineEdit->text();
		if (!nameInfo.isEmpty())
		{
			m_baseName = nameInfo;
			m_xmlFullPath = QString("%1/%2/%3.xml").arg(ApplicationTools::getCurrentAppDir()).arg("Script").arg(nameInfo);
		}
		else
		{
			QString title = QString::fromLocal8Bit("名称不能为空");
			QString message = QString::fromLocal8Bit("名称不能为空。");
			QMessageBox::information(nullptr, title, message);
			return;
		}
		accept();
	}
	else if (button == ui.cancel)
	{
		reject();
	}
}

void CreateInfoUI::initUI()
{
	this->setWindowTitle(m_titleName);
	ui.nameLabel->setText(m_lableName);

	QVariantMap options;
	options.insert("color", IconWindowDefaultColor);
	this->setWindowIcon(gp_awesomeFont->icon(fa::paperplane, options));

	//if (m_titleName.contains(QString::fromLocal8Bit("创建测试项目")))
	//{
	//	ui.nameComboBox->addItem("CC1");
	//	ui.nameComboBox->addItem("CC2");
	//	ui.nameComboBox->addItem("CC3");
	//	ui.nameComboBox->addItem("CC4");
	//}
	//else if(m_titleName.contains(QString::fromLocal8Bit("创建测试脚本")))
	//{
	//	ui.nameComboBox->addItem("CPU1");
	//	ui.nameComboBox->addItem("CPU2");
	//}
}

void CreateInfoUI::initConnects()
{
	connect(ui.ok, &QPushButton::clicked, this, &CreateInfoUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &CreateInfoUI::slotButtonClicked);
}