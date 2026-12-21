#include "ConnectConfigUI.h"
#include "data/DataManager.h"
#include "SITToolTools.h"
#include <QLineEdit>
#include <QMap>
#include <QPair>

ConnectConfigUI::ConnectConfigUI(QWidget * parent) : QDialog(parent) 
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

ConnectConfigUI::~ConnectConfigUI() 
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.save)
	{
		accept();
	}
	else if (button == ui.cancel)
	{
		reject();
	}

}

void ConnectConfigUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.save)
	{
		MulticastConfigInfo &info = gp_dataManager->m_configInfo.m_multicastConfigInfo;

		//修改内容
		info.m_localIP = ui.localIP->text();
		info.m_multicastIP = ui.multicastIP->text();

		/* U52：按 (FCCName, DataType) 原地更新端口号 —— 不 clear() 原列表，
		   保留隐藏的 BFCC 条目及每台既有 id / ethernet 属性。 */
		QMap<QPair<QString, QString>, int> editedPorts;
		for (int i = 0; i < m_fccConfigUIInfoList.size(); i++)
		{
			FccConfigUIInfo fccUIInfo = m_fccConfigUIInfoList.at(i);

			if (!fccUIInfo.box->isHidden())
			{
				const QString fccName = fccUIInfo.box->title();
				editedPorts.insert(qMakePair(fccName, fccUIInfo.cpu1NameLabel->text()),
					fccUIInfo.cpu1NameLineEdit->text().trimmed().toInt());

				if (!fccUIInfo.cpu2NameLabel->isHidden())
				{
					editedPorts.insert(qMakePair(fccName, fccUIInfo.cpu2NameLabel->text()),
						fccUIInfo.cpu2NameLineEdit->text().trimmed().toInt());
				}
			}
		}

		for (int i = 0; i < info.m_portInfoList.size(); ++i)
		{
			MulticastPortInfo &portInfo = info.m_portInfoList[i];
			const QPair<QString, QString> key = qMakePair(portInfo.m_fccName, portInfo.m_cpuName);
			if (editedPorts.contains(key))
			{
				portInfo.m_multicastPort = editedPorts.take(key);
			}
		}
		for (QMap<QPair<QString, QString>, int>::const_iterator it = editedPorts.constBegin();
			 it != editedPorts.constEnd(); ++it)
		{
			MulticastPortInfo portInfo;
			portInfo.m_fccName = it.key().first;
			portInfo.m_cpuName = it.key().second;
			portInfo.m_multicastPort = it.value();
			info.m_portInfoList << portInfo;
		}

		if (ConfigInfoXMLManager::saveToMulticastInfoXML(gp_dataManager->m_configInfo, QString("%1/%2").arg(ApplicationTools::getConfigPath()).arg(MulticastFileName)))
		{
			QMessageBox::information(this, QString::fromLocal8Bit("成功"), QString::fromLocal8Bit("配置成功，配置完成后请重启软件！"), QMessageBox::Ok);
			accept();
		}
	}
	else if (button == ui.cancel)
	{
		reject();
	}
}

void ConnectConfigUI::initUI()
{
	initFccConfigUIInfoList();

	MulticastConfigInfo &info = gp_dataManager->m_configInfo.m_multicastConfigInfo;

	ui.localIP->setText(info.m_localIP);
	ui.multicastIP->setText(info.m_multicastIP);

	if (info.m_portInfoList.isEmpty())
	{
		return;
	}

	//解析出各FCC信息
	const bool showBfcc = isBfccVisible();
	QList<QString> fccNameList;	//用于定位顺序
	QMap<QString,QList<MulticastPortInfo>> fccMulticastPortInfoMap;		//每个FCC下各CPU通道配置信息
	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		const MulticastPortInfo & portInfo = info.m_portInfoList.at(i);

		if (portInfo.m_fccName.isEmpty())
		{
			continue;
		}
		if (!showBfcc && isBfccName(portInfo.m_fccName))
		{
			continue;
		}

		if (fccMulticastPortInfoMap.contains(portInfo.m_fccName))
		{
			fccMulticastPortInfoMap[portInfo.m_fccName] << portInfo;
		}
		else
		{
			QList<MulticastPortInfo> portList;
			portList << portInfo;
			fccMulticastPortInfoMap.insert(portInfo.m_fccName, portList);
			fccNameList << portInfo.m_fccName;
		}
	}

	//配置界面
	for (int i = 0; i < m_fccConfigUIInfoList.size(); i++)
	{
		FccConfigUIInfo fccUIInfo = m_fccConfigUIInfoList.at(i);

		// 界面分组固定 4 个（FCC1~FCC4），而 fccNameList 的长度取决于配置文件里实际配了几台 FCC，
		// 两者可能不一致（只配 3 台 / 某台被跳过）。必须"先判边界再取值"，否则 QList::at() 越界崩溃。
		if (i < fccNameList.size() && !fccNameList.at(i).isEmpty())
		{
			const QString &fccName = fccNameList.at(i);
			fccUIInfo.box->setTitle(fccName);
			if (fccMulticastPortInfoMap.contains(fccName))
			{
				QList<MulticastPortInfo> portList = fccMulticastPortInfoMap[fccName];

				//只配置一个CPU的情况
				if (portList.size() == 1)
				{
					MulticastPortInfo portInfo = portList[0];
					fccUIInfo.cpu1NameLabel->setText(portInfo.m_cpuName);
					fccUIInfo.cpu1NameLineEdit->setText(QString("%1").arg(portInfo.m_multicastPort));

					fccUIInfo.cpu2NameLabel->hide();
					fccUIInfo.cpu2NameLineEdit->hide();
				}
				else if (portList.size() == 2)
				{
					MulticastPortInfo portInfo = portList[0];
					fccUIInfo.cpu1NameLabel->setText(portInfo.m_cpuName);
					fccUIInfo.cpu1NameLineEdit->setText(QString("%1").arg(portInfo.m_multicastPort));

					portInfo = portList[1];
					fccUIInfo.cpu2NameLabel->setText(portInfo.m_cpuName);
					fccUIInfo.cpu2NameLineEdit->setText(QString("%1").arg(portInfo.m_multicastPort));
				}
				else
				{
					fccUIInfo.box->hide();
				}
			}
		}
		else
		{
			fccUIInfo.box->hide();
		}		
	}
}

void ConnectConfigUI::initConnects()
{
	connect(ui.save,&QPushButton::clicked,this,&ConnectConfigUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &ConnectConfigUI::slotButtonClicked);
}

void ConnectConfigUI::initFccConfigUIInfoList()
{
	m_fccConfigUIInfoList.clear();

	FccConfigUIInfo fcc1Info;
	fcc1Info.box = ui.FCC1GroupBox;
	fcc1Info.cpu1NameLabel = ui.FCC1CPU1PortName;
	fcc1Info.cpu1NameLineEdit = ui.FCC1CPU1Port;
	fcc1Info.cpu2NameLabel = ui.FCC1CPU2PortName;
	fcc1Info.cpu2NameLineEdit = ui.FCC1CPU2Port;

	FccConfigUIInfo fcc2Info;
	fcc2Info.box = ui.FCC2GroupBox;
	fcc2Info.cpu1NameLabel = ui.FCC2CPU1PortName;
	fcc2Info.cpu1NameLineEdit = ui.FCC2CPU1Port;
	fcc2Info.cpu2NameLabel = ui.FCC2CPU2PortName;
	fcc2Info.cpu2NameLineEdit = ui.FCC2CPU2Port;

	FccConfigUIInfo fcc3Info;
	fcc3Info.box = ui.FCC3GroupBox;
	fcc3Info.cpu1NameLabel = ui.FCC3CPU1PortName;
	fcc3Info.cpu1NameLineEdit = ui.FCC3CPU1Port;
	fcc3Info.cpu2NameLabel = ui.FCC3CPU2PortName;
	fcc3Info.cpu2NameLineEdit = ui.FCC3CPU2Port;

	FccConfigUIInfo fcc4Info;
	fcc4Info.box = ui.FCC4GroupBox;
	fcc4Info.cpu1NameLabel = ui.FCC4CPU1PortName;
	fcc4Info.cpu1NameLineEdit = ui.FCC4CPU1Port;
	fcc4Info.cpu2NameLabel = ui.FCC4CPU2PortName;
	fcc4Info.cpu2NameLineEdit = ui.FCC4CPU2Port;

	m_fccConfigUIInfoList << fcc1Info << fcc2Info << fcc3Info << fcc4Info;
}
