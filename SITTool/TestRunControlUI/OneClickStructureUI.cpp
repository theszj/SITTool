#include "OneClickStructureUI.h"
#include "./SITToolTools.h"
#include "./StyleTools.h"
#include "Elf/ElfFileChoiceUI.h"
#include "Data/DataManager.h"

#include <QMessageBox>
#include <QLineEdit>
#include <QKeyEvent>
#include <algorithm>

OneClickStructureUI::OneClickStructureUI(QWidget *parent)
	: QDialog(parent)
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

OneClickStructureUI::~OneClickStructureUI()
{

}

void OneClickStructureUI::getStructureCpuNameList(QStringList &nameList)
{
	nameList.clear();
	for (int i = 0; i < m_checkBoxList.size(); i++)
	{
		if (m_checkBoxList.at(i)->isChecked())
		{
			nameList.append(m_checkBoxList.at(i)->text());
		}
	}
}

void OneClickStructureUI::slotButtonClicked()
{
	QPushButton * button = (QPushButton *) sender();
	if (button == ui.ok)
	{

		accept();
	}
	else if (button == ui.cancel)
	{

		rejected();
	}
	else if (button == ui.elfConfig)
	{
		/* 注意：ElfFileChoiceUI 现在解析完**不自动关闭**（状态要留在界面上给人看），
		   所以 exec() 的返回值（窗口结果）没有意义 —— 要用 isOk() 判断"这一轮有没有解析成功"。
		   顺带修掉老问题：原来两个分支都走 close()，exec() 永远返回 0，initUI() 从来没被刷过。 */
		ElfFileChoiceUI elfFileChoiceUI;
		elfFileChoiceUI.exec();
		if (elfFileChoiceUI.isOk())
		{
			initUI();
		}
	}
}

void OneClickStructureUI::slotCheckAllBox(bool checked)
{
	for (int i = 0; i < m_checkBoxList.size(); i++)
	{
		m_checkBoxList[i]->setCheckState(checked ? Qt::CheckState::Checked : Qt::CheckState::Unchecked);
	}
}

void OneClickStructureUI::initUI()
{
	// 创建栅格布局
	QGridLayout* gridLayout = new QGridLayout(ui.widget);
	gridLayout->setSpacing(6);

	QCheckBox* checkAllBox = new QCheckBox(QString::fromLocal8Bit("全选"), ui.widget);
	gridLayout->addWidget(checkAllBox, 0, 0);
	QLabel *elfLable = new QLabel(QString::fromLocal8Bit("ELF文件路径"));
	gridLayout->addWidget(elfLable, 0, 1);
	connect(checkAllBox, &QCheckBox::clicked, this, &OneClickStructureUI::slotCheckAllBox);

	for (int i = 0; i < gp_dataManager->m_cpuNameList.size(); ++i) 
	{
		QString cpuName = gp_dataManager->m_cpuNameList[i];
		QCheckBox* checkbox = new QCheckBox(cpuName,ui.widget);
		m_checkBoxList.append(checkbox);

		QLabel *lable = new QLabel(gp_dataManager->m_elfDirMap[cpuName]);
		//m_lableList.append(lable);

		gridLayout->addWidget(checkbox, i + 1, 0);
		gridLayout->addWidget(lable, i + 1, 1);
	}

	ui.widget->setLayout(gridLayout);
}

void OneClickStructureUI::initConnects()
{
	connect(ui.ok, &QPushButton::clicked, this, &OneClickStructureUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &OneClickStructureUI::slotButtonClicked);
	connect(ui.elfConfig, &QPushButton::clicked, this, &OneClickStructureUI::slotButtonClicked);
}
