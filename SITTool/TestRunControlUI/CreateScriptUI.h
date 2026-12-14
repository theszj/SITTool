#pragma once

#include <QDialog>
#include <QStringList>

#include "ui_CreateScriptUI.h"
#include "SITToolForward.h"
#include "TestRunConfigInfo.h"


/*
	测试脚本生成界面：
	测试类选择（读写、延时....）
	测试内容选择（变量名等...）
*/
class CreateScriptUI : public QDialog
{
	Q_OBJECT

public:
	

public:
	CreateScriptUI(const ScriptInfo &scriptInfo, QStringList cpuNameList, QDialog* parent = nullptr);
	~CreateScriptUI();

	
	ScriptInfo m_scriptInfo;	//界面基础信息

public slots:
	void slotButtonClicked();
	void slotQComboBoxTextChanged();

private:
	Ui::CreateScriptUI ui;

	void initUI();
	void initConnect();

	void insterInfoToTestClassComboBox();
	void insterInfoToCpuComboBox(QStringList &cpuNameList);
	void insterInfoToElfComboBox();
	QStringList m_cpuNameList;
};