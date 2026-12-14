#pragma once

#include <QDialog>
#include <QHash>
#include <QMap>
#include <QStringList>

#include "ui_SolidifyTabUI.h"
#include "SITToolForward.h"

class QTimer;
class CPURunControlManager;
class SolidifyBaseUI;

/*
	一键固化配置（v2）

	一行一台 CPU：CPU（只读） | bin 路径 | 固化地址(0x) | 容量(KB，只读)

	  · 获取全部空间信息：对每台发 0x10/0x11（文本草案 v0），回一台填一行；
	    1.5 s 内没回的标黄，不阻塞其它台
	  · 保存：写 configs/SolidifyTab.txt，格式 "CPU>>路径>>地址"
	  · 执行全部：校验 → 自动保存 → **逐台串行**固化（靠 signalSolidifyFinished 推进）

	“固化全部”从固化映像窗口搬到这里：执行入口与配置入口在同一处。
	批量期间所有 Tab 进入 batch 模式（失败不弹模态框），结束后恢复。
*/
class SolidifyTabUI : public QDialog
{
	Q_OBJECT

public:
	SolidifyTabUI(const QMap<QString, CPURunControlManager *> &managers,
				  const QMap<QString, SolidifyBaseUI *> &tabs,
				  QWidget *parent = 0);
	~SolidifyTabUI();

public slots:
	void slotButtonClicked();

	/* 批量/查询期间禁止关闭（X、Esc 都走这里）；否则 Tab 会停在 batch 模式 */
	void reject() override;

	/* 单台结束（成功/失败各一次）→ 推进队列 */
	void slotTabFinished(const QString &cpuName, bool ok);
	/* 0x10/0x11 回复 → 回填该行 */
	void slotSolidifyAddrReply(const QString &cpuName, quint32 base);
	void slotSolidifySpaceReply(const QString &cpuName, quint32 base, quint32 capacity);
	/* 获取全部空间信息：1.5 s 到点 */
	void slotQueryTimeout();

private:
	Ui::SolidifyTabUI ui;

	void initUI();
	void initConnects();
	void initRows();			/* 固定 6 行：只列有固化 Tab 的 CPU */
	void loadPresets();
	bool savePresets();

	int rowOfCpu(const QString &cpu) const;
	QString cellText(int row, int col) const;
	void setCellText(int row, int col, const QString &text);
	void setCellWarn(int row, bool warn);

	/* 批量执行 */
	bool validateAll(QStringList &errors) const;
	void startNextInQueue();
	void finishBatch();

	/* 忙碌：禁用动作按钮（关闭保留） */
	void setBusy(bool busy);
	void setTabsBatchMode(bool on);
	quint32 capacityOf(const QString &cpu) const;

private:
	QMap<QString, CPURunControlManager *> m_managers;
	QMap<QString, SolidifyBaseUI *> m_tabs;
	QStringList m_cpuOrder;				/* 表格行顺序（CPU 全名） */

	QStringList m_runQueue;
	int m_runIndex;
	bool m_running;
	int m_okCount;
	QStringList m_failLines;

	bool m_querying;
	QTimer *mp_queryTimer;
	int m_queryAnswered;
};
