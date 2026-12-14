#include "CreateScriptUI.h"
#include "../StyleTools.h"
#include "../SITToolTools.h"
#include "../Data/DataManager.h"
#include "PlotUI/graph/variable/GVNameTypeSelectUI.h"



CreateScriptUI::CreateScriptUI(const ScriptInfo &scriptInfo, QStringList cpuNameList, QDialog* parent)
	: QDialog(parent), m_cpuNameList(cpuNameList)
{
	
	ui.setupUi(this);
	this->setWindowTitle(QString::fromLocal8Bit("测试指令界面"));
	initUI();

	ui.cpuComboBox->setCurrentText(scriptInfo.m_cpuName);
	ui.elfComboBox->setCurrentText(scriptInfo.m_elfName);
	ui.varLineEdit->setText(scriptInfo.m_varName);
	ui.parameterLineEdit->setText(scriptInfo.m_parameterInfo);
	ui.typeNameComboBox->setCurrentIndex(scriptInfo.m_cmdType - 1);

	initConnect();
}

CreateScriptUI::~CreateScriptUI()
{

}

void CreateScriptUI::initUI()
{
	insterInfoToTestClassComboBox();
	insterInfoToCpuComboBox(m_cpuNameList);
	insterInfoToElfComboBox();
}

void CreateScriptUI::initConnect()
{
	connect(ui.savePushButton, &QPushButton::clicked, this, &CreateScriptUI::slotButtonClicked);
	connect(ui.cancelPushButton, &QPushButton::clicked, this, &CreateScriptUI::slotButtonClicked);
	connect(ui.select, &QPushButton::clicked, this, &CreateScriptUI::slotButtonClicked);

	connect(ui.typeNameComboBox, &QComboBox::currentTextChanged, this, &CreateScriptUI::slotQComboBoxTextChanged);
	connect(ui.elfComboBox, &QComboBox::currentTextChanged, this, &CreateScriptUI::slotQComboBoxTextChanged);
	connect(ui.cpuComboBox, &QComboBox::currentTextChanged, this, &CreateScriptUI::slotQComboBoxTextChanged);
}

void CreateScriptUI::insterInfoToTestClassComboBox()
{
	// 读取内存/写入内存已停用：变量读写改由调试配置下发与周期回传承担（U13）
	QStringList typeNameList = { QString::fromLocal8Bit("运行"), QString::fromLocal8Bit("停止"),  QString::fromLocal8Bit("复位"), 
		QString::fromLocal8Bit("复位-停止"), QString::fromLocal8Bit("延时") };
	ui.typeNameComboBox->addItems(typeNameList);
}

void CreateScriptUI::insterInfoToCpuComboBox(QStringList &cpuNameList)
{
	if (cpuNameList.size())
	{
		ui.cpuComboBox->addItems(cpuNameList);
	}
	else
	{
		ui.cpuComboBox->addItem(QString::fromLocal8Bit("当前无CPU完成构型"));
		ui.cpuComboBox->setEnabled(false);
		ui.savePushButton->setEnabled(false);
	}
}

void CreateScriptUI::insterInfoToElfComboBox()
{
	ui.elfComboBox->clear();
	
	ElfDataManager *elfDataManager = ElfDataManager::getInstance();
	QStringList elfList;

	// key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
	QString cpuName = ui.cpuComboBox->currentText();
	QHash<QString, ElfDataProc*> &tempMap = elfDataManager->m_elfFileDataProcMap[ui.cpuComboBox->currentText()];

	for (auto it = tempMap.begin(); it != tempMap.end(); it++)
	{
		elfList.append(it.value()->m_elfFileInfo.m_baseInfo.m_fileName);
	}

	ui.elfComboBox->addItems(elfList);
}

void CreateScriptUI::slotButtonClicked()
{
	QPushButton* button = (QPushButton*)sender();
	if (button == ui.savePushButton)
	{
		m_scriptInfo.m_cpuName = ui.cpuComboBox->currentText();
		m_scriptInfo.m_elfName = ui.elfComboBox->currentText();
		m_scriptInfo.m_cmdType = QstringTotypeName(ui.typeNameComboBox->currentText());
		m_scriptInfo.m_varName = ui.varLineEdit->text();
		m_scriptInfo.m_parameterInfo = ui.parameterLineEdit->text();
		accept();
	}
	else if (button == ui.select)
	{
		/*GVNameTypeSelectUI gvNameTypeSelectUI(1, QList<QString>() << "FCC1");
		gvNameTypeSelectUI.exec();
		QStringList list;
		gvNameTypeSelectUI.getSelectVarList(list);
		ui.varLineEdit->setText(list.join(","));*/
	}
	else if (button == ui.cancelPushButton)
	{
		reject();
	}
}

void CreateScriptUI::slotQComboBoxTextChanged()
{
	QComboBox* box = (QComboBox*)sender();

	if (box == ui.typeNameComboBox)
	{
		switch (ui.typeNameComboBox->currentIndex())
		{
		case 0:
			ui.varLineEdit->setEnabled(false);
			ui.parameterLineEdit->setEnabled(false);
			break;
		case 1:
			ui.varLineEdit->setEnabled(false);
			ui.parameterLineEdit->setEnabled(false);
		case 2:
			ui.varLineEdit->setEnabled(false);
			ui.parameterLineEdit->setEnabled(false);
			break;
		case 3:
			ui.varLineEdit->setEnabled(false);
			ui.parameterLineEdit->setEnabled(false);
			break;
		case 4:
			ui.varLineEdit->clear();
			ui.varLineEdit->setEnabled(true);
			ui.parameterLineEdit->setEnabled(true);
			break;
		case 5:
			ui.varLineEdit->clear();
			ui.varLineEdit->setEnabled(true);
			ui.parameterLineEdit->setEnabled(false);
			break;
		case 6:
			ui.varLineEdit->setEnabled(false);
			ui.parameterLineEdit->setEnabled(true);
			break;
		default:
			break;
		}
	}
	else if (box == ui.elfComboBox)
	{
		ui.varLineEdit->clear();
	}
	else if (box == ui.cpuComboBox)
	{
		insterInfoToElfComboBox();
	}
}
