#pragma once
#include <QWidget>
#include <QMovie>
#include <QDialog>
#include <QTimer>
#include "HealthManageDialog.h"
#include "ui_checkitemUI.h"

class CheckItemUI : public QWidget {
	Q_OBJECT

public:
	enum CheckStatus { CS_Static, CS_Checking, CS_Finish };
	CheckItemUI(unsigned int checkItemID, QWidget * parent = Q_NULLPTR);
	~CheckItemUI();
	unsigned int m_checkItemID = -1;
	QString m_checkItemName;
	CheckStatus m_checkStatus = CS_Static;

	QList<QPair<QString, QString>> m_checkResult;
	
	void startCheck();
	void stopCheck();
	void finishCheck();
signals:
	void signalStartCheck(unsigned int checkItemID);
private slots:
	void slotStateChanged();
	void slotButtonClicked();
	void slotCheckTimeout();
protected:
	void hideEvent(QHideEvent* event);
private:
	Ui::CheckItemUI ui;
	void initUI();
	void initConnect();
	
	QPixmap m_pix;
	QMovie* mp_movie = nullptr;
	QDialog m_resDialog;
	void updateResult();

	//定时检测(5s一次)
	QTimer m_checkTimer;
	int m_checkTimeout = 5000;	
	
};
