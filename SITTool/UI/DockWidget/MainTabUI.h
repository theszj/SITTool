#pragma once

#include <QtMath>
#include <QFrame>
#include <QTabWidget>

#include "ui_MainTabUI.h"
#include "../../SITToolTools.h"
//#include "../Operation/AIOSwitchItemUI.h"

/*
	ึ๗าณ
*/
class MainTabUI : public QWidget
{
	Q_OBJECT


public:
	MainTabUI(QWidget *parent = 0);
	~MainTabUI();

	void setCurrentTabIndex(int index);
	void addTabWidget(QWidget * widget, const QString & tabName);

public slots:
	

private:
	Ui::MainTabUI ui;

	void initUI();
	void initConnects();

	QList<QWidget *> m_tabWidgetList;
};
