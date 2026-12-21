#include "DcSamplePicker.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QHeaderView>
#include <QPushButton>
#include <QTableWidgetItem>
#include <QStringList>
#include <QCheckBox>
#include <QRadioButton>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QStyleOptionButton>
#include <QApplication>
#include <QPainter>
#include <QMouseEvent>
#include <functional>
#include <algorithm>

/* ------------------------------------------------------------------
 * DcCheckHeaderView —— 首列表头里的「复选框 + 选择」
 *
 * 为什么不用 QTableWidget 表头项自带的勾选：QHeaderView 不读
 * Qt::CheckStateRole，也不画 PE_IndicatorCheckBox（它只走 CE_Header），
 * 表头项设了 ItemIsUserCheckable 也只是一个点不动的空位。
 *
 * 为什么是"塞一个真 QCheckBox 进去"而不是重写 paintSection：
 * 本工程用 QtitanRibbon 风格，实测在 paintSection 里用
 * QStyle::PE_IndicatorCheckBox / drawText 画出来的东西不显示（只留下基类背景），
 * 而真控件一定画得出来（同屏的 CPU 勾选框就是证明）。所以：
 *   · 复选框是表头的子控件，只做展示（WA_TransparentForMouseEvents，
 *     点击一律落到表头上，避免"点文字不生效"和 QCheckBox 自己翻状态的时序问题）；
 *   · 三态：全选 / 全不选 / 部分（半选）；
 *   · 点击整段首列表头 = 切换，不交给基类（本表不排序、不需要表头选中态）。
 * 不带 Q_OBJECT：只需重写虚函数 + 一个 std::function 回调。
 * ------------------------------------------------------------------ */
class DcCheckHeaderView : public QHeaderView
{
public:
	explicit DcCheckHeaderView(Qt::Orientation orientation, QWidget *parent = nullptr)
		: QHeaderView(orientation, parent)
	{
		mp_box = new QCheckBox(QString::fromLocal8Bit("选择"), this);
		mp_box->setTristate(true);
		mp_box->setCheckState(Qt::Unchecked);
		mp_box->setFocusPolicy(Qt::NoFocus);
		mp_box->setAttribute(Qt::WA_TransparentForMouseEvents, true);

		connect(this, &QHeaderView::sectionResized, this, [this](int, int, int) {
			relayoutBox();
		});
	}

	void setCheckState(Qt::CheckState state)
	{
		if (m_state == state)
		{
			return;
		}
		m_state = state;
		if (mp_box != nullptr)
		{
			mp_box->setCheckState(state);
		}
	}
	Qt::CheckState checkState() const { return m_state; }

	void setToggleHandler(const std::function<void()> &handler) { m_toggle = handler; }

protected:
	void resizeEvent(QResizeEvent *e) override
	{
		QHeaderView::resizeEvent(e);
		relayoutBox();
	}

	void showEvent(QShowEvent *e) override
	{
		QHeaderView::showEvent(e);
		relayoutBox();
	}

	void mouseReleaseEvent(QMouseEvent *e) override
	{
		if (logicalIndexAt(e->pos()) == 0)
		{
			if (m_toggle)
			{
				m_toggle();
			}
			return;
		}
		QHeaderView::mouseReleaseEvent(e);
	}

private:
	void relayoutBox()
	{
		if (mp_box == nullptr)
		{
			return;
		}

		const int w = sectionSize(0);
		if (w <= 0 || !isVisible())
		{
			mp_box->setVisible(false);
			return;
		}

		// 第 0 段的位置随横向滚动变化，按 viewport 位置摆，别写死坐标
		const int x = sectionViewportPosition(0);
		const int boxH = qMin(22, qMax(16, height() - 4));
		/* 「复选框 + 选择」整体居中：数据行里的勾选框也是居中的（见 DcCenterCheckDelegate），
		   两边同一个视觉轴，不会一个贴左一个居中。 */
		const int boxW = qMax(30, qMin(w - 4, mp_box->sizeHint().width()));
		mp_box->setVisible(true);
		mp_box->setGeometry(x + (w - boxW) / 2, qMax(0, (height() - boxH) / 2), boxW, boxH);
		mp_box->raise();		// 表头自己还有 viewport 子控件，确保复选框压在它上面
	}

private:
	QCheckBox *mp_box = nullptr;
	Qt::CheckState m_state = Qt::Unchecked;
	std::function<void()> m_toggle;
};

/* CPU 勾选框固定 6 台（协议 CPU 号 0~5，与配置读取循环一致） */
static const int kCpuFilterCount = 6;

/* ------------------------------------------------------------------
 * DcCenterCheckDelegate —— 首列只画一个"居中"的复选框
 *
 * 为什么需要：QStyledItemDelegate 画勾选指示器时按 SE_ItemViewItemCheckIndicator
 * 贴单元格左边摆，本表首列只有勾选框、没有文字，看起来就是"框后面拖着一截空白"。
 * 这里把绘制与命中判定都改成居中：
 *   · paint：屏蔽基类的勾选指示器（features 去掉 HasCheckIndicator），
 *     背景仍由 CE_ItemViewItem 画，然后自己在单元格中心画一个 PE_IndicatorItemViewItemCheck；
 *   · editorEvent：只有点在这个居中的小方框里才切换勾选，点其余空白照常选中行。
 * 不带 Q_OBJECT：没有信号槽，只重写两个虚函数。
 * ------------------------------------------------------------------ */
class DcCenterCheckDelegate : public QStyledItemDelegate
{
public:
	explicit DcCenterCheckDelegate(QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
	{
	}

	void paint(QPainter *painter, const QStyleOptionViewItem &option,
			   const QModelIndex &index) const override
	{
		if (index.column() != 0)
		{
			QStyledItemDelegate::paint(painter, option, index);
			return;
		}

		QStyleOptionViewItem opt = option;
		initStyleOption(&opt, index);
		opt.text.clear();
		opt.features &= ~QStyleOptionViewItem::HasCheckIndicator;	// 基类别再画左边那个
		opt.features &= ~QStyleOptionViewItem::HasDecoration;

		const QWidget *widget = opt.widget;
		QStyle *style = widget ? widget->style() : QApplication::style();
		style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

		QStyleOptionButton btn;
		btn.state = QStyle::State_Enabled;
		const int checkState = index.data(Qt::CheckStateRole).toInt();
		if (checkState == Qt::Checked)
		{
			btn.state |= QStyle::State_On;
		}
		else if (checkState == Qt::PartiallyChecked)
		{
			btn.state |= QStyle::State_NoChange;
		}
		else
		{
			btn.state |= QStyle::State_Off;
		}
		btn.rect = checkRect(style, opt.rect, widget);
		style->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &btn, painter, widget);
	}

	bool editorEvent(QEvent *event, QAbstractItemModel *model,
					 const QStyleOptionViewItem &option, const QModelIndex &index) override
	{
		if (index.column() == 0 && event->type() == QEvent::MouseButtonRelease)
		{
			QMouseEvent *me = static_cast<QMouseEvent *>(event);
			const QWidget *widget = option.widget;
			QStyle *style = widget ? widget->style() : QApplication::style();

			if (checkRect(style, option.rect, widget).contains(me->pos()))
			{
				const int cur = index.data(Qt::CheckStateRole).toInt();
				model->setData(index,
					cur == Qt::Checked ? int(Qt::Unchecked) : int(Qt::Checked),
					Qt::CheckStateRole);
				return true;
			}
			return false;		// 点在方框外：不吞事件，照常选中行
		}

		return QStyledItemDelegate::editorEvent(event, model, option, index);
	}

private:
	static QSize indicatorSize(const QStyle *style, const QWidget *widget)
	{
		const int w = style->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, widget);
		const int h = style->pixelMetric(QStyle::PM_IndicatorHeight, nullptr, widget);
		return QSize(qMax(12, w), qMax(12, h));
	}

	/* 单元格中心的小方框（绘制与命中判定共用，保证"看到的就是能点的"） */
	static QRect checkRect(const QStyle *style, const QRect &cell, const QWidget *widget)
	{
		const QSize sz = indicatorSize(style, widget);
		QRect r(0, 0, sz.width(), sz.height());
		r.moveCenter(cell.center());
		return r;
	}
};

QString dcSampleTypeText(quint8 type)
{
	switch (type)
	{
	case SIT_TYPE_U8: return QString::fromLatin1("u8");
	case SIT_TYPE_U16: return QString::fromLatin1("u16");
	case SIT_TYPE_U32: return QString::fromLatin1("u32");
	case SIT_TYPE_I8: return QString::fromLatin1("i8");
	case SIT_TYPE_I16: return QString::fromLatin1("i16");
	case SIT_TYPE_I32: return QString::fromLatin1("i32");
	case SIT_TYPE_F32: return QString::fromLatin1("f32");
	case SIT_TYPE_F64: return QString::fromLatin1("f64");
	case SIT_TYPE_BOOL: return QString::fromLatin1("bool");
	case SIT_TYPE_ARRAY: return QString::fromLatin1("array");
	case SIT_TYPE_STRUCT: return QString::fromLatin1("struct");
	default: return QString::fromLatin1("t%1").arg(int(type));
	}
}

QString DcSamplePicker::preselectKey(const QString &cpuFullName, quint32 addr)
{
	return cpuFullName + QString::fromLatin1("|") + QString::number(addr);
}

void DcSamplePicker::setPreselectedKeys(const QSet<QString> &keys)
{
	m_preselect = keys;

	/* 构造时表格已经建完（行号 == m_all 下标），这里直接补勾；
	   调用点在 exec() 之前，所以用户看到的就是预勾选结果。 */
	m_syncingHeader = true;
	for (int row = 0; row < m_all.size() && row < mp_table->rowCount(); ++row)
	{
		QTableWidgetItem *item = mp_table->item(row, 0);
		if (item == nullptr)
		{
			continue;
		}
		const DcPickedSample &s = m_all.at(row);
		item->setCheckState(m_preselect.contains(preselectKey(s.cpuFullName, s.addr))
			? Qt::Checked : Qt::Unchecked);
	}
	m_syncingHeader = false;

	syncHeaderState();
	updateSummary();
}

DcSamplePicker::DcSamplePicker(const QMap<int, DebugConfig> &store,
							   const QMap<int, QString> &cpuNames,
							   bool showPlotConfig,
							   QWidget *parent)
	: QDialog(parent)
	, m_store(store)
	, m_cpuNames(cpuNames)
	, m_showPlotConfig(showPlotConfig)
{
	// 收集全量候选：按 cpuId 升序、每台按配置里的 samples 顺序
	QList<int> cpuIds = m_store.keys();
	std::sort(cpuIds.begin(), cpuIds.end());

	for (int i = 0; i < cpuIds.size(); ++i)
	{
		const int cpuId = cpuIds.at(i);
		const DebugConfig &cfg = m_store[cpuId];
		const QString cpuFullName = m_cpuNames.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId));

		for (size_t k = 0; k < cfg.samples.size(); ++k)
		{
			const SampleItem &s = cfg.samples[k];
			DcPickedSample picked;
			picked.cpuId = cpuId;
			picked.cpuFullName = cpuFullName;
			// varName 来自 XML（QString::toStdString 是 UTF-8），必须 fromUtf8
			picked.varName = QString::fromUtf8(s.varName.c_str());
			if (picked.varName.isEmpty())
			{
				picked.varName = QString::fromLatin1("0x%1").arg(s.addr, 8, 16, QChar('0'));
			}
			picked.addr = s.addr;
			picked.type = s.type;
			picked.width = s.width;
			picked.ppId = s.ppId;
			m_all.append(picked);
		}
	}

	// CPU 过滤默认全选（0~5）
	for (int id = 0; id < kCpuFilterCount; ++id)
	{
		m_cpuFilter.insert(id);
	}

	buildUi();
	buildTable();
	applyFilter();		// 初始化摘要与表头三态
}

DcSamplePicker::~DcSamplePicker()
{
}

void DcSamplePicker::buildUi()
{
	setWindowTitle(!m_titleOverride.isEmpty()
		? m_titleOverride
		: (m_showPlotConfig
			? QString::fromLocal8Bit("选择变量（来自调试配置的采集参数）")
			: QString::fromLocal8Bit("变量配置（仅限动态分析中已选择的变量）")));
	resize(920, 600);

	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(10, 10, 10, 10);
	mainLayout->setSpacing(8);

	QHBoxLayout *topLayout = new QHBoxLayout();
	topLayout->setSpacing(8);
	topLayout->addWidget(new QLabel(QString::fromLocal8Bit("筛选："), this));
	mp_filter = new QLineEdit(this);
	mp_filter->setPlaceholderText(QString::fromLocal8Bit("按变量名过滤（不区分大小写）"));
	topLayout->addWidget(mp_filter, 1);
	mp_summary = new QLabel(this);
	topLayout->addWidget(mp_summary);
	mainLayout->addLayout(topLayout);

	/* 一键筛选：6 台 CPU 的勾选框，默认全选；取消勾选即隐藏该台的变量 */
	QHBoxLayout *cpuLayout = new QHBoxLayout();
	cpuLayout->setSpacing(12);
	cpuLayout->addWidget(new QLabel(QString::fromLocal8Bit("CPU："), this));
	for (int id = 0; id < kCpuFilterCount; ++id)
	{
		const QString name = m_cpuNames.value(id, QString::fromLatin1("CPU%1").arg(id));
		QCheckBox *box = new QCheckBox(name, this);
		box->setChecked(true);
		box->setToolTip(QString::fromLocal8Bit("取消勾选后不显示 %1 的变量").arg(name));
		m_cpuChecks.append(box);
		cpuLayout->addWidget(box);

		connect(box, &QCheckBox::toggled, this, [this, id](bool on) {
			if (on)
			{
				m_cpuFilter.insert(id);
			}
			else
			{
				m_cpuFilter.remove(id);

				/* 取消整台时把该台已勾的行一并取消：否则行被藏起来、勾还在，
				   确定后仍然会把"看不见的变量"带出去。 */
				m_syncingHeader = true;
				for (int row = 0; row < m_all.size() && row < mp_table->rowCount(); ++row)
				{
					if (m_all.at(row).cpuId != id)
					{
						continue;
					}
					QTableWidgetItem *item = mp_table->item(row, 0);
					if (item != nullptr)
					{
						item->setCheckState(Qt::Unchecked);
					}
				}
				m_syncingHeader = false;
			}
			applyFilter();
		});
	}
	cpuLayout->addStretch();
	mainLayout->addLayout(cpuLayout);

	mp_table = new QTableWidget(this);
	mp_table->setColumnCount(6);

	/* 首列表头换成自绘复选框版本（全选/全不选从底部按钮移到表头） */
	DcCheckHeaderView *header = new DcCheckHeaderView(Qt::Horizontal, mp_table);
	header->setToggleHandler([this]() { slotHeaderToggled(); });
	mp_table->setHorizontalHeader(header);
	mp_checkHeader = header;

	{
		QStringList headers;
		headers << QString()	// 首列文字由表头自绘，避免与指示器重叠
				<< QString::fromLocal8Bit("FCC-CPU")
				<< QString::fromLocal8Bit("变量名")
				<< QString::fromLocal8Bit("类型")
				<< QString::fromLocal8Bit("地址")
				<< QString::fromLocal8Bit("程序点");
		mp_table->setHorizontalHeaderLabels(headers);
	}
	{
		// 首列表头项只用来放 tooltip（文字与复选框都在表头自绘里）
		QTableWidgetItem *first = mp_table->horizontalHeaderItem(0);
		if (first != nullptr)
		{
			first->setToolTip(QString::fromLocal8Bit("点复选框 = 全选/全不选当前筛选结果"));
		}
	}

	mp_table->verticalHeader()->setVisible(false);
	mp_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	mp_table->horizontalHeader()->setStretchLastSection(false);
	/* 首列只放复选框 → 用居中委托，不然指示器贴左边、后面留一截空白 */
	mp_table->setItemDelegateForColumn(0, new DcCenterCheckDelegate(mp_table));
	mp_table->setColumnWidth(0, 78);
	mp_table->setColumnWidth(1, 110);
	mp_table->setColumnWidth(2, 300);
	mp_table->setColumnWidth(3, 70);
	mp_table->setColumnWidth(4, 110);
	mp_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
	mainLayout->addWidget(mp_table, 1);

	/* 空态：一条采集都没配 */
	mp_emptyTip = new QLabel(this);
	mp_emptyTip->setAlignment(Qt::AlignCenter);
	mp_emptyTip->setWordWrap(true);
	mp_emptyTip->setText(QString::fromLocal8Bit(
		"尚未配置采集参数。\n动态分析的数据来自调试配置页的「变量采集」，请先在那里配好并保存。"));
	mp_emptyTip->setVisible(false);
	mainLayout->addWidget(mp_emptyTip, 1);

	mp_btnGotoConfig = new QPushButton(QString::fromLocal8Bit("去调试配置页"), this);
	mp_btnGotoConfig->setMinimumHeight(30);
	mp_btnGotoConfig->setVisible(false);

	QHBoxLayout *btnLayout = new QHBoxLayout();
	btnLayout->setSpacing(8);
	QPushButton *btnOk = new QPushButton(QString::fromLocal8Bit("确定"), this);
	QPushButton *btnCancel = new QPushButton(QString::fromLocal8Bit("取消"), this);
	btnOk->setDefault(true);

	/* 原「全选 / 全不选」按钮的位置改放绘图配置（变量配置入口不建这一块） */
	if (m_showPlotConfig)
	{
		QWidget *plotPanel = new QWidget(this);
		QHBoxLayout *plotLayout = new QHBoxLayout(plotPanel);
		plotLayout->setContentsMargins(0, 0, 0, 0);
		plotLayout->setSpacing(8);

		plotLayout->addWidget(new QLabel(QString::fromLocal8Bit("绘图配置："), plotPanel));

		mp_ggRadio = new QRadioButton(QString::fromLocal8Bit("普通绘图"), plotPanel);
		mp_mccRadio = new QRadioButton(QString::fromLocal8Bit("比较绘图"), plotPanel);
		mp_ggRadio->setChecked(true);
		plotLayout->addWidget(mp_ggRadio);
		plotLayout->addWidget(mp_mccRadio);

		plotLayout->addWidget(new QLabel(QString::fromLocal8Bit("行:"), plotPanel));
		mp_rowSpin = new QSpinBox(plotPanel);
		mp_rowSpin->setRange(1, 4);
		mp_rowSpin->setValue(1);
		mp_rowSpin->setMaximumWidth(60);
		plotLayout->addWidget(mp_rowSpin);

		plotLayout->addWidget(new QLabel(QString::fromLocal8Bit("列:"), plotPanel));
		mp_colSpin = new QSpinBox(plotPanel);
		mp_colSpin->setRange(1, 4);
		mp_colSpin->setValue(1);
		mp_colSpin->setMaximumWidth(60);
		plotLayout->addWidget(mp_colSpin);

		mp_plotNowBox = new QCheckBox(QString::fromLocal8Bit("同时绘图"), plotPanel);
		mp_plotNowBox->setChecked(true);
		mp_plotNowBox->setToolTip(QString::fromLocal8Bit(
			"勾选：点确定后除填动态分析表外，直接在绘图区按上面配置出图"));
		plotLayout->addWidget(mp_plotNowBox);

		btnLayout->addWidget(plotPanel);

		connect(mp_ggRadio, &QRadioButton::toggled, this, [this]() { slotPlotModeChanged(); });
	}

	btnLayout->addWidget(mp_btnGotoConfig);
	btnLayout->addStretch();
	btnLayout->addWidget(btnOk);
	btnLayout->addWidget(btnCancel);
	mainLayout->addLayout(btnLayout);

	connect(mp_filter, &QLineEdit::textChanged, this, [this](const QString &) {
		applyFilter();
	});
	connect(mp_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
		if (item != nullptr && item->column() == 0)
		{
			syncHeaderState();
		}
	});
	connect(btnOk, &QPushButton::clicked, this, [this]() { slotAccept(); });
	connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(mp_btnGotoConfig, &QPushButton::clicked, this, [this]() {
		m_gotoConfig = true;
		accept();
	});

	slotPlotModeChanged();
}

void DcSamplePicker::buildTable()
{
	const int n = m_all.size();
	mp_table->setRowCount(n);

	for (int row = 0; row < n; ++row)
	{
		const DcPickedSample &s = m_all.at(row);

		QTableWidgetItem *check = new QTableWidgetItem();
		check->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
		check->setCheckState(m_preselect.contains(preselectKey(s.cpuFullName, s.addr))
			? Qt::Checked : Qt::Unchecked);
		mp_table->setItem(row, 0, check);

		QTableWidgetItem *cpuItem = new QTableWidgetItem(s.cpuFullName);
		mp_table->setItem(row, 1, cpuItem);

		QTableWidgetItem *nameItem = new QTableWidgetItem(s.varName);
		nameItem->setToolTip(s.varName);
		mp_table->setItem(row, 2, nameItem);

		QTableWidgetItem *typeItem = new QTableWidgetItem(dcSampleTypeText(s.type));
		mp_table->setItem(row, 3, typeItem);

		QTableWidgetItem *addrItem = new QTableWidgetItem(
			QString::fromLatin1("0x%1").arg(s.addr, 8, 16, QChar('0')));
		mp_table->setItem(row, 4, addrItem);

		QTableWidgetItem *ppItem = new QTableWidgetItem(QString::number(int(s.ppId)));
		mp_table->setItem(row, 5, ppItem);
	}

	const bool empty = (n == 0);
	mp_table->setVisible(!empty);
	mp_filter->setEnabled(!empty);
	for (int i = 0; i < m_cpuChecks.size(); ++i)
	{
		m_cpuChecks.at(i)->setEnabled(!empty);
	}
	mp_emptyTip->setVisible(empty);
	mp_btnGotoConfig->setVisible(empty && !m_hideGotoConfig);

	m_visibleCount = n;
	updateSummary();
}

void DcSamplePicker::applyFilter()
{
	const QString key = mp_filter->text().trimmed();
	int visible = 0;
	for (int row = 0; row < mp_table->rowCount(); ++row)
	{
		bool match = true;

		// CPU 勾选（固定 6 台；配置里若出现 0~5 之外的 CPU，属于非常规配置，不做过滤直接显示）
		if (row < m_all.size())
		{
			const int cpuId = m_all.at(row).cpuId;
			if (cpuId >= 0 && cpuId < kCpuFilterCount && !m_cpuFilter.contains(cpuId))
			{
				match = false;
			}
		}

		if (match && !key.isEmpty())
		{
			const QTableWidgetItem *nameItem = mp_table->item(row, 2);
			const QTableWidgetItem *cpuItem = mp_table->item(row, 1);
			match = (nameItem != nullptr && nameItem->text().contains(key, Qt::CaseInsensitive))
				|| (cpuItem != nullptr && cpuItem->text().contains(key, Qt::CaseInsensitive));
		}

		mp_table->setRowHidden(row, !match);
		if (match)
		{
			++visible;
		}
	}

	m_visibleCount = visible;
	updateSummary();
	syncHeaderState();
}

void DcSamplePicker::updateSummary()
{
	if (m_all.isEmpty())
	{
		mp_summary->setText(QString::fromLocal8Bit("0 条采集"));
		return;
	}

	int checked = 0;
	for (int row = 0; row < mp_table->rowCount(); ++row)
	{
		QTableWidgetItem *item = mp_table->item(row, 0);
		if (item != nullptr && item->checkState() == Qt::Checked)
		{
			++checked;
		}
	}

	mp_summary->setText(QString::fromLocal8Bit("共 %1 条，显示 %2 条，已选 %3 条")
		.arg(m_all.size()).arg(m_visibleCount).arg(checked));
}

void DcSamplePicker::syncHeaderState()
{
	if (m_syncingHeader || mp_checkHeader == nullptr)
	{
		return;
	}

	int visible = 0;
	int checked = 0;
	for (int row = 0; row < mp_table->rowCount(); ++row)
	{
		if (mp_table->isRowHidden(row))
		{
			continue;
		}
		++visible;
		QTableWidgetItem *item = mp_table->item(row, 0);
		if (item != nullptr && item->checkState() == Qt::Checked)
		{
			++checked;
		}
	}

	DcCheckHeaderView *header = static_cast<DcCheckHeaderView *>(mp_checkHeader);
	if (visible == 0 || checked == 0)
	{
		header->setCheckState(Qt::Unchecked);
	}
	else if (checked == visible)
	{
		header->setCheckState(Qt::Checked);
	}
	else
	{
		header->setCheckState(Qt::PartiallyChecked);
	}
}

void DcSamplePicker::slotHeaderToggled()
{
	if (mp_checkHeader == nullptr)
	{
		return;
	}

	/* 半选 / 未选 → 全选；全选 → 全不选。目标态由当前表头状态推，而不是"取反"，
	   这样三态下点一次就是"全选"，符合直觉。 */
	DcCheckHeaderView *header = static_cast<DcCheckHeaderView *>(mp_checkHeader);
	const bool on = (header->checkState() != Qt::Checked);

	slotSelectAll(on);
	header->setCheckState(on ? Qt::Checked : Qt::Unchecked);
	updateSummary();
}

void DcSamplePicker::slotSelectAll(bool on)
{
	// 只作用于当前可见行，避免"筛选后全选"把隐藏行也选上
	m_syncingHeader = true;
	for (int row = 0; row < mp_table->rowCount(); ++row)
	{
		if (mp_table->isRowHidden(row))
		{
			continue;
		}
		QTableWidgetItem *check = mp_table->item(row, 0);
		if (check != nullptr)
		{
			check->setCheckState(on ? Qt::Checked : Qt::Unchecked);
		}
	}
	m_syncingHeader = false;
}

void DcSamplePicker::slotAccept()
{
	m_selected.clear();

	for (int row = 0; row < mp_table->rowCount(); ++row)
	{
		QTableWidgetItem *check = mp_table->item(row, 0);
		if (check != nullptr && check->checkState() == Qt::Checked && row < m_all.size())
		{
			m_selected.append(m_all.at(row));
		}
	}

	accept();
}

void DcSamplePicker::slotPlotModeChanged()
{
	if (mp_rowSpin == nullptr || mp_colSpin == nullptr)
	{
		return;
	}

	/* 比较绘图把全部变量叠在 1 张图里，行/列不起作用 → 置灰，免得以为设了没用 */
	const bool general = (mp_ggRadio == nullptr || mp_ggRadio->isChecked());
	mp_rowSpin->setEnabled(general);
	mp_colSpin->setEnabled(general);
}

/* ---- 绘图配置取值 ---- */

bool DcSamplePicker::plotCompareMode() const
{
	return (mp_mccRadio != nullptr) && mp_mccRadio->isChecked();
}

int DcSamplePicker::plotRows() const
{
	return (mp_rowSpin != nullptr) ? mp_rowSpin->value() : 1;
}

int DcSamplePicker::plotCols() const
{
	return (mp_colSpin != nullptr) ? mp_colSpin->value() : 1;
}

bool DcSamplePicker::plotImmediately() const
{
	return (mp_plotNowBox != nullptr) && mp_plotNowBox->isChecked();
}

void DcSamplePicker::setDialogTitle(const QString &title)
{
	m_titleOverride = title;
	setWindowTitle(title);
}

void DcSamplePicker::setHideGotoConfig(bool hide)
{
	m_hideGotoConfig = hide;
	if (hide && mp_btnGotoConfig != nullptr)
	{
		mp_btnGotoConfig->setVisible(false);
	}
}

void DcSamplePicker::setPlotState(bool compareMode, int rows, int cols)
{
	if (mp_ggRadio == nullptr || mp_mccRadio == nullptr)
	{
		return;
	}
	mp_ggRadio->setChecked(!compareMode);
	mp_mccRadio->setChecked(compareMode);

	if (mp_rowSpin != nullptr)
	{
		mp_rowSpin->setValue(rows);
	}
	if (mp_colSpin != nullptr)
	{
		mp_colSpin->setValue(cols);
	}
	slotPlotModeChanged();
}
