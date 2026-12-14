#include <QAbstractItemView>
#include <QBrush>
#include <QColor>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QMessageBox>
#include <QTableWidgetItem>
#include <QTimer>

#include "SolidifyTabUI.h"
#include "SolidifyBaseUI.h"
#include "../data/ConfigInfo.h"
#include "../data/DataManager.h"
#include "../SynchroDebug/CPURunControlManager.h"
#include "../SITTool.h"
#include "TestRunControlUI/TestRunConfigInfo.h"

namespace
{

enum { kColCpu = 0, kColPath = 1, kColAddr = 2, kColCapacity = 3 };

QString hexAddrText(quint32 v)
{
	return QString::fromLatin1("0x")
		 + QString::number(v, 16).rightJustified(8, QLatin1Char('0')).toUpper();
}

/* "0x00100000" / "100000" → 数值；非法返回 0（地址 0 本来也不合法） */
quint32 parseAddrText(const QString &text)
{
	QString t = text.trimmed();
	t.remove(QString::fromLocal8Bit("0x"), Qt::CaseInsensitive);
	t.remove(QLatin1Char(' '));
	bool ok = false;
	const quint32 v = t.toUInt(&ok, 16);
	return ok ? v : 0;
}

bool hasText(const QString &text)
{
	return !text.trimmed().isEmpty();
}

} /* namespace */

SolidifyTabUI::SolidifyTabUI(const QMap<QString, CPURunControlManager *> &managers,
							 const QMap<QString, SolidifyBaseUI *> &tabs,
							 QWidget *parent)
	: QDialog(parent)
	, m_managers(managers)
	, m_tabs(tabs)
	, m_runIndex(-1)
	, m_running(false)
	, m_okCount(0)
	, m_querying(false)
	, mp_queryTimer(NULL)
	, m_queryAnswered(0)
{
	ui.setupUi(this);

	initUI();
	initConnects();
	initRows();
	loadPresets();
}

SolidifyTabUI::~SolidifyTabUI()
{
}

void SolidifyTabUI::reject()
{
	if (m_running || m_querying)
	{
		/* 不弹模态框：固化过程中上层有停等事件循环，再开一层模态容易搅乱回执处理 */
		Log::warn(QString::fromLocal8Bit("[一键固化] 正在执行，忽略关闭请求"));
		return;
	}
	QDialog::reject();
}

void SolidifyTabUI::initUI()
{
	ui.tableWidget->setColumnCount(4);
	ui.tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
	ui.tableWidget->setSelectionMode(QAbstractItemView::SingleSelection);
	ui.tableWidget->setEditTriggers(QAbstractItemView::DoubleClicked
									| QAbstractItemView::SelectedClicked
									| QAbstractItemView::EditKeyPressed);

	QHeaderView *header = ui.tableWidget->horizontalHeader();
	header->setSectionResizeMode(kColCpu, QHeaderView::ResizeToContents);
	header->setSectionResizeMode(kColPath, QHeaderView::Stretch);
	header->setSectionResizeMode(kColAddr, QHeaderView::ResizeToContents);
	header->setSectionResizeMode(kColCapacity, QHeaderView::ResizeToContents);
}

void SolidifyTabUI::initConnects()
{
	connect(ui.browseButton, &QPushButton::clicked, this, &SolidifyTabUI::slotButtonClicked);
	connect(ui.spaceAllButton, &QPushButton::clicked, this, &SolidifyTabUI::slotButtonClicked);
	connect(ui.saveButton, &QPushButton::clicked, this, &SolidifyTabUI::slotButtonClicked);
	connect(ui.runAllButton, &QPushButton::clicked, this, &SolidifyTabUI::slotButtonClicked);
	connect(ui.closeButton, &QPushButton::clicked, this, &SolidifyTabUI::slotButtonClicked);

	/* 0x10/0x11 回复：只有"有固化入口"的 CPU 才接 */
	for (QMap<QString, CPURunControlManager *>::const_iterator it = m_managers.constBegin();
		 it != m_managers.constEnd(); ++it)
	{
		if (!m_tabs.contains(it.key()) || it.value() == NULL)
		{
			continue;
		}
		connect(it.value(), &CPURunControlManager::signalSolidifyAddrReply,
				this, &SolidifyTabUI::slotSolidifyAddrReply);
		connect(it.value(), &CPURunControlManager::signalSolidifySpaceReply,
				this, &SolidifyTabUI::slotSolidifySpaceReply);
	}

	/* 每台固化结束 → 推进队列（Queued：避免在对方的调用栈里直接开下一台） */
	for (QMap<QString, SolidifyBaseUI *>::const_iterator it = m_tabs.constBegin();
		 it != m_tabs.constEnd(); ++it)
	{
		if (it.value() == NULL)
		{
			continue;
		}
		connect(it.value(), &SolidifyBaseUI::signalSolidifyFinished,
				this, &SolidifyTabUI::slotTabFinished, Qt::QueuedConnection);
	}
}

void SolidifyTabUI::initRows()
{
	m_cpuOrder = m_tabs.keys();		/* QMap 已按 CPU 名排序 */

	ui.tableWidget->setRowCount(m_cpuOrder.size());
	for (int row = 0; row < m_cpuOrder.size(); ++row)
	{
		QTableWidgetItem *cpuItem = new QTableWidgetItem(m_cpuOrder.at(row));
		cpuItem->setFlags(cpuItem->flags() & ~Qt::ItemIsEditable);
		cpuItem->setTextAlignment(Qt::AlignCenter);
		ui.tableWidget->setItem(row, kColCpu, cpuItem);

		for (int col = kColPath; col <= kColCapacity; ++col)
		{
			QTableWidgetItem *item = new QTableWidgetItem(QString());
			item->setTextAlignment(Qt::AlignCenter);
			ui.tableWidget->setItem(row, col, item);
		}

		/* 容量列只读：由"获取全部空间信息"填 */
		ui.tableWidget->item(row, kColCapacity)->setFlags(
			ui.tableWidget->item(row, kColCapacity)->flags() & ~Qt::ItemIsEditable);
	}
}

void SolidifyTabUI::loadPresets()
{
	int ignored = 0;
	for (QMap<QString, SolidifyPreset>::const_iterator it = gp_dataManager->m_solidifyPresetMap.constBegin();
		 it != gp_dataManager->m_solidifyPresetMap.constEnd(); ++it)
	{
		const int row = rowOfCpu(it.key());
		if (row < 0)
		{
			++ignored;		/* 表里没有这台（无固化入口） */
			continue;
		}
		setCellText(row, kColPath, it.value().binPath);
		setCellText(row, kColAddr, it.value().addrText);
	}

	if (ignored > 0)
	{
		Log::warn(QString::fromLocal8Bit("一键固化配置：%1 条记录对应的 CPU 没有固化入口，已忽略")
			.arg(ignored));
	}
}

int SolidifyTabUI::rowOfCpu(const QString &cpu) const
{
	for (int row = 0; row < ui.tableWidget->rowCount(); ++row)
	{
		if (cellText(row, kColCpu) == cpu)
		{
			return row;
		}
	}
	return -1;
}

QString SolidifyTabUI::cellText(int row, int col) const
{
	QTableWidgetItem *item = ui.tableWidget->item(row, col);
	return (item == NULL) ? QString() : item->text().trimmed();
}

void SolidifyTabUI::setCellText(int row, int col, const QString &text)
{
	if (row < 0 || col < 0)
	{
		return;
	}
	QTableWidgetItem *item = ui.tableWidget->item(row, col);
	if (item == NULL)
	{
		item = new QTableWidgetItem();
		ui.tableWidget->setItem(row, col, item);
	}
	item->setText(text);
}

void SolidifyTabUI::setCellWarn(int row, bool warn)
{
	QTableWidgetItem *item = ui.tableWidget->item(row, kColCapacity);
	if (item == NULL)
	{
		return;
	}
	item->setBackground(warn ? QBrush(QColor(255, 244, 179)) : QBrush());
	item->setToolTip(warn ? QString::fromLocal8Bit("未收到该台的 0x11 回复") : QString());
}

quint32 SolidifyTabUI::capacityOf(const QString &cpu) const
{
	const int row = rowOfCpu(cpu);
	if (row < 0)
	{
		return 0;
	}
	bool ok = false;
	const quint32 kb = cellText(row, kColCapacity).toUInt(&ok);
	return ok ? kb * 1024u : 0;
}

void SolidifyTabUI::setBusy(bool busy)
{
	ui.browseButton->setEnabled(!busy);
	ui.spaceAllButton->setEnabled(!busy);
	ui.saveButton->setEnabled(!busy);
	ui.runAllButton->setEnabled(!busy);
	ui.tableWidget->setEditTriggers(busy ? QAbstractItemView::NoEditTriggers
										 : (QAbstractItemView::DoubleClicked
											| QAbstractItemView::SelectedClicked
											| QAbstractItemView::EditKeyPressed));
}

void SolidifyTabUI::setTabsBatchMode(bool on)
{
	for (QMap<QString, SolidifyBaseUI *>::const_iterator it = m_tabs.constBegin();
		 it != m_tabs.constEnd(); ++it)
	{
		if (it.value() != NULL)
		{
			it.value()->setBatchMode(on);
		}
	}
}

void SolidifyTabUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.browseButton)
	{
		const int row = ui.tableWidget->currentRow();
		if (row < 0)
		{
			QMessageBox::information(this, QString::fromLocal8Bit("浏览"),
				QString::fromLocal8Bit("先在表格里选中一行。"));
			return;
		}

		const QString start = cellText(row, kColPath);
		const QString path = QFileDialog::getOpenFileName(this,
			QString::fromLocal8Bit("选择目标BIN文件"), start, QString::fromLocal8Bit("*.bin"));
		if (path.isEmpty())
		{
			return;
		}
		setCellText(row, kColPath, QDir::toNativeSeparators(path));
	}
	else if (button == ui.saveButton)
	{
		if (savePresets())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("保存"),
				QString::fromLocal8Bit("已保存到 configs/SolidifyTab.txt。"));
		}
	}
	else if (button == ui.spaceAllButton)
	{
		if (m_running || m_querying)
		{
			return;
		}

		m_querying = true;
		m_queryAnswered = 0;
		setBusy(true);
		setTabsBatchMode(true);		/* 否则每台 Tab 都会弹一个 info 框 */

		if (mp_queryTimer == NULL)
		{
			mp_queryTimer = new QTimer(this);
			mp_queryTimer->setSingleShot(true);
			connect(mp_queryTimer, &QTimer::timeout, this, &SolidifyTabUI::slotQueryTimeout);
		}
		mp_queryTimer->start(1500);

		int sent = 0;
		for (int row = 0; row < m_cpuOrder.size(); ++row)
		{
			const QString cpu = m_cpuOrder.at(row);
			CPURunControlManager *manager = m_managers.value(cpu, NULL);
			if (manager == NULL)
			{
				continue;
			}
			manager->sendSystemCmd(CmdAddrQuery, 0, 0, 0, QString());
			manager->sendSystemCmd(CmdSpaceInfo, 0, 0, 0, QString());
			++sent;
		}

		setWindowTitle(QString::fromLocal8Bit("一键固化配置 — 查询空间信息（%1 台）").arg(sent));
		Log::info(QString::fromLocal8Bit("[一键固化] 已向 %1 台发送 0x10/0x11，等待回复").arg(sent));
	}
	else if (button == ui.runAllButton)
	{
		if (m_running)
		{
			return;
		}

		QStringList errors;
		if (!validateAll(errors))
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("执行全部"),
				QString::fromLocal8Bit("先修正这些问题：\n\n") + errors.join(QString::fromLatin1("\n")));
			return;
		}
		if (!savePresets())
		{
			return;
		}

		m_runQueue.clear();
		for (int row = 0; row < m_cpuOrder.size(); ++row)
		{
			if (hasText(cellText(row, kColPath)) && hasText(cellText(row, kColAddr)))
			{
				m_runQueue << cellText(row, kColCpu);
			}
		}
		if (m_runQueue.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("执行全部"),
				QString::fromLocal8Bit("表里没有可执行的 CPU（需要 bin 路径 + 固化地址）。"));
			return;
		}

		m_running = true;
		m_okCount = 0;
		m_failLines.clear();
		m_runIndex = -1;
		setBusy(true);
		setTabsBatchMode(true);

		Log::info(QString::fromLocal8Bit("[一键固化] 开始批量固化：%1 台").arg(m_runQueue.size()));
		startNextInQueue();
	}
	else if (button == ui.closeButton)
	{
		reject();		/* 守卫在 reject() 里：批量/查询期间不许关 */
	}
}

bool SolidifyTabUI::validateAll(QStringList &errors) const
{
	for (int row = 0; row < m_cpuOrder.size(); ++row)
	{
		const QString cpu = cellText(row, kColCpu);
		const QString path = cellText(row, kColPath);
		const QString addr = cellText(row, kColAddr);

		if (path.isEmpty() && addr.isEmpty())
		{
			continue;		/* 空行 = 这台不参与批量 */
		}
		if (path.isEmpty() || addr.isEmpty())
		{
			errors << QString::fromLocal8Bit("%1：bin 路径与固化地址必须同时填").arg(cpu);
			continue;
		}
		if (!m_tabs.contains(cpu))
		{
			errors << QString::fromLocal8Bit("%1：没有固化入口").arg(cpu);
			continue;
		}
		if (!QFileInfo::exists(path))
		{
			errors << QString::fromLocal8Bit("%1：文件不存在 %2").arg(cpu).arg(path);
			continue;
		}
		if (parseAddrText(addr) == 0)
		{
			errors << QString::fromLocal8Bit("%1：固化地址非法（%2）").arg(cpu).arg(addr);
			continue;
		}

		const quint32 capacity = capacityOf(cpu);
		const qint64 size = QFileInfo(path).size();
		if (capacity > 0 && (quint64)size > (quint64)capacity)
		{
			errors << QString::fromLocal8Bit("%1：映像 %2 字节 > 可用空间 %3 字节")
				.arg(cpu).arg(size).arg(capacity);
		}
	}
	return errors.isEmpty();
}

bool SolidifyTabUI::savePresets()
{
	QMap<QString, SolidifyPreset> map;
	for (int row = 0; row < m_cpuOrder.size(); ++row)
	{
		const QString path = cellText(row, kColPath);
		const QString addr = cellText(row, kColAddr);
		if (path.isEmpty() && addr.isEmpty())
		{
			continue;
		}

		SolidifyPreset preset;
		preset.binPath = path;
		preset.addrText = addr;
		map.insert(cellText(row, kColCpu), preset);
	}

	gp_dataManager->m_solidifyPresetMap = map;
	if (!SolidifyTabManager::saveMapToTxt(gp_dataManager->m_solidifyPresetMap))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("保存"),
			QString::fromLocal8Bit("写 configs/SolidifyTab.txt 失败（详见日志）。"));
		return false;
	}

	Log::info(QString::fromLocal8Bit("[一键固化] 已保存 %1 条预设").arg(map.size()));
	return true;
}

void SolidifyTabUI::startNextInQueue()
{
	if (!m_running)
	{
		return;
	}

	++m_runIndex;
	if (m_runIndex >= m_runQueue.size())
	{
		finishBatch();
		return;
	}

	const QString cpu = m_runQueue.at(m_runIndex);
	SolidifyBaseUI *tab = m_tabs.value(cpu, NULL);
	if (tab == NULL)
	{
		m_failLines << QString::fromLocal8Bit("%1：没有固化入口").arg(cpu);
		startNextInQueue();		/* 最多 6 层，直接递归 */
		return;
	}

	const int row = rowOfCpu(cpu);
	tab->applyPreset(cellText(row, kColPath), cellText(row, kColAddr), capacityOf(cpu));
	tab->setBatchMode(true);

	setWindowTitle(QString::fromLocal8Bit("一键固化配置 — 正在固化 %1（%2/%3）")
		.arg(cpu).arg(m_runIndex + 1).arg(m_runQueue.size()));

	tab->startSolidify();
}

void SolidifyTabUI::slotTabFinished(const QString &cpuName, bool ok)
{
	if (!m_running)
	{
		return;
	}
	if (cpuName != m_runQueue.value(m_runIndex))
	{
		return;		/* 不是当前这台（例如用户手动点了别的 Tab） */
	}

	if (ok)
	{
		++m_okCount;
		Log::info(QString::fromLocal8Bit("[一键固化] %1 固化完成").arg(cpuName));
	}
	else
	{
		SolidifyBaseUI *tab = m_tabs.value(cpuName, NULL);
		const QString why = (tab == NULL) ? QString::fromLocal8Bit("未知")
										  : tab->lastError();
		m_failLines << QString::fromLocal8Bit("%1：%2").arg(cpuName).arg(why);
		Log::error(QString::fromLocal8Bit("[一键固化] %1 固化失败：%2").arg(cpuName).arg(why));
	}

	/* 延后一拍再启动下一台：不在对方的回调栈里直接开 */
	QTimer::singleShot(0, this, &SolidifyTabUI::startNextInQueue);
}

void SolidifyTabUI::finishBatch()
{
	m_running = false;
	setBusy(false);
	setTabsBatchMode(false);
	setWindowTitle(QString::fromLocal8Bit("一键固化配置"));

	const QString summary = QString::fromLocal8Bit("成功 %1 台，失败 %2 台。")
		.arg(m_okCount).arg(m_failLines.size());

	if (m_failLines.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("执行全部"), summary);
	}
	else
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("执行全部"),
			summary + QString::fromLocal8Bit("\n\n失败明细：\n") + m_failLines.join(QString::fromLatin1("\n")));
	}

	Log::info(QString::fromLocal8Bit("[一键固化] 批量执行结束：%1").arg(summary));
}

void SolidifyTabUI::slotSolidifyAddrReply(const QString &cpuName, quint32 base)
{
	const int row = rowOfCpu(cpuName);
	if (row < 0 || base == 0)
	{
		return;
	}

	/* 0x10 只补空地址；0x11 到了会覆盖成同源值 */
	if (cellText(row, kColAddr).isEmpty())
	{
		setCellText(row, kColAddr, hexAddrText(base));
	}
}

void SolidifyTabUI::slotSolidifySpaceReply(const QString &cpuName, quint32 base, quint32 capacity)
{
	const int row = rowOfCpu(cpuName);
	if (row < 0 || capacity == 0)
	{
		return;
	}

	setCellText(row, kColAddr, hexAddrText(base));
	setCellText(row, kColCapacity, QString::number(capacity / 1024u));
	setCellWarn(row, false);
	++m_queryAnswered;

	/* 全部回齐就提前收尾（不等 1.5 s） */
	if (m_querying && m_queryAnswered >= m_cpuOrder.size())
	{
		slotQueryTimeout();
	}
}

void SolidifyTabUI::slotQueryTimeout()
{
	if (!m_querying)
	{
		return;
	}
	m_querying = false;

	if (mp_queryTimer != NULL)
	{
		mp_queryTimer->stop();
	}

	int missing = 0;
	for (int row = 0; row < m_cpuOrder.size(); ++row)
	{
		if (cellText(row, kColCapacity).isEmpty())
		{
			setCellWarn(row, true);
			++missing;
		}
	}

	setBusy(false);
	setTabsBatchMode(false);
	setWindowTitle(QString::fromLocal8Bit("一键固化配置"));

	const QString msg = QString::fromLocal8Bit("空间信息：%1 台已回复，%2 台未回复（标黄，可手工填地址）。")
		.arg(m_queryAnswered).arg(missing);
	Log::info(QString::fromLocal8Bit("[一键固化] %1").arg(msg));

	/* 查询是用户主动点的，给一个明确回执；批量执行中不弹（此时不会有查询） */
	if (!m_running)
	{
		if (missing > 0)
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("空间信息"), msg);
		}
		else
		{
			QMessageBox::information(this, QString::fromLocal8Bit("空间信息"), msg);
		}
	}
}
