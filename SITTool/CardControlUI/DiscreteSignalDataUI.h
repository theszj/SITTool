#pragma once
#include <QFrame>
#include <QFileDialog>

#include "ui_DiscreteSignalDataUI.h"
#include "./SITToolTools.h"
#include "data/DataManager.h"
#include "DiscreteMagnitudeUI.h"

QTXLSX_USE_NAMESPACE
/*
	离散信号数据管理
*/

#define CHANNAL 32

class BaseWidgetUI;
class DiscreteSignalDataUI : public QFrame {
	Q_OBJECT

public:
	DiscreteSignalDataUI(QWidget * parent = nullptr);
	~DiscreteSignalDataUI();

public slots:
	void slotButtonClicked();
	void slotGetInputStatus(QList<unsigned char> &channelList);
	void slotStateChanged(unsigned char status);

signals:
	void singalSetOutputState(unsigned char channel, unsigned char status);
	void singalSetAllOutputState(QList<unsigned char> &channelList);
	void signalDiscreteSignalSendData(unsigned char channel, unsigned char status);
	void signalDiscreteSignalWorkerStart(int discreteSignalType);	//discreteSignalType： 0：DO  1：DI
	void signalDiscreteSignalWorkerStop(int discreteSignalType);	//discreteSignalType： 0：DO  1：DI

private:
	Ui::DiscreteSignalDataUI ui;

	void initUI();
	void initConnects();

	BaseWidgetUI * mp_baseWidget = nullptr;
	
	// 离散量
	QList<DiscreteMagnitudeUI*> mp_discreteUIList;	// 每路离散量
	void setDioScreteMagnitudeInfo();
};