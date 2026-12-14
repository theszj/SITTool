#pragma once 

#include <QDialog>
#include <QFileDialog>
#include <QList>
#include <QListView>

#include "ui_SaveInfoUI.h"

/*
	信息保存界面
		保存测试相关XML文件
*/
class SaveInfoUI : public QDialog
{
	Q_OBJECT

public:
	SaveInfoUI(QString filePath = "", QString fileName = "", QWidget *parent = 0);
	~SaveInfoUI();
	
	QString m_fileName;		//保存文件名称
	QString m_savePathInfo;	//保存XMl文件路径


public slots:
	void slotButtonClicked();

private:
	Ui::SaveInfoUI ui;

	void initUI();
	void initConnects();
};

