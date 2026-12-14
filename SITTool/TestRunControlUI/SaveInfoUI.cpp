#include "SaveInfoUI.h"
#include "../SITToolTools.h"
#include "../StyleTools.h"

SaveInfoUI::SaveInfoUI(QString filePath, QString fileName, QWidget *parent)
	: QDialog(parent), m_savePathInfo(filePath), m_fileName(fileName)
{
	ui.setupUi(this);

	initUI();
	initConnects();

	QVariantMap options;
	options.insert("color", IconWindowDefaultColor);
	this->setWindowIcon(gp_awesomeFont->icon(fa::fileso, options));

	setWindowTitle(QString::fromLocal8Bit("工作空间启动"));		
}

SaveInfoUI::~SaveInfoUI()
{

}

void SaveInfoUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.browse)
	{
		QString savePath = ui.pathLineEdit->text();
		QString caption = QString::fromLocal8Bit("选择工作空间目录");
		QString path = QFileDialog::getExistingDirectory(nullptr, caption, savePath, QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
		if (!path.isEmpty())
		{
			ui.pathLineEdit->setText(path);
		}
	}
	else if (button == ui.okButton)
	{
		//判断当前路径下是否有该文件夹存在，不存在则创建
		QStringList pathList = m_savePathInfo.split("/");
		QString makePath = QString("%1").arg(ApplicationTools::getDataPath());
		for (int i = 8; i < pathList.size(); ++i)
		{
			if (i != 8)
			{
				QString str = QString("/%1").arg(pathList.at(i));
				makePath.append(str);
			}
			QDir dir(makePath);
			if (!dir.exists())
			{
				dir.mkpath(makePath);
			}
		}
		
		m_savePathInfo = QString::fromLocal8Bit("%1/%2.xml").arg(ui.pathLineEdit->text()).arg(ui.nameLineEdit->text());
		accept();
	}
	else if (button == ui.cancel)
	{
		reject();
	}
}

void SaveInfoUI::initUI()
{
	if (!m_fileName.isEmpty())
	{
		ui.nameLineEdit->setText(m_fileName);
	}
	if (m_savePathInfo.isEmpty())
	{
		m_savePathInfo = QString("%1/%2").arg(ApplicationTools::getDataPath()).arg(QString::fromLocal8Bit("测试用例"));
	}
	ui.pathLineEdit->setText(m_savePathInfo);
}

void SaveInfoUI::initConnects()
{
	connect(ui.browse, &QPushButton::clicked, this, &SaveInfoUI::slotButtonClicked);
	connect(ui.okButton, &QPushButton::clicked, this, &SaveInfoUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &SaveInfoUI::slotButtonClicked);
}