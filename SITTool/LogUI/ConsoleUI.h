#pragma once

#include <QWidget>
#include <QToolButton>
#include <QIcon>
#include <QAction>
#include <QMenu>
#include <QFrame>

#include "ui_ConsoleUI.h"
#include "../StyleTools.h"
#include "../SITToolTools.h"

/*
	控制台窗口
		用于显示控制台信息。
*/
class ConsoleUI : public QFrame
{
	Q_OBJECT

public:
	ConsoleUI(QWidget *parent = 0);
	~ConsoleUI();
		
	void setTitleName(const QString &text);
	void appendNormalText(const QString &text) { appendText(text, TT_Normal); }
	void appendWarnText(const QString &text) { appendText(text, TT_Warn); }
	void appendErrorText(const QString &text) { appendText(text, TT_Error); }

private slots :
	void slotToolButtoClicked();
	void slotActionTriggered();

	void slotTextContextMenu(const QPoint &pos);

private:
	Ui::ConsoleUI ui;

	void initConnects();	
	void initToolButton();
	void initText();

	// 是否自动换行显示
	bool m_wrapLine;
	void updateWrapLineToolButton();

	enum TextType { TT_Normal, TT_Warn, TT_Error };
	void appendText(const QString &text, TextType type);

	// 右击Action
	QAction *mp_actionClear;
	QAction *mp_actionSelectAll;
	QAction *mp_actionCopy;
	QAction *mp_actionSaveToFile;
	void setActionInfo(QAction *action, fa::icon icon);
	void initActions();
};
