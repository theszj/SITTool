#pragma once
#include <QWidget>
#include "ui_scripteditwidget.h"

#include "TestRunConfigInfo.h"
#include "data/DataManager.h"
#include "elf/ElfData/ElfDataManager.h"
#include "CreateScriptUI.h"


class ScriptEditWidget : public QWidget {
	Q_OBJECT

public slots:
	void slotButtonClicked();
	void slotTableDoubleClicked(const QModelIndex &index);

public:
	ScriptEditWidget(const QString &fileName ,QWidget * parent = Q_NULLPTR);
	~ScriptEditWidget();

	//执行命令
	QList<ScriptInfo> m_scriptInfoList;

	void setTableWidgetResultItem(int index, QTableWidgetItem *resultItem, const QColor color);
	void setWidgetVisible(bool isShow);

private:
	Ui::ScriptEditWidget ui;

	void initUI();
	void initConnets();
	void initTableWidget();

	void updateCpuStructrueList();
	void loadScriptFile(const QString &filePath);

	void saveTableWidgetToXml();

	QStringList m_cpuStructrueList;
};
