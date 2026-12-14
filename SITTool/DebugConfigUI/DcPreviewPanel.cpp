#include "DcPreviewPanel.h"

#include "data/debugconfig/DcPointDerive.h"
#include "data/debugconfig/DebugConfigCompiler.h"
#include "data/debugconfig/DebugConfigCodec.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QTableView>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QHeaderView>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QCheckBox>
#include <QWidgetAction>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <algorithm>

namespace
{
/* 与 DebugConfigUI.cpp 的 kErrorCellColor 同色：地址不可用的格子标红 */
const QColor kPreviewErrorColor(255, 205, 205);

/* 列索引（两种列型各自固定） */
enum SingleCol { S_PP = 0, S_ADDR, S_PRIO, S_DUTY, S_COUNTS, S_HEARTBEAT, S_ADDRSRC, S_COL_COUNT };
enum CrossCol  { C_CPU = 0, C_PP, C_DUTY, C_COUNTS, C_COL_COUNT };

bool usageIsFunctional(const DcPpUsage &u)
{
	return (u.dutyMask != 0) || (u.sampleCount + u.writeCount + u.waveCount) > 0;
}

bool usageAddrBad(const DcPpUsage &u)
{
	return (u.addr == 0u) || (!u.inProfile) || (u.addrSource != DC_ADDR_SRC_VERIFIED);
}
}

DcPreviewPanel::DcPreviewPanel(ColumnProfile profile, QWidget *parent)
	: QWidget(parent)
	, m_profileKind(profile)
	, m_hasPlatform(false)
	, m_filterTouched(false)
	, m_onlyFunctional(true)
	, m_highlightCpu(0)
	, mp_summary(nullptr)
	, mp_table(nullptr)
	, mp_model(nullptr)
	, mp_cpuFilterBtn(nullptr)
	, mp_cpuMenu(nullptr)
	, mp_onlyFunctionalBox(nullptr)
{
	buildUi();
	refresh();
}

DcPreviewPanel::~DcPreviewPanel()
{
}

void DcPreviewPanel::buildUi()
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(8, 6, 8, 6);
	mainLayout->setSpacing(4);

	QHBoxLayout *topLayout = new QHBoxLayout();
	topLayout->setContentsMargins(0, 0, 0, 0);
	topLayout->setSpacing(6);

	if (m_profileKind == PreviewCross)
	{
		/* CPU 多选：默认全选，可勾选一台或多台 */
		mp_cpuFilterBtn = new QToolButton(this);
		mp_cpuFilterBtn->setPopupMode(QToolButton::InstantPopup);
		mp_cpuFilterBtn->setMinimumWidth(74);
		mp_cpuFilterBtn->setText(QString::fromLocal8Bit("CPU"));
		mp_cpuMenu = new QMenu(mp_cpuFilterBtn);
		mp_cpuFilterBtn->setMenu(mp_cpuMenu);
		connect(mp_cpuMenu, &QMenu::aboutToShow, this, &DcPreviewPanel::rebuildCpuMenu);
		topLayout->addWidget(mp_cpuFilterBtn);

		mp_onlyFunctionalBox = new QCheckBox(QString::fromLocal8Bit("仅看有功能点"), this);
		mp_onlyFunctionalBox->setChecked(m_onlyFunctional);
		connect(mp_onlyFunctionalBox, &QCheckBox::toggled, this, &DcPreviewPanel::slotOnlyFunctionalToggled);
		topLayout->addWidget(mp_onlyFunctionalBox);
	}

	mp_summary = new QLabel(this);
	mp_summary->setWordWrap(true);
	mp_summary->setText(QString::fromLocal8Bit("尚未推导"));
	topLayout->addWidget(mp_summary, 1);

	mainLayout->addLayout(topLayout);

	mp_model = new QStandardItemModel(0, (m_profileKind == PreviewCross) ? C_COL_COUNT : S_COL_COUNT, this);
	{
		QStringList headers;
		if (m_profileKind == PreviewCross)
		{
			headers << QString::fromLocal8Bit("CPU编号")
					<< QString::fromLocal8Bit("程序点号")
					<< QString::fromLocal8Bit("功能位")
					<< QString::fromLocal8Bit("采集/写回/注入");
		}
		else
		{
			headers << QString::fromLocal8Bit("程序点号")
					<< QString::fromLocal8Bit("地址")
					<< QString::fromLocal8Bit("优先级")
					<< QString::fromLocal8Bit("功能位")
					<< QString::fromLocal8Bit("采集/写回/注入")
					<< QString::fromLocal8Bit("心跳")
					<< QString::fromLocal8Bit("地址状态");
		}
		mp_model->setHorizontalHeaderLabels(headers);
	}

	mp_table = new QTableView(this);
	mp_table->setModel(mp_model);
	mp_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	mp_table->setSelectionMode(QAbstractItemView::NoSelection);
	mp_table->setAlternatingRowColors(false);
	mp_table->setWordWrap(false);
	mp_table->verticalHeader()->setVisible(false);
	mp_table->verticalHeader()->setDefaultSectionSize(22);

	if (m_profileKind == PreviewCross)
	{
		/* 同步调试页左栏（约 340px）：固定列宽，最后一列吃掉剩余 */
		mp_table->horizontalHeader()->setStretchLastSection(true);
		mp_table->horizontalHeader()->setDefaultSectionSize(88);
		mp_table->setColumnWidth(C_CPU, 70);
		mp_table->setColumnWidth(C_PP, 56);
		mp_table->setColumnWidth(C_DUTY, 66);
	}
	else
	{
		/* 调试配置页底部（整页宽度）：7 列按内容自适应，最后一列吃掉剩余。
		   不再用固定 88px——那样「采集/写回/注入」「地址状态」会被截断。 */
		mp_table->horizontalHeader()->setStretchLastSection(false);
		mp_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
		mp_table->horizontalHeader()->setSectionResizeMode(S_ADDRSRC, QHeaderView::Stretch);
	}

	mainLayout->addWidget(mp_table, 1);
}

void DcPreviewPanel::setProfile(const PlatformProfile &profile)
{
	m_platform = profile;
	m_hasPlatform = true;
	refresh();
}

void DcPreviewPanel::setCpuNames(const QMap<int, QString> &names)
{
	m_cpuNames = names;
	updateCpuFilterButtonText();
}

void DcPreviewPanel::setData(const QMap<int, DebugConfig> &store)
{
	m_store = store;

	/* 首次喂数据时把过滤集合初始化成"全部"，之后尊重用户勾选 */
	if (!m_filterTouched)
	{
		m_cpuFilter.clear();
		for (auto it = m_store.constBegin(); it != m_store.constEnd(); ++it)
		{
			m_cpuFilter.insert(it.key());
		}
	}

	updateCpuFilterButtonText();
	refresh();
}

void DcPreviewPanel::setCpuFilter(const QSet<int> &cpus)
{
	m_cpuFilter = cpus;
	m_filterTouched = true;
	updateCpuFilterButtonText();
	refresh();
}

void DcPreviewPanel::setHighlightCpu(int cpuId)
{
	m_highlightCpu = cpuId;
	refresh();
}

void DcPreviewPanel::setOnlyFunctional(bool on)
{
	m_onlyFunctional = on;
	if (mp_onlyFunctionalBox != nullptr && mp_onlyFunctionalBox->isChecked() != on)
	{
		mp_onlyFunctionalBox->setChecked(on);
	}
	refresh();
}

void DcPreviewPanel::slotOnlyFunctionalToggled(bool on)
{
	m_onlyFunctional = on;
	refresh();
}

void DcPreviewPanel::slotCpuCheckToggled(int cpuId, bool checked)
{
	if (checked)
	{
		m_cpuFilter.insert(cpuId);
	}
	else
	{
		m_cpuFilter.remove(cpuId);
	}
	m_filterTouched = true;
	updateCpuFilterButtonText();
	refresh();
	if (m_filterCb) { m_filterCb(m_cpuFilter); }
}

void DcPreviewPanel::slotSelectAllCpus()
{
	m_cpuFilter.clear();
	for (auto it = m_store.constBegin(); it != m_store.constEnd(); ++it)
	{
		m_cpuFilter.insert(it.key());
	}
	m_filterTouched = true;
	updateCpuFilterButtonText();
	refresh();
	if (m_filterCb) { m_filterCb(m_cpuFilter); }
}

void DcPreviewPanel::slotClearAllCpus()
{
	m_cpuFilter.clear();
	m_filterTouched = true;
	updateCpuFilterButtonText();
	refresh();
	if (m_filterCb) { m_filterCb(m_cpuFilter); }
}

void DcPreviewPanel::rebuildCpuMenu()
{
	if (mp_cpuMenu == nullptr)
	{
		return;
	}

	mp_cpuMenu->clear();

	QAction *actAll = mp_cpuMenu->addAction(QString::fromLocal8Bit("全选"));
	connect(actAll, &QAction::triggered, this, &DcPreviewPanel::slotSelectAllCpus);

	QAction *actNone = mp_cpuMenu->addAction(QString::fromLocal8Bit("全不选"));
	connect(actNone, &QAction::triggered, this, &DcPreviewPanel::slotClearAllCpus);

	mp_cpuMenu->addSeparator();

	QList<int> cpuIds = m_store.keys();
	std::sort(cpuIds.begin(), cpuIds.end());

	for (int i = 0; i < cpuIds.size(); ++i)
	{
		const int cpuId = cpuIds.at(i);

		QWidget *holder = new QWidget(mp_cpuMenu);
		QHBoxLayout *holderLayout = new QHBoxLayout(holder);
		holderLayout->setContentsMargins(10, 2, 10, 2);
		holderLayout->setSpacing(4);

		QCheckBox *box = new QCheckBox(cpuName(cpuId), holder);
		box->setChecked(m_cpuFilter.contains(cpuId));
		holderLayout->addWidget(box);

		QWidgetAction *widgetAction = new QWidgetAction(mp_cpuMenu);
		widgetAction->setDefaultWidget(holder);
		mp_cpuMenu->addAction(widgetAction);

		/* 用 lambda 捕获 cpuId：菜单每弹一次都重建，旧连接随旧控件销毁 */
		connect(box, &QCheckBox::toggled, this, [this, cpuId](bool on) {
			slotCpuCheckToggled(cpuId, on);
		});
	}
}

void DcPreviewPanel::updateCpuFilterButtonText()
{
	if (mp_cpuFilterBtn == nullptr)
	{
		return;
	}

	const int total = m_store.size();
	const int chosen = m_cpuFilter.size();
	mp_cpuFilterBtn->setText(QString::fromLocal8Bit("CPU %1/%2").arg(chosen).arg(total));
}

QString DcPreviewPanel::cpuName(int cpuId) const
{
	if (m_cpuNames.contains(cpuId))
	{
		return m_cpuNames.value(cpuId);
	}
	return QString::fromLocal8Bit("CPU%1").arg(cpuId);
}

void DcPreviewPanel::clearModel()
{
	if (mp_model != nullptr)
	{
		mp_model->removeRows(0, mp_model->rowCount());
	}
}

void DcPreviewPanel::appendRow(int columnCount, const QStringList &texts,
							   bool addrBad, const QString &addrTip, bool boldCpuCell)
{
	QList<QStandardItem *> items;
	for (int c = 0; c < columnCount; ++c)
	{
		QStandardItem *item = new QStandardItem(c < texts.size() ? texts.at(c) : QString());
		item->setEditable(false);
		items << item;
	}

	if (addrBad && !items.isEmpty())
	{
		/* 地址不可用：单 CPU 列型标"地址"与"地址状态"两格；跨 CPU 列型标"程序点号"格 */
		if (m_profileKind == PreviewSingle)
		{
			items[S_ADDR]->setBackground(QBrush(kPreviewErrorColor));
			items[S_ADDRSRC]->setBackground(QBrush(kPreviewErrorColor));
			if (!addrTip.isEmpty())
			{
				items[S_ADDR]->setToolTip(addrTip);
			}
		}
		else
		{
			items[C_PP]->setBackground(QBrush(kPreviewErrorColor));
			if (!addrTip.isEmpty())
			{
				items[C_PP]->setToolTip(addrTip);
			}
		}
	}

	if (boldCpuCell && m_profileKind == PreviewCross && !items.isEmpty())
	{
		QFont font = items[C_CPU]->font();
		font.setBold(true);
		items[C_CPU]->setFont(font);
	}

	mp_model->appendRow(items);
}

QString DcPreviewPanel::buildSingleSummary(const DebugConfig &cfg, int rowCount) const
{
	Q_UNUSED(rowCount);

	SlotPlan plan;
	std::vector<DcError> planErrors;
	planSlots(cfg, plan, planErrors);

	QString summary;
	summary += QString::fromLocal8Bit("程序点 %1 个").arg((int)cfg.points.size());
	const int limit = (int)m_platform.breakpoint.limit;
	summary += (limit > 0)
		? QString::fromLocal8Bit("（硬件断点上限 %1）").arg(limit)
		: QString::fromLocal8Bit("（硬件断点上限未测定，暂不检查）");
	summary += QString::fromLocal8Bit("    采集 %1 条，占 %2 槽 / %3 组")
		.arg((int)cfg.samples.size()).arg((int)plan.slotsOccupied).arg((int)plan.groupCount);

	if (!m_hasPlatform)
	{
		summary += QString::fromLocal8Bit("    平台表未加载：地址一律视为未确认");
		return summary;
	}

	const DcGateResult gate = evaluatePlatformGates(m_platform, cfg);
	if (gate.addrGateBlocked)
	{
		summary += QString::fromLocal8Bit("    地址门禁：%1 个点地址未确认")
			.arg((int)gate.unverifiedPpIds.size());
		if (!gate.notInProfilePpIds.empty())
		{
			summary += QString::fromLocal8Bit("、%1 个点平台表未登记")
				.arg((int)gate.notInProfilePpIds.size());
		}
	}
	else
	{
		summary += QString::fromLocal8Bit("    地址门禁：通过");
	}

	std::vector<PpItem> derivedPoints;
	std::vector<DcError> deriveErrors;
	dcDerivePoints(cfg, m_platform, derivedPoints, deriveErrors);
	if (!deriveErrors.empty())
	{
		summary += QString::fromLocal8Bit("    推导：%1")
			.arg(QString::fromLocal8Bit(dcErrorText(deriveErrors[0].code)));
	}

	return summary;
}

QString DcPreviewPanel::buildCrossSummary(int cpuShown, int rowCount, int functional, int addrBad) const
{
	const int totalCpu = m_store.size();
	const int noConfigCpu = totalCpu - cpuShown;

	QString summary = QString::fromLocal8Bit("显示 %1 台 · 共 %2 行 · 有功能 %3 点")
		.arg(cpuShown).arg(rowCount).arg(functional);
	if (addrBad > 0)
	{
		summary += QString::fromLocal8Bit(" · 地址未确认 %1 点").arg(addrBad);
	}
	if (noConfigCpu > 0)
	{
		summary += QString::fromLocal8Bit(" · %1 台无配置").arg(noConfigCpu);
	}
	if (!m_hasPlatform)
	{
		summary += QString::fromLocal8Bit(" · 平台表未加载");
	}
	if (m_cpuFilter.isEmpty() && m_filterTouched)
	{
		summary = QString::fromLocal8Bit("未选择 CPU（点左上角 CPU 按钮勾选）");
	}
	return summary;
}

void DcPreviewPanel::refresh()
{
	if (mp_model == nullptr || mp_summary == nullptr)
	{
		return;
	}

	clearModel();

	if (m_profileKind == PreviewSingle)
	{
		DebugConfig cfg;
		if (m_store.contains(m_highlightCpu))
		{
			cfg = m_store.value(m_highlightCpu);
		}
		cfg.cpuId = (uint8_t)m_highlightCpu;

		/* 单 CPU 列型与 DebugConfigUI::refreshPreview 同源：先按引用关系反推 points，
		   这样预览显示的就是保存/下发时真正生效的那份配置 */
		std::vector<PpItem> derivedPoints;
		std::vector<DcError> deriveErrors;
		dcDerivePoints(cfg, m_platform, derivedPoints, deriveErrors);
		cfg.points = derivedPoints;

		const std::vector<DcPpUsage> usage = dcCollectPpUsage(cfg, m_platform);

		for (size_t i = 0; i < cfg.points.size(); ++i)
		{
			const PpItem &point = cfg.points[i];

			/* usage 与 points 同为推导结果、同序，按下标取即可；保险起见再按 ppId 找一次 */
			DcPpUsage use;
			for (size_t k = 0; k < usage.size(); ++k)
			{
				if (usage[k].ppId == point.ppId)
				{
					use = usage[k];
					break;
				}
			}

			QStringList texts;
			texts << QString::number((int)point.ppId)
				  << QString::fromStdString(DebugConfigCodec::u32ToHex(point.addr))
				  << QString::number((int)point.prio)
				  << QString::fromLocal8Bit(dcDutyMaskText(point.dutyMask).c_str())
				  << QString::fromLocal8Bit("%1 / %2 / %3")
						.arg(use.sampleCount).arg(use.writeCount).arg(use.waveCount)
				  << (use.fromHeartbeat ? QString::fromLocal8Bit("是") : QString())
				  << QString::fromLocal8Bit(use.inProfile
						? dcAddrSourceText(use.addrSource)
						: "平台表未登记");

			const QString addrTip = QString::fromLocal8Bit("地址 %1 · %2")
				.arg(texts.at(S_ADDR))
				.arg(texts.at(S_ADDRSRC));

			appendRow(S_COL_COUNT, texts, usageAddrBad(use), addrTip, false);
		}

		mp_summary->setText(buildSingleSummary(cfg, mp_model->rowCount()));
		return;
	}

	/* ---- 跨 CPU ---- */
	QList<int> cpuIds = m_store.keys();
	std::sort(cpuIds.begin(), cpuIds.end());

	int cpuShown = 0;
	int functionalTotal = 0;
	int addrBadTotal = 0;

	for (int i = 0; i < cpuIds.size(); ++i)
	{
		const int cpuId = cpuIds.at(i);
		if (!m_cpuFilter.contains(cpuId))
		{
			continue;
		}

		DebugConfig cfg = m_store.value(cpuId);
		cfg.cpuId = (uint8_t)cpuId;

		std::vector<PpItem> derivedPoints;
		std::vector<DcError> deriveErrors;
		dcDerivePoints(cfg, m_platform, derivedPoints, deriveErrors);
		cfg.points = derivedPoints;

		const std::vector<DcPpUsage> usage = dcCollectPpUsage(cfg, m_platform);

		++cpuShown;
		for (size_t k = 0; k < usage.size(); ++k)
		{
			const DcPpUsage &use = usage[k];
			const bool functional = usageIsFunctional(use);
			if (functional)
			{
				++functionalTotal;
			}
			if (usageAddrBad(use))
			{
				++addrBadTotal;
			}

			if (m_onlyFunctional && !functional)
			{
				continue;
			}

			QStringList texts;
			texts << cpuName(cpuId)
				  << QString::number((int)use.ppId)
				  << QString::fromLocal8Bit(dcDutyMaskText(use.dutyMask).c_str())
				  << QString::fromLocal8Bit("%1 / %2 / %3")
						.arg(use.sampleCount).arg(use.writeCount).arg(use.waveCount);

			QString addrTip;
			if (usageAddrBad(use))
			{
				addrTip = QString::fromLocal8Bit("地址未确认：%1")
					.arg(use.inProfile
						? QString::fromLocal8Bit(dcAddrSourceText(use.addrSource))
						: QString::fromLocal8Bit("平台表未登记"));
			}

			appendRow(C_COL_COUNT, texts, usageAddrBad(use), addrTip, (cpuId == m_highlightCpu));
		}
	}

	mp_summary->setText(buildCrossSummary(cpuShown, mp_model->rowCount(),
										  functionalTotal, addrBadTotal));
}
