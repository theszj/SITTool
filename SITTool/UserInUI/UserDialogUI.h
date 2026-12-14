#pragma once
#include <QDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include "ui_UserDialogUI.h"
#include "../SITToolForward.h"
#include "../db/DBTools.h"

class UserDialogUI : public QDialog
{
	Q_OBJECT
public:
	explicit UserDialogUI(QWidget *parent = nullptr);
	~UserDialogUI();
	//添加用户信息
	UserEntity m_addUserInfo;

private slots:
	void slotButtonClicked();
private:
	Ui::UserDialogUI ui;
	void initUI();
	void initConnects();
	
	void updateAddUserInfo();
};