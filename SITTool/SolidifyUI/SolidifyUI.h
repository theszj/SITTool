#pragma once

#include <QDialog>

#include "ui_SolidifyUI.h"
#include "SITToolForward.h"
#include "SolidifyBaseUI.h"
#include "SolidifyTabUI.h"


/*
	软件固化界面
*/

class CPURunControlManager;
class DiscreteOutputManager;
class SolidifyUI : public QDialog
{
	Q_OBJECT

public:
	/* S12：discreteOut 用于固化写使能 DIF_FLASH_WR_EN；可传 nullptr（无板卡环境） */
	SolidifyUI(QMap<QString, CPURunControlManager *> &CPURunControlManagerMap,
	           DiscreteOutputManager *discreteOut = nullptr, QWidget *parent = 0);
	~SolidifyUI();	

public slots:

	void slotButtonClicked();

	/* 关闭（退出按钮 / X / Esc）统一走这里：有台正在固化就拦下 */
	void reject() override;


signals:
	void signalSolidifyAll();

private:
	Ui::SolidifyUI ui;

	void initUI();
	void initConnects();

	QList<SolidifyBaseUI*> m_solidifyBaseUIList;
	void initSolidifyBaseUI();

	QMap<QString, CPURunControlManager *> m_CPURunControlManagerMap;
	DiscreteOutputManager * mp_discreteOut = nullptr;	// S12：写使能来源（可空）
};
