#pragma once 

#include <QDialog>
#include <QFileDialog>
#include <QList>
#include <QListView>
#include <QLabel>
#include <QCheckBox>
#include "ui_OneClickStructure.h"

/*
	管理测试用例测试项界面
*/

class OneClickStructureUI : public QDialog
{
	Q_OBJECT

public:
	OneClickStructureUI(QWidget *parent = 0);
	~OneClickStructureUI();

	void getStructureCpuNameList(QStringList &nameList);

public slots:
	void slotButtonClicked();
	void slotCheckAllBox(bool checked);

private:
	Ui::OneClickStructure ui;

	void initUI();
	void initConnects();
	
	//QList<QLabel *> m_lableList;
	QList<QCheckBox *> m_checkBoxList;
};