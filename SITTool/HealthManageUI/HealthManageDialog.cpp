#include "HealthManageDialog.h"

HealthManageDialog::HealthManageDialog(QWidget * parent) : QDialog(parent) {
	ui.setupUi(this);
	
	initUI();
	initConnect();
}

HealthManageDialog::~HealthManageDialog() 
{
	


}

QString HealthManageDialog::getCheckItemInfo(unsigned int checkResultID)
{
	/* 只要名字、不要明细的调用方走这里，避免把临时 QList 绑到非 const 引用（S17） */
	QList<QPair<QString, QString>> ignoredDetails;
	return getCheckItemInfo(checkResultID, ignoredDetails);
}

QString HealthManageDialog::getCheckItemInfo(unsigned int checkResultID, QList<QPair<QString, QString>>& result)
{

	QString itemName;
	result.clear();
	switch (checkResultID)
	{
	case 0:
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("电脑名称"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("电脑IP"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("处理器"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("显卡"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("内存"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("操作系统"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("磁盘空间"), ""));
		itemName = getCheckTypeName(CT_SoftWare);
		break;
	case 1:
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("串口卡检测"), ""));
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("离散量卡检测"), ""));
		itemName = getCheckTypeName(CT_Card);
		break;
	case 2:
		result.append(QPair<QString, QString>(QString::fromLocal8Bit("网络连通性"), ""));
		itemName = getCheckTypeName(CT_UDP);
		break;
	default:
		break;
	}
	return itemName;
}

QString HealthManageDialog::getCheckTypeName(CheckType type)
{
	QString name;
	switch (type)
	{
	case CT_SoftWare:
		name = QString::fromLocal8Bit("软件运行环境检查");
		break;
	case CT_Card:
		name = QString::fromLocal8Bit("板卡连通性检查");
		break;
	case CT_UDP:
		name = QString::fromLocal8Bit("网络连通性检查");
		break;
	default:
		break;
	}
	return name;
}

void HealthManageDialog::initUI()
{
	this->setWindowTitle(QString::fromLocal8Bit("配置检查项"));
	mp_tabWidget = new QTabWidget(ui.widget);
	mp_tabWidget->setMovable(true);
	ui.widget->layout()->addWidget(mp_tabWidget);
	
	//添加tab页
	QWidget *pageWidget_1 = new QWidget(mp_tabWidget);
	pageWidget_1->setLayout(new QGridLayout);
	QWidget *pageWidget_2 = new QWidget(mp_tabWidget);
	pageWidget_2->setLayout(new QGridLayout);
	QWidget *pageWidget_3 = new QWidget(mp_tabWidget);
	pageWidget_3->setLayout(new QGridLayout);

	mp_tabWidget->addTab(pageWidget_1, getCheckTypeName(CT_SoftWare));
	mp_tabWidget->addTab(pageWidget_2, getCheckTypeName(CT_Card));
	mp_tabWidget->addTab(pageWidget_3, getCheckTypeName(CT_UDP));
	
	//添加检查项
	{
		
		QCheckBox* box1 = new QCheckBox(getCheckItemInfo(0), pageWidget_1);
		box1->setChecked(true);
		initCheckBoxInfo(CT_SoftWare, 0, box1);
		pageWidget_1->layout()->addWidget(box1);
	}

	{

		QCheckBox* box1 = new QCheckBox(getCheckItemInfo(1), pageWidget_2);
		box1->setChecked(true);
		initCheckBoxInfo(CT_Card, 1, box1);
		pageWidget_2->layout()->addWidget(box1);
	}

	{

		QCheckBox* box1 = new QCheckBox(getCheckItemInfo(2), pageWidget_3);
		box1->setChecked(true);
		initCheckBoxInfo(CT_UDP, 2, box1);
		pageWidget_3->layout()->addWidget(box1);
	}

	//添加弹簧
	QSpacerItem* sparcer_item1 = new QSpacerItem(0, 160, QSizePolicy::Expanding, QSizePolicy::Fixed);
	qobject_cast<QGridLayout*>(pageWidget_1->layout())->addItem(sparcer_item1, pageWidget_1->layout()->count(), 0);

	QSpacerItem* sparcer_item2 = new QSpacerItem(0, 160, QSizePolicy::Expanding, QSizePolicy::Fixed);
	qobject_cast<QGridLayout*>(pageWidget_2->layout())->addItem(sparcer_item2, pageWidget_2->layout()->count(), 0);

	QSpacerItem* sparcer_item3 = new QSpacerItem(0, 160, QSizePolicy::Expanding, QSizePolicy::Fixed);
	qobject_cast<QGridLayout*>(pageWidget_3->layout())->addItem(sparcer_item3, pageWidget_3->layout()->count(), 0);

}

void HealthManageDialog::initConnect()
{
	connect(ui.okButton, &QPushButton::clicked, this, &HealthManageDialog::slotButtonClicked);
	connect(ui.cancelButton, &QPushButton::clicked, this, &HealthManageDialog::slotButtonClicked);
}

void HealthManageDialog::initCheckBoxInfo(CheckType type, unsigned int checkItemID, QCheckBox * box)
{
	box->setProperty("CheckItemID", checkItemID);
	m_checkBoxMap[type].append(box);
	m_checkInfoMap[checkItemID] = box;
}

void HealthManageDialog::updateAllCheckStatus()
{
	for (auto it : m_checkInfoMap)
	{
		it->setChecked(false);
	}

	for (int i = 0; i < m_checkInfoVec.size(); i++)
	{
		int checkItemID = m_checkInfoVec[i];
		m_checkInfoMap[checkItemID]->setChecked(true);

	}
}

void HealthManageDialog::updateCheckInfo()
{
	m_checkInfoVec.clear();
	
	for (auto it : m_checkInfoMap)
	{
		if (it->isChecked())
		{
			int checkItemID = it->property("CheckItemID").toInt();
			m_checkInfoVec.append(checkItemID);
		}
	}
	

}


void HealthManageDialog::getCurrentCheckConfig(QMap<unsigned int, QVector<unsigned int>>& checkConfig)
{
	checkConfig.clear();
	for (auto it = m_checkBoxMap.begin(); it != m_checkBoxMap.end(); it++)
	{
		const QList<QCheckBox*>& checkBoxList = it.value();
		for (int i = 0; i < checkBoxList.size(); i++)
		{
			if (checkBoxList[i]->isChecked())
			{
				int checkItemID = checkBoxList[i]->property("CheckItemID").toInt();
				checkConfig[it.key()].append(checkItemID);
			}
		}
	}

}

void HealthManageDialog::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.okButton)
	{
		updateCheckInfo();
		accept();
	}
	else if (button == ui.cancelButton)
	{
		updateAllCheckStatus();
		reject();
	}

}