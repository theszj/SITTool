#pragma once

#include <QWidget>
#include <QAction>
#include <QStandardItemModel>

#include "ui_LogUI.h"
#include "../SITToolForward.h"
#include "../Data/DataManager.h"


class LogUI : public QWidget
{
	Q_OBJECT
public:
	LogUI(const QString & fccName,const QList<QString> &cpuNameList, QWidget* parent = nullptr);
	~LogUI();
	
	//反馈日志信息 logState:0:NormalText  1:WarnText  2:ErrorText
	void appendLogText(const QString &text, const QString &cpuName, int logState = 0);
	

public slots:
	

private:
	Ui::LogUI ui;

	void initUI();
	void initConnect();

	QString m_fccName;
	QList<QString> m_cpuNameList;
	QMap<QString, ConsoleUI*> m_cpuLogConsoleUIMap;

	void appendNormalText(const QString &text, const QString &cpuName);
	void appendWarnText(const QString &text, const QString &cpuName);
	void appendErrorText(const QString &text, const QString &cpuName);
};