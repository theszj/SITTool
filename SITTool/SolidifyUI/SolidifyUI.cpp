#include <QFileDialog>
#include <QFileInfo>
#include <QVBoxLayout>
#include <QEventLoop>
#include <QEvent>
#include <QMessageBox>
#include <QMouseEvent>

#include "SolidifyUI.h"
#include "../data/DataManager.h"
#include "../SITTool.h"
#include "../SynchroDebug/CPURunControlManager.h"

SolidifyUI::SolidifyUI(QMap<QString, CPURunControlManager *> &CPURunControlManagerMap,
                       DiscreteOutputManager *discreteOut, QWidget *parent)
	: QDialog(parent)
	, m_CPURunControlManagerMap(CPURunControlManagerMap)
	, mp_discreteOut(discreteOut)
{
	ui.setupUi(this);

	initUI();
	initConnects();

}

SolidifyUI::~SolidifyUI()
{
	for (int i = 0; i < m_solidifyBaseUIList.size(); i++)
	{
		m_solidifyBaseUIList[i]->deleteLater();
		m_solidifyBaseUIList[i] = nullptr;
	}
}

void SolidifyUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.solidifyTabButton)
	{
		/* “固化全部”已搬进配置表（按 CPU→路径/地址逐台执行）。
		   这里把每台的 Tab 与通信管理交给表，表自己负责查询/保存/批量执行。 */
		QMap<QString, SolidifyBaseUI *> tabMap;
		for (int i = 0; i < m_solidifyBaseUIList.size(); ++i)
		{
			SolidifyBaseUI *baseUI = m_solidifyBaseUIList.at(i);
			if (baseUI != NULL)
			{
				tabMap.insert(baseUI->cpuName(), baseUI);
			}
		}

		SolidifyTabUI tabUI(m_CPURunControlManagerMap, tabMap, this);
		tabUI.exec();
	}
	else if (button == ui.cancel)
	{
		reject();		/* 守卫在 reject() 里 */
	}
}

void SolidifyUI::reject()
{
	/* 有台正在固化时不许关：销毁 Tab 会打断停等流程（写使能会落回，但镜像可能半写） */
	for (int i = 0; i < m_solidifyBaseUIList.size(); ++i)
	{
		SolidifyBaseUI *tab = m_solidifyBaseUIList.at(i);
		if (tab != NULL && tab->isBusy())
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("退出"),
				QString::fromLocal8Bit("有 CPU 正在固化，请等它结束，或先点该台的「停止」。"));
			return;
		}
	}
	QDialog::reject();
}

void SolidifyUI::initUI()
{
	initSolidifyBaseUI();
}

void SolidifyUI::initConnects()
{
	connect(ui.solidifyTabButton,&QPushButton::clicked,this,&SolidifyUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &SolidifyUI::slotButtonClicked);
}

void SolidifyUI::initSolidifyBaseUI()
{
	for (auto cpuItem = m_CPURunControlManagerMap.begin(); cpuItem != m_CPURunControlManagerMap.end(); ++cpuItem)
	{
		QString cpuName = cpuItem.key();

		/* S13（F-42）：固化走 0x09 以太网命令，BFCC 无以太网 -> 不给它建 Tab。
		   不建也不会崩（CPURunControlManager::dataBus/lastPktSeq 都有空指针保护），
		   但留着每片要白等 1 s 超时，是明确的坏入口。 */
		MulticastPortInfo portInfo;
		if (gp_dataManager->getCpuInfo(cpuName, portInfo) && !portInfo.m_ethernetEnabled)
		{
			Log::info(QString::fromLocal8Bit("[固化] %1 无以太网通道，不提供固化入口").arg(cpuName));
			continue;
		}

		SolidifyBaseUI *baseUI = new SolidifyBaseUI(cpuName, gp_dataManager->m_binDirMap[cpuName],
		                                            cpuItem.value(), mp_discreteOut);
		m_solidifyBaseUIList.append(baseUI);
		ui.tabWidget->addTab(baseUI, cpuName);
	}
}
