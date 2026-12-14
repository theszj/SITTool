#pragma once

#include <QtMath>
#include <QFrame>
#include <QHBoxLayout>

#include "ui_BaseWidgetUI.h"
#include "../SITToolTools.h"

/*
	主页
*/
class BaseWidgetUI : public QWidget
{
	Q_OBJECT


public:
	BaseWidgetUI(const QString & widgetTitle = nullptr, QWidget *parent = 0);
	~BaseWidgetUI();

	//设置标题，若为空隐藏tiltleWidget
	void setWidgetTitile(const QString & widgetTitle = nullptr);
	void setWidget(QWidget * widget);
	QGridLayout * getLayout() { return mp_widgetLayout; }

public slots:
	

private:
	Ui::BaseWidgetUI ui;

	QGridLayout * mp_widgetLayout = nullptr;

	void initUI();
	void initConnects();

	
};
