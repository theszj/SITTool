#pragma once
#include <QFrame>
#include <QDebug>
#include <QVector>
#include <QPushButton>

#include "ui_discretemagnitudeui.h"

/*
	DI 离散量96路输入
	DO 离散量40路输出
*/

const QString SwitchOnColor = QString("#00FF00");
const QString SwitchOffColor = QString("#71CCF9");

class DiscreteMagnitudeUI : public QFrame {
	Q_OBJECT

public:
	DiscreteMagnitudeUI(QWidget * parent = nullptr);
	~DiscreteMagnitudeUI();

	void setName(const QString &name);	//有别名就显示别名，没有显示信号初始名称
	const QString getName() { return ui.name->text(); };
	void setStatus(int status);
	const int getStatus() { return m_status; }

public slots:
	void slotButtonClicked();

signals:
	void singalStateChanged(unsigned char status);

private:
	Ui::DiscreteMagnitudeUI ui;

	void initUI();
	void initConnects();

	QString m_name;
	int m_status;
};
