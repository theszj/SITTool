#pragma once

#include <QDialog>

#include "ui_ElfMCCSetUI.h"
#include "../../Elf/ElfData/ElfDataProc.h"
#include "../../PlotUI/PlotDetailInfo.h"

class QStandardItemModel;
class QEventLoop;

/*
	Elf 多通道比较绘图
		显示全局变量
		修改
		删除
		增加
*/
class ElfMCCSetUI : public QDialog
{
	Q_OBJECT

public:
	ElfMCCSetUI(QWidget *parent = 0);
	~ElfMCCSetUI();

	QList<ElfMCCItem> getElfMCCItemList() { return m_elfMCCItemList; }

	bool isOk() { return m_isOk; }
	virtual bool eventFilter(QObject *watched, QEvent *event);
		
private slots :
	void slotButtonClicked();
	void slotTableButtonClicked();

	void slotCloseButtonClicked();

private:
	Ui::ElfMCCSetUI ui;
		
	void initUI();
	void initConnects();	

	bool m_isOk = false;
	QEventLoop* mp_eventLoop;

	// type: elf, icd
	QString m_type;
	QString m_taskName;
	void initTaskName();

	// 多通道比较绘图
	QList<ElfMCCItem> m_elfMCCItemList;
	void initElfMCCItemList();

	ElfDataProc *mp_elfDataProc = nullptr;
	void initElfDataProc();

	QStandardItemModel *mp_tableModel;
	void initTableView();
	void fillTableModel();
	void appendRowForTable(const ElfMCCItem &mccItem);

	// 0：modify, 1: remove
	void getRowAndTypeWithTableButton(const QPushButton* button, int &row, int &type);	
};
