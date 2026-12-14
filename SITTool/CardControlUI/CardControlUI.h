#pragma once

#include <QWidget>

#include "ui_CardControlUI.h"
#include "SITToolForward.h"
#include "Data/DataManager.h"
#include "../SITToolTools.h"
#include "DiscreteSignalDataUI.h"

class CardControlUI : public QWidget
{
	Q_OBJECT

public:


public:
	CardControlUI(QWidget* parent = nullptr);
	~CardControlUI();

	//主类调用生成工具栏
	void installToolBar(RibbonPage *page);

private slots:
	void slotActionTriggered();

signals:


private:
	Ui::CardControlUI ui;

	//主页下所有页面合集
	enum TabWidgetUI
	{
		DOPage, RS422Page,
	};

	DiscreteSignalDataUI * mp_DODataUI = nullptr;

	void initUI();
	void initConnect();

	/*
	工具栏
	*/
	QAction* mp_actionDO;							//离散输出
	QAction* mp_actionRS422;						//串口卡


	void setActionControl(QAction * action, RibbonGroup* group);
};