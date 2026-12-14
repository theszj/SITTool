#pragma once

#include <QDialog>
#include <QHash>
#include <QStringList>

#include "ui_ElfFileChoiceUI.h"
#include "SITToolForward.h"

class QLabel;
class QProgressBar;
class QTableWidget;
class QCloseEvent;
class ElfParseTool;

/*
	Elf创建任务

	S17 增强（用户反馈："解析时界面完全没反应，不知道在不在解析"）：
	  1) 每个 ELF 一行，第二列显示状态：未解析 / 已解析 / 待重建 / 正在解析… / 解析失败 / 已中止；
	  2) 底部一条全局状态 + 进度条（"正在解析 3/16：FCC2CPU1 / CPU2_CL.elf"）；
	  3) 解析途中可以中止（按钮变"中止"、关窗也会先中止），中止的那份**不落盘**，
	     所以关掉再打开看到的就是真实状态（未解析），不会留下半截 XML；
	  4) 解析完成后窗口不自动关闭 —— 状态留在界面上给人看。
*/
class ElfFileChoiceUI : public QDialog
{
	Q_OBJECT

public:
	ElfFileChoiceUI(QWidget *parent = 0);
	~ElfFileChoiceUI();	

	QString getTaskName() { return ""; }// ui.taskName->text().trimmed(); }
	QString getElfFile();
	bool isOk() { return m_isOk; }

	/* 一行的解析状态 */
	enum ElfRowState
	{
		ERSNotParsed = 0,	// 没有解析产物
		ERSParsed,			// 产物是当前规则、且 ELF 没变
		ERSStale,			// 有产物但过期（规则版本旧 / ELF 改过）
		ERSParsing,			// 正在解析
		ERSFailed,			// 解析失败（detail 写原因）
		ERSInterrupted		// 被中止
	};

protected:
	/* 解析途中关窗：先中止、等循环退出，再真正关闭 */
	void closeEvent(QCloseEvent *event) override;
	void reject() override;

private slots:
	void slotButtonClicked();

private:
	Ui::ElfFileChoiceUI ui;

	void initUI();
	void initConnects();
	void updateOkButtonState();

	/* --- S17：状态显示与解析流程 --- */
	void buildStatusRow();											// 底部状态条（标签 + 进度条）
	void refreshAllStatus();										// 全部行按磁盘现状刷新
	void setRowStatus(const QString &cpuName, int row, ElfRowState state, const QString &detail = QString());
	void setGlobalStatus(const QString &text, int done = -1, int total = -1);
	QString elfPathAt(const QString &cpuName, int row) const;		// 行 → ELF 全路径
	int tabIndexOf(const QString &cpuName) const;

	ElfRowState computeRowState(const QString &cpuName, int row, QString *detail) const;
	void startParseAll();											// 「确认」：逐台解析，边解析边刷状态
	void requestAbort();											// 中止当前解析（不立刻关闭）
	void pumpUi();													// 刷一次界面（不处理点击，避免重入）

	bool m_isOk = false;
		
	QString m_lastElfBrowseDir;

	QHash<QString, QLineEdit *> m_cpuLineEditMap;
	QHash<QString, QStringList> m_elfMap;		//key:cpuName value: elfList 
	QHash<QString, QTableWidget *> m_elfTableMap;	//key:cpuName value: 该 tab 的 ELF 表
	QList<QPushButton *> m_browseButtonList;	// 解析期间一并禁用，避免中途改路径把行号搞乱

	QLabel *mp_statusLabel = nullptr;
	QProgressBar *mp_progressBar = nullptr;

	bool m_parsing = false;			// 正在解析
	bool m_abortRequested = false;	// 用户要求中止
	bool m_closeAfterAbort = false;	// 中止结束后要关窗（用户点了 X）
	ElfParseTool *mp_currentParseTool = nullptr;	// 当前这一份的解析器，供中止用
};
