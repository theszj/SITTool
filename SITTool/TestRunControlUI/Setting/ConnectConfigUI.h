#pragma once
#include <QTimer>
#include <QtNetwork/QTcpSocket>
#include <QDomDocument>

#include "ui_ConnectConfigUI.h"
#include "SITToolForward.h"
#include "SITToolTools.h"


/*
	ip 配置界面
*/
class FccConfigUIInfo
{
public:
	QGroupBox * box = nullptr;
	QLabel * cpu1NameLabel = nullptr;
	QLineEdit * cpu1NameLineEdit = nullptr;
	QPushButton * cpu1StateBtn = nullptr;
	QLabel * cpu2NameLabel = nullptr;
	QLineEdit * cpu2NameLineEdit = nullptr;
	QPushButton * cpu2StateBtn = nullptr;
	QLineEdit * fccControlNameLineEdit = nullptr;
};

class ConnectConfigUI : public QDialog {
	Q_OBJECT

public:
	ConnectConfigUI(QWidget * parent = Q_NULLPTR);
	~ConnectConfigUI();

public slots:
	void slotButtonClicked();
	
signals:

private:
	Ui::ConnectConfigUI ui;

	void initUI();
	void initConnects();

	QList<FccConfigUIInfo> m_fccConfigUIInfoList;
	void initFccConfigUIInfoList();
};
