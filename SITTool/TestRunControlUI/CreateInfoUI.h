#pragma once 

#include <QDialog>
#include <QFileDialog>
#include <QList>
#include <QListView>

#include "ui_CreateInfoUI.h"
#include "TestRunConfigInfo.h"

/*
	创建测试项目、测试任务、测试脚本的界面
*/
class CreateInfoUI : public QDialog
{
	Q_OBJECT

public:
	CreateInfoUI(QString titleName, QString lableName, QWidget *parent = 0);
	~CreateInfoUI();
	
	QString m_baseName;
	QString m_xmlFullPath;


public slots:
	void slotButtonClicked();
	
private:
	Ui::CreateInfoUI ui;

	void initUI();
	void initConnects();
	QString m_titleName;	//提示信息
	QString m_lableName;	//提示信息
};

