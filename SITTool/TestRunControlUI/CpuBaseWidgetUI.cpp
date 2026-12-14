#include "CpuBaseWidgetUI.h"
#include "SITTool.h"

CpuBaseWidgetUI::CpuBaseWidgetUI(QString &cpuName, QWidget * parent)
	: QDialog(parent), m_cpuName(cpuName)
{
	ui.setupUi(this);
	//this->adjustSize(); // 自动调整大小适应内容
	this->setMinimumSize(400, 254);

	initUI();
	initConnects();
}

CpuBaseWidgetUI::~CpuBaseWidgetUI()
{
	
}

void CpuBaseWidgetUI::structureCpu()
{
	QString elfDirPath = gp_dataManager->m_elfDirMap[m_cpuName];

	QStringList elfNameList;
	QDirIterator it(elfDirPath, QStringList() << "*.elf", QDir::Files);
	while (it.hasNext()) 
	{
		it.next();
		elfNameList.append(it.fileName());
	}

	QString result = "ELFStructure:" + elfNameList.join(",");

	
	
}

void CpuBaseWidgetUI::showStructureResult()
{
	if (gp_dataManager->m_cpuStructureStatusMap[m_cpuName])
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("构型成功"), QString::fromLocal8Bit("%1\n构型成功！").arg(m_cpuName));
	}
	else
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("构型失败").arg(m_cpuName), QString::fromLocal8Bit("%1\n构型失败！").arg(m_cpuName) + m_result);
	}
}

void CpuBaseWidgetUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.structure)
	{
		structureCpu();
		accept();
	}
	else if (button == ui.cancel)
	{
		reject();
	}
}

void CpuBaseWidgetUI::initUI()
{
	initTextBrowser();

	MulticastConfigInfo &info = gp_dataManager->m_configInfo.m_multicastConfigInfo;

	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		if (info.m_portInfoList.at(i).m_cpuName == m_cpuName)
		{
			m_cpuReadPort = QString::number(info.m_portInfoList.value(i).m_multicastPort);
			ui.cpuReadPort->setText(m_cpuReadPort);
			m_cpuWritePort = QString::number(info.m_portInfoList.value(i + 1).m_multicastPort);
			ui.cpuWritePort->setText(m_cpuWritePort);
			m_cpuNum = i / 2;
			break;
		}
	}
}

void CpuBaseWidgetUI::initTextBrowser()
{
	// 创建HTML格式的文本
	QString htmlContent = QString::fromLocal8Bit(
		"<div style='font-family: Arial; font-size: 10pt;'>"
		"<p><span style='font-size: 12pt; font-weight: bold;'>%1构型</span></p>"
		"<p>配置UDP通信的读写端口，并指定相应Elf文件，确认后对该CPU进行构型。</p>"
		"</div>"
	).arg(m_cpuName);

	// 设置文本到QTextBrowser
	ui.mainTitle->setHtml(htmlContent);
}

void CpuBaseWidgetUI::initConnects()
{
	connect(ui.cancel,&QPushButton::clicked,this,&CpuBaseWidgetUI::slotButtonClicked);
	connect(ui.structure, &QPushButton::clicked, this, &CpuBaseWidgetUI::slotButtonClicked);
}

