#include "LogUI.h"
#include <iostream>
#include <QFile>
#include <QFileDialog>
#include <QIODevice>

#include "../StyleTools.h"
#include "../SITToolTools.h"
#include "../SITToolForward.h"

LogUI::LogUI(const QString & fccName, const QList<QString> &cpuNameList, QWidget* parent)
	: QWidget(parent),m_fccName(fccName),m_cpuNameList(cpuNameList)
{
	ui.setupUi(this);
	this->setWindowTitle(QString::fromLocal8Bit("日志界面"));

	initUI();
	initConnect();

}

LogUI::~LogUI()
{

}

void LogUI::appendLogText(const QString &text, const QString &cpuName, int logState /*= 0*/)
{
	switch (logState)
	{
	case 1:
		appendWarnText(text, cpuName);
		break;
	case 2:
		appendErrorText(text, cpuName);
		break;
	default:
		appendNormalText(text, cpuName);
		break;
	}
}

void LogUI::appendNormalText(const QString &text, const QString &cpuName)
{
	if (m_cpuLogConsoleUIMap.contains(cpuName))
	{
		m_cpuLogConsoleUIMap[cpuName]->appendNormalText(text);
	}
}

void LogUI::appendWarnText(const QString & text, const QString &cpuName)
{
	if (m_cpuLogConsoleUIMap.contains(cpuName))
	{
		m_cpuLogConsoleUIMap[cpuName]->appendWarnText(text);
	}
}

void LogUI::appendErrorText(const QString & text, const QString &cpuName)
{
	if (m_cpuLogConsoleUIMap.contains(cpuName))
	{
		m_cpuLogConsoleUIMap[cpuName]->appendErrorText(text);
	}
}


void LogUI::initUI()
{
	m_cpuLogConsoleUIMap.clear();
	if (m_cpuNameList.isEmpty())
	{
		return;
	}

	if (m_cpuNameList.size() <= 1)
	{
		ui.cpu1LogWidget->setTitleName(m_cpuNameList.at(0));
		ui.cpu2LogWidget->hide();

		m_cpuLogConsoleUIMap.insert(m_cpuNameList.at(0), ui.cpu1LogWidget);
	}
	else
	{
		ui.cpu1LogWidget->setTitleName(m_cpuNameList.at(0));
		ui.cpu2LogWidget->setTitleName(m_cpuNameList.at(1));

		m_cpuLogConsoleUIMap.insert(m_cpuNameList.at(0), ui.cpu1LogWidget);
		m_cpuLogConsoleUIMap.insert(m_cpuNameList.at(1), ui.cpu2LogWidget);
	}
	
}

void LogUI::initConnect()
{
	
}
