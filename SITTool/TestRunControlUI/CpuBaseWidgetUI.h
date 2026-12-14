#pragma once
#include <QDialog>

#include "ui_CpuBaseWidgetUI.h"
#include "data/DataManager.h"
#include "Elf/ElfData/ElfDataManager.h"

class CpuBaseWidgetUI : public QDialog {
	Q_OBJECT

public:
	CpuBaseWidgetUI(QString &cpuName,QWidget * parent = Q_NULLPTR);
	~CpuBaseWidgetUI();

	void structureCpu();
	QString m_result = QString::fromLocal8Bit("未进行构型操作！");
	void showStructureResult();
	void setStructureResult(QString &result) { m_result = result; };
	//setMenuAction(action, fa::chain, IconGreenColor);
signals:

public slots:
	void slotButtonClicked();


private:
	Ui::CpuBaseWidgetUI ui;

	short m_cpuNum;
	QString m_cpuName;

	void initUI();
	void initTextBrowser();
	void initConnects();

	QString m_cpuReadPort;
	QString m_cpuWritePort;
};
