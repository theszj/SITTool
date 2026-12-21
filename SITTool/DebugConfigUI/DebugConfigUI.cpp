#include "DebugConfigUI.h"
#include "PointTableEditor.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QStringList>
#include <QGroupBox>
#include <QSpinBox>
#include <QComboBox>
#include <QStyledItemDelegate>
#include <QFile>
#include <QDir>
#include <QDateTime>
#include <QRegularExpression>
#include <QBrush>
#include <QColor>
#include <QInputDialog>
#include <QMessageBox>
#include <QDialog>
#include <QTableWidget>

#include "SITToolTools.h"
#include "data/DataManager.h"
#include "data/debugconfig/DebugConfigCompiler.h"
#include "Elf/ElfData/ElfDataManager.h"

#include <cctype>

/*
	四组表格的落地方案（U16 接线）：

	  QTableView  ←  QStandardItemModel（纯显示，用户在这里编辑）
	                      ↑↓  rebuildTable() / syncTableToModel()
	               DebugConfigTableModel（纯 C++，只读列与红标标记的唯一来源）
	                      ↑↓  DebugConfigCodec
	                    DebugConfig（可校验、可序列化）

	为什么要两层：DebugConfigTableModel 是刻意做成不带 Qt 的（可在 g++ 里单测），
	不能直接给 QTableView 用；所以视图层用 QStandardItemModel，取值前先同步回纯逻辑模型，
	避免"界面上看到的"和"读到内存里的"不一致。

	多 CPU（每台一份配置）：
	  m_configs: cpuId → DebugConfig，表格只显示 m_configs[m_editingCpu]。
	  切 CPU = 把当前表格存回旧 CPU、再加载新 CPU 的配置。
	  cpuId **不进字节流**（逐 CPU 各一份，见 U06 口径），所以"当前编辑哪台"是本类的状态，
	  而不是配置里的一个普通字段 —— 表格里没有、也不该有 cpuId 列。

	三条必须守住的规则：
	  1) 没校验通过不许保存（按钮禁用 + slotSave 再校验一次）；
	  2) 保存校验**所有** CPU 的配置，不只看当前这台；
	  3) 任何一行解析失败也不许保存/不许切 CPU —— DebugConfigCodec 是"整组遇到第一个坏值就
	     return false"，坏行会被静默丢掉。这里逐行解码，坏行整行红标并阻断。
*/

namespace
{
/* 校验错误单元格底色 */
const QColor kErrorCellColor(255, 205, 205);

/* 三个"引用程序点"的组的列布局（与 DebugConfigTableModel::columnsForGroup 对齐）：
   采集 = varId/addr/varName/type/width/cpuId/ppId/slot，写回与波形的 slot 在最后一列。
   组别 1（points）不再有界面表：points[] 由 DcPointDerive 推导。
   注意：加 varName 一列后所有下标都后移了，改列序必须同步这张表。 */
const int kPpIdColumn[5] = { -1, -1, 6, 7, 11 };	// 组别 → ppId 列下标
const int kSlotColumn[5] = { -1, -1, 7, 8, 12 };	// 组别 → slot(编译) 列下标
const int kSampleCpuIdColumn = 5;					// 采集组 cpuId 列
const int kVarNameColumn[5] = { -1, -1, 2, 1, 9 };	// 组别 → 变量名 列下标

/* 变量类型 / 宽度所在列（与 columnsForGroup 对齐）：
   采集 type=3,width=4；写回 type=2,width=3；波形 targetType=1,targetWidth=2 */
const int kTypeColumn[5] = { -1, -1, 3, 2, 1 };
const int kWidthColumn[5] = { -1, -1, 4, 3, 2 };

/* 写回组的「目标值」列。这一列按工程量输入（f32 填 1.5，不再填 0x3FC00000），
   由 DebugConfigCodec::writeTextToValue 按类型转位模式；其余三组没有这一列。 */
const int kValueColumn[5] = { -1, -1, -1, 4, -1 };

/* 写回 / 波形组的「起始周期」「结束周期」列（与 columnsForGroup 对齐）：
   写回 startCycle=5,endCycle=6；波形 startCycle=6,endCycle=7 */
const int kStartCycleColumn[5] = { -1, -1, -1, 5, 6 };
const int kEndCycleColumn[5] = { -1, -1, -1, 6, 7 };

/* 「结束周期」列真值放 Qt::UserRole+3（显示与真值分离：4294967295 显示「一直有效」，
   其余整数显示十进制；写回逻辑模型时用真值，不解析显示文本） */
const int kEndCycleValueRole = (int)Qt::UserRole + 3;

/* 结束周期显示文本：真值 4294967295 统一显示中文「一直有效」，其余整数显示十进制 */
QString endCycleDisplayText(uint32_t value)
{
	return (value == DC_CYCLE_ALWAYS_VALID)
		? QString::fromLocal8Bit("一直有效")
		: QString::number(value);
}

/* 波形组（group 4）状态列下标（与 columnsForGroup 对齐）：
   0=waveType, 3=amp, 4=freq, 5=freqEnd, 10=injectMode */
const int kWaveTypeColumn = 0;
const int kWaveAmpColumn = 3;
const int kWaveFreqColumn = 4;
const int kWaveFreqEndColumn = 5;
const int kWaveInjectModeColumn = 10;

/* 波形类型 / 注入方式列显示中文，真值（协议数字）放 Qt::UserRole+4 */
const int kEnumValueRole = (int)Qt::UserRole + 4;

QString waveTypeLabel(uint32_t waveType)
{
	switch (waveType)
	{
	case (uint32_t)DC_WAVE_STEP:	return QString::fromLocal8Bit("阶跃波");
	case (uint32_t)DC_WAVE_TRI:		return QString::fromLocal8Bit("三角波");
	case (uint32_t)DC_WAVE_SWEEP:	return QString::fromLocal8Bit("扫频正弦波");
	default:						return QString::fromLocal8Bit("未知(%1)").arg(waveType);
	}
}

QString injectModeLabel(uint32_t mode)
{
	switch (mode)
	{
	case (uint32_t)DC_INJECT_REPLACE:	return QString::fromLocal8Bit("覆盖");
	case (uint32_t)DC_INJECT_ADD:		return QString::fromLocal8Bit("叠加");
	default:							return QString::fromLocal8Bit("未知(%1)").arg(mode);
	}
}

/* 波形注入：按波形类型自动置灰无关的频率格（R4）。
   - fillDefaults == true（仅在下拉切换波形类型时传 true）：切到三角/扫频且原格为 0/空/「—」时自动给合法初值；
   - fillDefaults == false（rebuildTable / clearHighlights 时传 false）：绝不改写用户已有输入（包括校验报错的 0 或超限值），
     只对被本波形忽略的格子锁定只读、置灰并显示「—」。 */
void applyWaveFreqPolicy(QStandardItemModel *model, int row, int waveType,
						 bool fillDefaults, uint32_t maxFreqHz)
{
	if (model == nullptr || row < 0 || row >= model->rowCount())
	{
		return;
	}
	QStandardItem *freqItem = model->item(row, kWaveFreqColumn);
	QStandardItem *freqEndItem = model->item(row, kWaveFreqEndColumn);
	if (freqItem == nullptr || freqEndItem == nullptr)
	{
		return;
	}

	const uint32_t safeMaxHz = (maxFreqHz > 0u) ? maxFreqHz : 50u;
	const QBrush disabledBg(QColor(240, 240, 240));
	const QBrush disabledFg(QColor(130, 130, 130));

	auto isBlankOrDash = [](const QStandardItem *it) -> bool {
		const QString t = it->text().trimmed();
		return t.isEmpty() || t == QString::fromLocal8Bit("—");
	};
	auto readUint = [](const QStandardItem *it, bool &okOut) -> uint32_t {
		const QString t = it->text().trimmed();
		okOut = false;
		const uint v = t.toUInt(&okOut, 10);
		return okOut ? (uint32_t)v : 0u;
	};
	auto setCellState = [&](QStandardItem *it, bool editable) {
		Qt::ItemFlags flags = it->flags();
		if (editable)
		{
			flags |= Qt::ItemIsEditable;
			it->setBackground(QBrush());
			it->setForeground(QBrush());
		}
		else
		{
			flags &= ~Qt::ItemIsEditable;
			it->setBackground(disabledBg);
			it->setForeground(disabledFg);
		}
		it->setFlags(flags);
	};

	if (waveType == (int)DC_WAVE_STEP)
	{
		setCellState(freqItem, false);
		setCellState(freqEndItem, false);
		freqItem->setText(QString::fromLocal8Bit("—"));
		freqEndItem->setText(QString::fromLocal8Bit("—"));
		freqItem->setToolTip(QString::fromLocal8Bit("阶跃波不使用频率参数（底层存 0）"));
		freqEndItem->setToolTip(QString::fromLocal8Bit("阶跃波不使用频率参数（底层存 0）"));
	}
	else if (waveType == (int)DC_WAVE_TRI)
	{
		setCellState(freqItem, true);
		setCellState(freqEndItem, false);
		if (fillDefaults)
		{
			bool ok = false;
			const uint32_t freqVal = readUint(freqItem, ok);
			if (isBlankOrDash(freqItem) || (ok && freqVal == 0u))
			{
				freqItem->setText(QStringLiteral("1"));
			}
		}
		else if (freqItem->text().trimmed() == QString::fromLocal8Bit("—"))
		{
			freqItem->setText(QStringLiteral("0"));
		}
		freqEndItem->setText(QString::fromLocal8Bit("—"));
		freqItem->setToolTip(QString::fromLocal8Bit(
			"三角波：起始频率（Hz），允许范围 1 ~ %1 Hz").arg(safeMaxHz));
		freqEndItem->setToolTip(QString::fromLocal8Bit("三角波不使用终止频率（底层存 0）"));
	}
	else if (waveType == (int)DC_WAVE_SWEEP)
	{
		setCellState(freqItem, true);
		setCellState(freqEndItem, true);
		bool okStart = false;
		uint32_t freqVal = readUint(freqItem, okStart);
		if (fillDefaults)
		{
			if (isBlankOrDash(freqItem) || (okStart && freqVal == 0u))
			{
				freqVal = 1u;
				freqItem->setText(QStringLiteral("1"));
			}
			bool okEnd = false;
			const uint32_t freqEndVal = readUint(freqEndItem, okEnd);
			if (isBlankOrDash(freqEndItem) || (okEnd && freqEndVal == 0u))
			{
				// 默认给与起始频率不同的合法初值（起始恰为 10 或超过上限时改用 1），减少试错
				uint32_t defEnd = (freqVal == 10u || safeMaxHz < 10u) ? 1u : 10u;
				if (defEnd == freqVal && safeMaxHz >= 2u)
				{
					defEnd = (freqVal == 1u) ? 2u : 1u;
				}
				freqEndItem->setText(QString::number(defEnd));
			}
		}
		else
		{
			if (freqItem->text().trimmed() == QString::fromLocal8Bit("—"))
			{
				freqItem->setText(QStringLiteral("0"));
			}
			if (freqEndItem->text().trimmed() == QString::fromLocal8Bit("—"))
			{
				freqEndItem->setText(QStringLiteral("0"));
			}
		}
		freqItem->setToolTip(QString::fromLocal8Bit(
			"扫频正弦波：起始频率（Hz），允许范围 1 ~ %1 Hz").arg(safeMaxHz));
		freqEndItem->setToolTip(QString::fromLocal8Bit(
			"扫频正弦波：终止频率（Hz），允许范围 1 ~ %1 Hz，且不能等于起始频率").arg(safeMaxHz));
	}
	else
	{
		// 未知/非法波形类型：不动频率值，只保证两格可编辑，校验会拦非法类型
		setCellState(freqItem, true);
		setCellState(freqEndItem, true);
	}
}

/* 类型值放在 Qt::UserRole+1，单元格显示英文缩写（避免解码时把 "u8" 当数字解析） */
const int kTypeValueRole = (int)Qt::UserRole + 1;

/* 采集组 cpuId 列同理：单元格显示 "FCC1CPU1"，真值（协议 cpuId）放 Qt::UserRole+2。
   注意不能拿显示文本去解码——那个函数只认数字。 */
const int kCpuValueRole = (int)Qt::UserRole + 2;

QString varTypeLabel(uint32_t type)
{
	switch (type)
	{
	case SIT_TYPE_U8:		return QString::fromLatin1("u8");
	case SIT_TYPE_U16:		return QString::fromLatin1("u16");
	case SIT_TYPE_U32:		return QString::fromLatin1("u32");
	case SIT_TYPE_I8:		return QString::fromLatin1("i8");
	case SIT_TYPE_I16:		return QString::fromLatin1("i16");
	case SIT_TYPE_I32:		return QString::fromLatin1("i32");
	case SIT_TYPE_F32:		return QString::fromLatin1("f32");
	case SIT_TYPE_F64:		return QString::fromLatin1("f64");
	case SIT_TYPE_BOOL:		return QString::fromLatin1("bool");
	case SIT_TYPE_ARRAY:	return QString::fromLatin1("array");
	case SIT_TYPE_STRUCT:	return QString::fromLatin1("struct");
	default:				return QString::fromLatin1("?");
	}
}

/* 标量类型（0~8）的宽度由类型唯一确定；array/struct（9、10）必须显式给宽度 */
bool varTypeIsScalar(uint32_t type)
{
	return type <= (uint32_t)SIT_TYPE_BOOL;
}

/* 表头的中文显示名（与 columnsForGroup 一一对应）。
   columnsForGroup 返回的是**字段名契约**（校验错误的红标定位靠它精确匹配），
   所以只在这里做显示层的翻译，两边列数必须一致（initTables 里有兜底校验）。 */
QStringList columnHeadersCn(int group)
{
	QStringList headers;

	switch (group)
	{
	case 2:		// 变量采集
		headers << QString::fromLocal8Bit("变量号")
				<< QString::fromLocal8Bit("地址")
				<< QString::fromLocal8Bit("变量名")
				<< QString::fromLocal8Bit("类型")
				<< QString::fromLocal8Bit("宽度")
				<< QString::fromLocal8Bit("CPU")
				<< QString::fromLocal8Bit("程序点号")
				<< QString::fromLocal8Bit("槽位（编译）");
		break;

	case 3:		// 常值写回
		headers << QString::fromLocal8Bit("地址")
				<< QString::fromLocal8Bit("变量名")
				<< QString::fromLocal8Bit("类型")
				<< QString::fromLocal8Bit("宽度")
				<< QString::fromLocal8Bit("目标值")
				<< QString::fromLocal8Bit("起始周期")
				<< QString::fromLocal8Bit("结束周期")
				<< QString::fromLocal8Bit("程序点号")
				<< QString::fromLocal8Bit("槽位（编译）");
		break;

	case 4:		// 波形注入
		headers << QString::fromLocal8Bit("波形类型")
				<< QString::fromLocal8Bit("目标类型")
				<< QString::fromLocal8Bit("目标宽度")
				<< QString::fromLocal8Bit("幅值")
				<< QString::fromLocal8Bit("起始频率")
				<< QString::fromLocal8Bit("终止频率")
				<< QString::fromLocal8Bit("起始周期")
				<< QString::fromLocal8Bit("结束周期")
				<< QString::fromLocal8Bit("目标地址")
				<< QString::fromLocal8Bit("变量名")
				<< QString::fromLocal8Bit("注入方式")
				<< QString::fromLocal8Bit("程序点号")
				<< QString::fromLocal8Bit("槽位（编译）");
		break;

	default:
		break;
	}

	return headers;
}

/* ---- 写回 PlatformProfile.xml 用的小工具 ---- */

QString xmlEscape(const QString &text)
{
	QString out = text;
	out.replace(QLatin1Char('&'), QLatin1String("&amp;"));
	out.replace(QLatin1Char('<'), QLatin1String("&lt;"));
	out.replace(QLatin1Char('>'), QLatin1String("&gt;"));
	out.replace(QLatin1Char('"'), QLatin1String("&quot;"));
	return out;
}

/* 从开始标签文本里取属性值，取不到返回空串 */
QString tagAttr(const QString &tagText, const QString &attrName)
{
	const QRegularExpression re(QString("%1=\"([^\"]*)\"").arg(attrName));
	const QRegularExpressionMatch match = re.match(tagText);
	return match.hasMatch() ? match.captured(1) : QString();
}

/* 0x00000000 形式，与 XML 里的写法一致 */
QString formatAddr8(uint32_t addr)
{
	QString text = QString::number(addr, 16).toUpper();
	while (text.size() < 8)
	{
		text.prepend(QLatin1Char('0'));
	}
	return QString::fromLatin1("0x") + text;
}

/* ppId 下拉委托：候选来自当前配置里已启用的程序点。
   允许手填（setEditable(true)），因为程序点可能还没导入。
   注意这个类故意不带 Q_OBJECT —— 它只重写虚函数、不需要信号槽，这样不用过 moc。 */
class PpIdDelegate : public QStyledItemDelegate
{
public:
	explicit PpIdDelegate(QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
	{
	}

	void setItems(const QStringList &items)
	{
		m_items = items;
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
						  const QModelIndex &index) const override
	{
		QComboBox *box = new QComboBox(parent);
		box->setEditable(true);
		box->addItems(m_items);
		Q_UNUSED(option);
		Q_UNUSED(index);
		return box;
	}

	void setEditorData(QWidget *editor, const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setEditorData(editor, index);
			return;
		}
		const QString text = index.data(Qt::EditRole).toString();
		const int found = box->findText(text);
		if (found >= 0)
		{
			box->setCurrentIndex(found);
		}
		else
		{
			box->setEditText(text);
		}
	}

	void setModelData(QWidget *editor, QAbstractItemModel *model,
					  const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setModelData(editor, model, index);
			return;
		}
		model->setData(index, box->currentText(), Qt::EditRole);
	}

private:
	QStringList m_items;
};

/* 「结束周期」下拉委托（常值写回 / 波形注入）：
   - 下拉提供「一直有效」快捷项（真值 4294967295），也允许直接输入正整数周期值（如 500）；
   - 输入文字「一直有效」同样识别为 4294967295；
   - 显示与真值分离：4294967295 在界面统一显示「一直有效」，其余整数显示十进制；
     真值存 kEndCycleValueRole（Qt::UserRole+3），syncTableToModel 按真值回写模型。
   非法输入原样留在格子里（由解析/校验红标定位），同时清掉真值避免旧值被回写。
   同样不带 Q_OBJECT —— 只重写虚函数，不需要 moc。 */
class EndCycleDelegate : public QStyledItemDelegate
{
public:
	explicit EndCycleDelegate(QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
	{
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
						  const QModelIndex &index) const override
	{
		Q_UNUSED(option);
		Q_UNUSED(index);
		QComboBox *box = new QComboBox(parent);
		box->setEditable(true);
		box->addItem(QString::fromLocal8Bit("一直有效"), QString::number(DC_CYCLE_ALWAYS_VALID));
		box->setToolTip(QString::fromLocal8Bit(
			"可选「一直有效」，或直接输入正整数周期值（如 500）。\n"
			"内部真值 4294967295 = 一直有效（按 10 ms 控制周期约 497 天）。\n"
			"扫频正弦波必须填有限结束周期，不能选「一直有效」。"));
		return box;
	}

	void setEditorData(QWidget *editor, const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setEditorData(editor, index);
			return;
		}
		// 编辑时展示与单元格一致：一直有效 / 十进制周期数
		const QString text = index.data(Qt::EditRole).toString();
		const int found = box->findText(text);
		if (found >= 0)
		{
			box->setCurrentIndex(found);
		}
		else
		{
			box->setEditText(text);
		}
	}

	void setModelData(QWidget *editor, QAbstractItemModel *model,
					  const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setModelData(editor, model, index);
			return;
		}

		const QString raw = box->currentText().trimmed();
		if (raw == QString::fromLocal8Bit("一直有效"))
		{
			model->setData(index, endCycleDisplayText(DC_CYCLE_ALWAYS_VALID), Qt::DisplayRole);
			model->setData(index, QString::number(DC_CYCLE_ALWAYS_VALID), kEndCycleValueRole);
			return;
		}

		bool ok = false;
		const qulonglong value = raw.toULongLong(&ok, 10);
		if (ok && value <= 0xFFFFFFFFULL)
		{
			// 十进制整数（0 也落表，由校验按周期区间报错并定位到该行）
			const uint32_t cycle = (uint32_t)value;
			model->setData(index, endCycleDisplayText(cycle), Qt::DisplayRole);
			model->setData(index, QString::number(cycle), kEndCycleValueRole);
		}
		else
		{
			model->setData(index, raw, Qt::DisplayRole);
			model->setData(index, QVariant(), kEndCycleValueRole);
		}
	}
};

/* 波形类型下拉委托（仅波形组「波形类型」列）：中文下拉、不可手填，
   真值（1/2/3）存 kEnumValueRole；选完后联动同行「起始频率 / 终止频率」两格。
   同样不带 Q_OBJECT —— 只重写虚函数，不需要 moc。 */
class WaveTypeDelegate : public QStyledItemDelegate
{
public:
	explicit WaveTypeDelegate(uint32_t maxFreqHz, QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
		, m_maxFreqHz(maxFreqHz > 0u ? maxFreqHz : 50u)
	{
	}

	void setMaxFreqHz(uint32_t maxFreqHz)
	{
		m_maxFreqHz = (maxFreqHz > 0u) ? maxFreqHz : 50u;
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
						  const QModelIndex &index) const override
	{
		Q_UNUSED(option);
		Q_UNUSED(index);
		QComboBox *box = new QComboBox(parent);
		box->setEditable(false);
		box->addItem(waveTypeLabel((uint32_t)DC_WAVE_STEP), (int)DC_WAVE_STEP);
		box->addItem(waveTypeLabel((uint32_t)DC_WAVE_TRI), (int)DC_WAVE_TRI);
		box->addItem(waveTypeLabel((uint32_t)DC_WAVE_SWEEP), (int)DC_WAVE_SWEEP);
		return box;
	}

	void setEditorData(QWidget *editor, const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setEditorData(editor, index);
			return;
		}
		const int value = index.data(kEnumValueRole).toInt();
		const int found = box->findData(value);
		if (found >= 0)
		{
			box->setCurrentIndex(found);
		}
	}

	void setModelData(QWidget *editor, QAbstractItemModel *model,
					  const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setModelData(editor, model, index);
			return;
		}
		const int value = box->currentData().toInt();
		model->setData(index, waveTypeLabel((uint32_t)value), Qt::DisplayRole);
		model->setData(index, value, kEnumValueRole);

		QStandardItemModel *itemModel = qobject_cast<QStandardItemModel *>(model);
		if (itemModel != nullptr)
		{
			applyWaveFreqPolicy(itemModel, index.row(), value, true, m_maxFreqHz);
		}
	}

private:
	uint32_t m_maxFreqHz = 50u;
};

/* 注入方式下拉委托（仅波形组「注入方式」列）：覆盖 / 叠加，中文下拉不可手填，
   真值（0/1）存 kEnumValueRole。不带 Q_OBJECT。 */
class InjectModeDelegate : public QStyledItemDelegate
{
public:
	explicit InjectModeDelegate(QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
	{
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
						  const QModelIndex &index) const override
	{
		Q_UNUSED(option);
		Q_UNUSED(index);
		QComboBox *box = new QComboBox(parent);
		box->setEditable(false);
		box->addItem(injectModeLabel((uint32_t)DC_INJECT_REPLACE), (int)DC_INJECT_REPLACE);
		box->addItem(injectModeLabel((uint32_t)DC_INJECT_ADD), (int)DC_INJECT_ADD);
		return box;
	}

	void setEditorData(QWidget *editor, const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setEditorData(editor, index);
			return;
		}
		const int value = index.data(kEnumValueRole).toInt();
		const int found = box->findData(value);
		if (found >= 0)
		{
			box->setCurrentIndex(found);
		}
	}

	void setModelData(QWidget *editor, QAbstractItemModel *model,
					  const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setModelData(editor, model, index);
			return;
		}
		const int value = box->currentData().toInt();
		model->setData(index, injectModeLabel((uint32_t)value), Qt::DisplayRole);
		model->setData(index, value, kEnumValueRole);
	}
};

/* 变量类型下拉委托：选完类型后把同一行的宽度格自动填好（标量类型宽度唯一）。
   array/struct 的宽度要用户自己填，所以那两种只改类型不动宽度。
   写回组额外传 valueColumn：类型变了要按新类型重新解释目标值，解释不了就清空
   （留着旧文本只会让用户看到一条"红标但看不出为什么"的行）。
   isWriteTarget：写回组里 f64 / array / struct 装不进 4 字节 target_value，
   在候选项里直接置灰，比"选了再报错"少一次试错。
   同样不带 Q_OBJECT —— 只重写虚函数，不需要 moc。 */
class TypeWidthDelegate : public QStyledItemDelegate
{
public:
	explicit TypeWidthDelegate(int widthColumn, int valueColumn, bool isWriteTarget,
							   QObject *parent = nullptr)
		: QStyledItemDelegate(parent)
		, m_widthColumn(widthColumn)
		, m_valueColumn(valueColumn)
		, m_isWriteTarget(isWriteTarget)
	{
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
						  const QModelIndex &index) const override
	{
		Q_UNUSED(option);
		Q_UNUSED(index);

		QComboBox *box = new QComboBox(parent);
		for (uint32_t t = 0; t <= (uint32_t)SIT_TYPE_STRUCT; t++)
		{
			QString text = varTypeLabel(t);
			const uint8_t width = sit_type_width((uint8_t)t);
			if (width > 0)
			{
				text += QString::fromLatin1(" [%1B]").arg((int)width);
			}
			else
			{
				text += QString::fromLatin1(" [N]");		// 宽度自定
			}
			box->addItem(text, (int)t);

			// 写回/波形目标只有 4 字节：f64 / 聚合类型置灰（可见但选不了，好过让人去猜为什么报错）
			if (m_isWriteTarget && !DebugConfigCodec::writeTypeSupported((uint8_t)t))
			{
				QStandardItemModel *itemModel = qobject_cast<QStandardItemModel *>(box->model());
				if (itemModel != nullptr)
				{
					QStandardItem *item = itemModel->item(box->count() - 1);
					if (item != nullptr)
					{
						item->setEnabled(false);
						item->setToolTip(QString::fromLocal8Bit(
							"写回/波形注入只支持 1/2/4 字节标量类型（不支持 f64 或数组/结构体）；请选 1/2/4 字节标量"));
					}
				}
			}
		}
		return box;
	}

	void setEditorData(QWidget *editor, const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setEditorData(editor, index);
			return;
		}

		const int value = index.data(kTypeValueRole).toInt();
		const int found = box->findData(value);
		if (found >= 0)
		{
			box->setCurrentIndex(found);
		}
	}

	void setModelData(QWidget *editor, QAbstractItemModel *model,
					  const QModelIndex &index) const override
	{
		QComboBox *box = qobject_cast<QComboBox *>(editor);
		if (box == nullptr)
		{
			QStyledItemDelegate::setModelData(editor, model, index);
			return;
		}

		const int typeValue = box->currentData().toInt();

		// 单元格显示缩写，数值放 UserRole+1（解码时读这个，不解析显示文本）
		model->setData(index, varTypeLabel((uint32_t)typeValue), Qt::DisplayRole);
		model->setData(index, typeValue, kTypeValueRole);

		// 标量类型：宽度由类型决定，直接联动填好，省得用户再算
		if (m_widthColumn >= 0 && varTypeIsScalar((uint32_t)typeValue))
		{
			const uint8_t width = sit_type_width((uint8_t)typeValue);
			model->setData(model->index(index.row(), m_widthColumn),
						   QString::number((int)width), Qt::EditRole);
		}

		// 目标值：按新类型重新解释一遍。解释不了就清空——留着旧文本只会多一条
		// "红标但看不出为什么"的行，用户还得自己猜是类型变了。
		if (m_valueColumn >= 0)
		{
			const QModelIndex valueIndex = model->index(index.row(), m_valueColumn);
			const QString valueText = model->data(valueIndex, Qt::EditRole).toString().trimmed();
			if (!valueText.isEmpty())
			{
				uint32_t width = 0;
				if (m_widthColumn >= 0)
				{
					const QString widthText = model->data(model->index(index.row(), m_widthColumn),
														  Qt::EditRole).toString();
					DebugConfigCodec::strToU32(widthText.toStdString(), width);
				}

				uint32_t bits = 0;
				if (!DebugConfigCodec::writeTextToValue((uint8_t)typeValue, (uint8_t)width,
														valueText.toStdString(), bits))
				{
					model->setData(valueIndex, QString(), Qt::EditRole);
					model->setData(valueIndex,
						QString::fromLocal8Bit("类型已改为 %1，原目标值不适用，请按新类型重填")
							.arg(varTypeLabel((uint32_t)typeValue)),
						Qt::ToolTipRole);
				}
			}
		}
	}

private:
	int m_widthColumn = -1;
	int m_valueColumn = -1;
	bool m_isWriteTarget = false;
};

/* 逐行解码：好行留下、坏行记下标。
   DebugConfigCodec 的解码接口是"整组"粒度，一行坏就整组返回 false、out 里只剩半份数据；
   逐行调用才能定位到具体哪一行填错了，也才不会丢数据。 */
template <typename T>
bool decodeRows(bool (*decode)(const std::vector<DcRow> &, std::vector<T> &),
				const std::vector<DcRow> &rows,
				std::vector<T> &out,
				std::vector<int> &badRows)
{
	out.clear();
	badRows.clear();

	for (size_t i = 0; i < rows.size(); i++)
	{
		const std::vector<DcRow> one(1, rows[i]);
		std::vector<T> tmp;
		if (!decode(one, tmp))
		{
			badRows.push_back((int)i);
			continue;
		}
		out.push_back(tmp[0]);
	}
	return badRows.empty();
}
/* ---- 扇出目标选择 ---- */

/* 一台候选目标（同 CPU 序号的其余台之一） */
struct FanoutCandidate
{
	int cpuId = 0;
	QString name;			// FCC2CPU1
	QString diffSummary;	// "2 条采集不同" / "与当前相同"
	bool differs = false;
};

/* 让用户勾选要覆盖哪几台，**默认全选**（保持"一次扇到全组"的老用法）。
   取消或一台都没勾 → 返回空表。
   为什么不直接按组全扇：同一 CPU 序号的几台经常有客观差异（某台没接某路信号），
   全扇会把那些差异抹掉；但逐台勾选又太啰嗦——所以默认全选、按需去掉。 */
QList<int> pickFanoutTargets(QWidget *parent, const QString &headline,
							 const QList<FanoutCandidate> &cands)
{
	QList<int> picked;

	QDialog dialog(parent);
	dialog.setWindowTitle(QString::fromLocal8Bit("应用到其他 CPU"));
	dialog.setMinimumWidth(540);

	QVBoxLayout *layout = new QVBoxLayout(&dialog);
	layout->setContentsMargins(12, 12, 12, 12);
	layout->setSpacing(8);

	QLabel *head = new QLabel(headline, &dialog);
	head->setWordWrap(true);
	layout->addWidget(head);

	QTableWidget *table = new QTableWidget((int)cands.size(), 3, &dialog);
	table->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLocal8Bit("目标（勾选）")
		<< QString::fromLocal8Bit("名称")
		<< QString::fromLocal8Bit("与当前配置的差异"));
	table->horizontalHeader()->setStretchLastSection(true);
	table->verticalHeader()->setVisible(false);
	table->verticalHeader()->setDefaultSectionSize(26);
	table->setSelectionMode(QAbstractItemView::NoSelection);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setColumnWidth(0, 150);
	table->setColumnWidth(1, 120);

	for (int i = 0; i < cands.size(); ++i)
	{
		const FanoutCandidate &cand = cands.at(i);

		QTableWidgetItem *check = new QTableWidgetItem(
			QString::fromLocal8Bit("CPU%1").arg(cand.cpuId));
		check->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
		check->setCheckState(Qt::Checked);		// 默认全选
		check->setData(Qt::UserRole, cand.cpuId);

		QTableWidgetItem *name = new QTableWidgetItem(cand.name);
		QTableWidgetItem *diff = new QTableWidgetItem(cand.diffSummary);
		if (cand.differs)
		{
			QFont bold = diff->font();
			bold.setBold(true);
			diff->setFont(bold);
		}

		table->setItem(i, 0, check);
		table->setItem(i, 1, name);
		table->setItem(i, 2, diff);
	}
	layout->addWidget(table, 1);

	{
		QHBoxLayout *pickRow = new QHBoxLayout();
		QPushButton *allBtn = new QPushButton(QString::fromLocal8Bit("全选"), &dialog);
		QPushButton *noneBtn = new QPushButton(QString::fromLocal8Bit("全不选"), &dialog);
		allBtn->setMinimumWidth(80);
		noneBtn->setMinimumWidth(80);
		pickRow->addWidget(allBtn);
		pickRow->addWidget(noneBtn);
		pickRow->addStretch();
		layout->addLayout(pickRow);

		QObject::connect(allBtn, &QPushButton::clicked, &dialog, [table]() {
			for (int r = 0; r < table->rowCount(); ++r)
			{
				table->item(r, 0)->setCheckState(Qt::Checked);
			}
		});
		QObject::connect(noneBtn, &QPushButton::clicked, &dialog, [table]() {
			for (int r = 0; r < table->rowCount(); ++r)
			{
				table->item(r, 0)->setCheckState(Qt::Unchecked);
			}
		});
	}

	QLabel *note = new QLabel(QString::fromLocal8Bit(
		"· 只改内存，点「保存」才写盘\n"
		"· 程序点不复制：每台按自己的条目 + 心跳重新推导\n"
		"· 采集条目的 CPU 号会改写为目标 CPU（否则回传数据会填错机器）"), &dialog);
	note->setWordWrap(true);
	layout->addWidget(note);

	QHBoxLayout *btnRow = new QHBoxLayout();
	btnRow->addStretch();
	QPushButton *ok = new QPushButton(QString::fromLocal8Bit("覆盖"), &dialog);
	QPushButton *cancel = new QPushButton(QString::fromLocal8Bit("取消"), &dialog);
	ok->setMinimumSize(100, 30);
	cancel->setMinimumSize(100, 30);
	cancel->setDefault(true);		// 破坏性操作，回车落在取消
	btnRow->addWidget(ok);
	btnRow->addWidget(cancel);
	layout->addLayout(btnRow);

	QObject::connect(ok, &QPushButton::clicked, &dialog, [table, &dialog]() {
		bool any = false;
		for (int r = 0; r < table->rowCount(); ++r)
		{
			if (table->item(r, 0)->checkState() == Qt::Checked)
			{
				any = true;
				break;
			}
		}
		if (!any)
		{
			QMessageBox::information(&dialog, QString::fromLocal8Bit("提示"),
				QString::fromLocal8Bit("请至少勾选一台目标 CPU。"));
			return;
		}
		dialog.accept();
	});
	QObject::connect(cancel, &QPushButton::clicked, &dialog, [&dialog]() { dialog.reject(); });

	if (dialog.exec() != QDialog::Accepted)
	{
		return picked;
	}

	for (int r = 0; r < table->rowCount(); ++r)
	{
		QTableWidgetItem *item = table->item(r, 0);
		if (item != nullptr && item->checkState() == Qt::Checked)
		{
			picked << item->data(Qt::UserRole).toInt();
		}
	}
	return picked;
}

}	// namespace

DebugConfigUI::DebugConfigUI(QWidget *parent)
	: QWidget(parent)
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(6, 6, 6, 6);
	mainLayout->setSpacing(6);

	// 工具栏（按钮尺寸与旧界面一致：100x30）
	QHBoxLayout *toolLayout = new QHBoxLayout();
	toolLayout->setSpacing(6);
	mp_btnAdd = new QPushButton(QString::fromLocal8Bit("新增行"));
	mp_btnDel = new QPushButton(QString::fromLocal8Bit("删除行"));
	mp_btnFanout = new QPushButton(QString::fromLocal8Bit("应用到其他 CPU"));
	mp_btnValidate = new QPushButton(QString::fromLocal8Bit("校验"));
	mp_btnSave = new QPushButton(QString::fromLocal8Bit("保存"));
	mp_btnAdd->setMinimumSize(100, 30);
	mp_btnAdd->setToolTip(QString::fromLocal8Bit(
		"新增一行：先选程序点（挂在哪执行），再选变量。\n"
		"变量在 ELF 里找不到时，可在对话框里点「手工指定地址」自己填。"));
	mp_btnDel->setMinimumSize(100, 30);
	mp_btnFanout->setMinimumSize(140, 30);
	mp_btnFanout->setToolTip(QString::fromLocal8Bit(
		"把当前 CPU 的条目应用到「同 CPU 序号的其余台」（CPU1 组 = FCC1/2/3 的 CPU1）。\n"
		"不跨 CPU 序号复制：CPU1 与 CPU2 跑的是控制律的不同部分。\n"
		"程序点不复制，每台按自己的条目重新推导。"));
	mp_btnValidate->setMinimumSize(100, 30);
	mp_btnSave->setMinimumSize(100, 30);
	toolLayout->addWidget(mp_btnAdd);
	toolLayout->addWidget(mp_btnDel);
	toolLayout->addWidget(mp_btnFanout);
	toolLayout->addStretch();
	toolLayout->addWidget(mp_btnValidate);
	toolLayout->addWidget(mp_btnSave);
	mainLayout->addLayout(toolLayout);

	// 运行参数
	mp_runParamGroup = new QGroupBox(QString::fromLocal8Bit("运行参数"), this);
	QHBoxLayout *runLayout = new QHBoxLayout(mp_runParamGroup);
	runLayout->setContentsMargins(10, 6, 10, 6);
	runLayout->setSpacing(8);

	QLabel *cpuLabel = new QLabel(QString::fromLocal8Bit("编辑CPU："));
	/* 用下拉而不是数字框：显示"CPU2（FCC2CPU1）"，省得用户再去查 2 是哪台。
	   itemData 存协议 cpuId，显示文本只是外壳。0~5（6/7 为 BFCC 预留，暂不放开）。 */
	mp_cpuCombo = new QComboBox();
	mp_cpuCombo->setMinimumWidth(160);
	mp_cpuCombo->setToolTip(QString::fromLocal8Bit(
		"每台 CPU 各一份配置；切换会把当前内容存住，不丢失。\n"
		"括号里是组播配置（Multicast_Configs.xml）里的完整名。"));
	refreshCpuCombo();

	QLabel *goLabel = new QLabel(QString::fromLocal8Bit("GO放行："));
	mp_goModeCombo = new QComboBox();
	// Q3（00c 清单）：GO 放行本期只用 auto（上电后第 autoGoCycle 拍自动放行）。
	// manual 需要界面上的手动放行入口，而"运行"按钮已换成"配置下发"，故不再提供 manual 选项。
	mp_goModeCombo->addItem(QString::fromLocal8Bit("自动"));
	mp_goModeCombo->setMinimumWidth(90);
	mp_goModeCombo->setEnabled(false);
	mp_goModeCombo->setToolTip(QString::fromLocal8Bit("本期固定为自动放行（上电后第 N 个控制周期）；手动放行需另行提供入口，暂不启用。"));

	QLabel *cycleLabel = new QLabel(QString::fromLocal8Bit("放行周期："));
	mp_autoGoCycleSpin = new QSpinBox();
	mp_autoGoCycleSpin->setRange(0, 1000000);
	mp_autoGoCycleSpin->setMinimumWidth(90);
	mp_autoGoCycleSpin->setToolTip(QString::fromLocal8Bit("0 = 上电后立即放行"));

	runLayout->addWidget(cpuLabel);
	runLayout->addWidget(mp_cpuCombo);
	runLayout->addWidget(goLabel);
	runLayout->addWidget(mp_goModeCombo);
	runLayout->addWidget(cycleLabel);
	runLayout->addWidget(mp_autoGoCycleSpin);
	runLayout->addStretch();
	mainLayout->addWidget(mp_runParamGroup);

	// 平台表的两个入口（编辑程序点 / 重新加载）都在 Ribbon「调试配置 → 平台表」组里，
	// 页内不再单独占一块地方。

	// 四组 Tab（套在分组框里，与旧界面"构型状态/同步配置/运行执行"的分区感一致）
	QGroupBox *group = new QGroupBox(QString::fromLocal8Bit("配置条目"), this);
	QVBoxLayout *groupLayout = new QVBoxLayout(group);
	groupLayout->setContentsMargins(10, 6, 10, 6);
	groupLayout->setSpacing(6);
	mp_tabWidget = new QTabWidget();
	groupLayout->addWidget(mp_tabWidget);
	mainLayout->addWidget(group, 1);

	// 配置预览（只读）：程序点改为自动推导后，这里是把推导结果摊开核对的地方。
	// 位置固定在页面底部——它随「当前编辑 CPU」变化，与逐 CPU 存盘的编辑模型一致；
	// 跨 CPU 的设备状态由同步调试页各自展示，不属于本页内容。
	// 00c Step 4：配置预览已移到外部（DcPreviewPanel），本页不再创建预览控件。
	// 数据由 configStore() / platformProfile() / cpuNames() 供出，变更走 signalPreviewDataChanged()。

	// 状态栏
	mp_statusLabel = new QLabel(QString::fromLocal8Bit("就绪"));
	mp_statusLabel->setMinimumHeight(28);
	mp_statusLabel->setContentsMargins(4, 0, 4, 0);
	mp_statusLabel->setWordWrap(true);
	mainLayout->addWidget(mp_statusLabel);

	// 初始化表格
	initTables();

	// 连接
	connect(mp_btnAdd, &QPushButton::clicked, this, &DebugConfigUI::slotAddRow);
	connect(mp_btnDel, &QPushButton::clicked, this, &DebugConfigUI::slotRemoveRow);
	connect(mp_btnFanout, &QPushButton::clicked, this, &DebugConfigUI::slotApplyToOtherCpus);
	connect(mp_btnValidate, &QPushButton::clicked, this, &DebugConfigUI::slotValidate);
	connect(mp_btnSave, &QPushButton::clicked, this, &DebugConfigUI::slotSave);

	// 编辑 CPU 切换（这一项不是"改配置"，不进 syncRunParamsToConfig）
	connect(mp_cpuCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int) {
			if (m_rebuilding)
			{
				return;		// 程序自己在拨控件，不是用户切换
			}
			switchEditingCpu(mp_cpuCombo->currentData().toInt());
		});

	// 其余运行参数改动 = 配置改动，作废上一次校验结论
	connect(mp_autoGoCycleSpin, QOverload<int>::of(&QSpinBox::valueChanged),
		this, [this](int) { syncRunParamsToConfig(); });
	connect(mp_goModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int) { updateGoCycleEnabled(); syncRunParamsToConfig(); });

	updateGoCycleEnabled();

	// 硬约束：没校验通过不允许保存
	/* R5：保存按钮保持可点击（点击时自动校验） */
}

DebugConfigUI::~DebugConfigUI()
{
}

void DebugConfigUI::initTables()
{
	/* 组别 1（points）不再有界面表：points[] 由 DcPointDerive 从三类条目 + 心跳推导。
	   数组仍按**组别编号**索引（0 空占位、1 留空），这样 kPpIdColumn/kSlotColumn/
	   kTypeColumn 这些常量表不用整体前移，减少错位风险。 */
	const char *tabNames[5] = {"", "", "变量采集", "常值写回", "波形注入"};
	const char *tabHints[5] = {
		"",
		"",
		"命中所属程序点时，把变量当前值打包回传。变量号决定槽位顺序，不可手改。",
		"在指定程序点把固定值写入变量；结束周期到后由前置段恢复原值。",
		"在指定程序点按拍递推波形写入目标变量；幅值直接按工程量输入（如 10、1.5，自动转 Q16.16）。"
	};

	for (int g = 2; g <= 4; g++)
	{
		const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(g);

		QStringList headers = columnHeadersCn(g);
		if (headers.size() != (int)cols.size())
		{
			// 兜底：中文表头与字段个数对不上时退回字段名，避免列错位
			headers.clear();
			for (size_t c = 0; c < cols.size(); c++)
			{
				// 注意：debugconfig 里是纯 C++ 的 std::string，MSVC 的窄字符串按执行字符集（GBK）存，
				// 必须用 fromLocal8Bit；用 fromStdString（按 UTF-8）会出现 "addr(◆◆)" 这种乱码。
				headers << QString::fromLocal8Bit(cols[c].c_str());
			}
		}

		QStandardItemModel *viewModel = new QStandardItemModel(0, (int)cols.size(), this);
		viewModel->setHorizontalHeaderLabels(headers);

		// 表头中文，但悬停能看到对应的字段名（排错/对文档时用）
		for (size_t c = 0; c < cols.size(); c++)
		{
			viewModel->setHeaderData((int)c, Qt::Horizontal,
				QString::fromLocal8Bit(cols[c].c_str()), Qt::ToolTipRole);
		}
		mp_viewModels[g] = viewModel;

		QTableView *table = new QTableView();
		table->setModel(viewModel);
		table->setSelectionBehavior(QAbstractItemView::SelectRows);
		table->setSelectionMode(QAbstractItemView::SingleSelection);
		table->horizontalHeader()->setStretchLastSection(true);
		table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
		table->horizontalHeader()->setDefaultSectionSize(110);		// 中文表头（4~6 字）放得下
		table->verticalHeader()->setDefaultSectionSize(28);
		table->setAlternatingRowColors(false);
		mp_tables[g] = table;
		mp_tabWidget->addTab(table, QString::fromLocal8Bit(tabNames[g]));
		mp_tabWidget->setTabToolTip(g - 2, QString::fromLocal8Bit(tabHints[g]));

		// 只读列：三组的 slot（编译期分配，界面上改不了）
		m_model.setAddrColumnReadOnly(g, kSlotColumn[g]);

		// 采集组再锁两列：varId 由程序按行自动编号（槽位按它升序分配，手改只会造出重复/跳号）；
		// cpuId 恒等于当前编辑 CPU（配置块逐 CPU 下发，填成别的 CPU 会让回填错位）
		if (g == 2)
		{
			m_model.setAddrColumnReadOnly(g, 0);
			m_model.setAddrColumnReadOnly(g, kSampleCpuIdColumn);
		}

		// ppId 列改下拉（候选由 refreshPpIdDelegates() 按推导结果填）
		{
			PpIdDelegate *delegate = new PpIdDelegate(table);
			mp_ppIdDelegates[g] = delegate;
			table->setItemDelegateForColumn(kPpIdColumn[g], delegate);

			// 类型列改下拉，选中后联动同行的宽度列；写回组还要联动目标值的解释方式；
			// 写回与波形组同样只允许 1/2/4 字节标量（不支持 f64 / array / struct）
			TypeWidthDelegate *typeDelegate = new TypeWidthDelegate(
				kWidthColumn[g], kValueColumn[g], (g == 3 || g == 4), table);
			mp_typeDelegates[g] = typeDelegate;
			table->setItemDelegateForColumn(kTypeColumn[g], typeDelegate);
		}

		// 结束周期列（常值写回 / 波形注入）：下拉选「一直有效」或直接输入正整数
		if (g == 3 || g == 4)
		{
			table->setItemDelegateForColumn(kEndCycleColumn[g], new EndCycleDelegate(table));
		}

		// 波形类型 / 注入方式列（波形注入）：中文下拉，不可手填
		if (g == 4)
		{
			WaveTypeDelegate *waveDelegate = new WaveTypeDelegate(waveMaxFreqHz(), table);
			mp_waveTypeDelegate = waveDelegate;
			table->setItemDelegateForColumn(kWaveTypeColumn, waveDelegate);
			table->setItemDelegateForColumn(kWaveInjectModeColumn, new InjectModeDelegate(table));
		}

		// 用户编辑 → 作废上一次校验结论
		connect(viewModel, &QStandardItemModel::itemChanged, this,
			[this](QStandardItem *) { markDirty(); });
	}
}

void DebugConfigUI::setConfig(const DebugConfig &cfg)
{
	m_allValidated = false;
	if (mp_btnSave != nullptr)
	{
		/* R5：保存按钮保持可点击（点击时自动校验） */
	}

	int cpuId = (int)cfg.cpuId;
	if (cpuId < 0 || cpuId > 5)
	{
		cpuId = 0;
	}

	DebugConfig copy = cfg;
	copy.cpuId = (uint8_t)cpuId;

	m_configs.insert(cpuId, copy);
	m_editingCpu = cpuId;
	refreshCpuCombo();		// 组播配置此时已加载，把"CPU0"补成"CPU0（FCC1CPU1）"
	loadCpuToTable(cpuId);
}

void DebugConfigUI::setConfigStore(const QMap<int, DebugConfig> &cfgMap, int currentCpu)
{
	m_allValidated = false;
	if (mp_btnSave != nullptr)
	{
		/* R5：保存按钮保持可点击（点击时自动校验） */
	}

	m_configs = cfgMap;

	// key 与 cfg.cpuId 对齐（文件名/键才是权威）
	for (auto it = m_configs.begin(); it != m_configs.end(); ++it)
	{
		it.value().cpuId = (uint8_t)it.key();
	}

	if (m_configs.isEmpty())
	{
		DebugConfig cfg;
		cfg.cpuId = 0;
		m_configs.insert(0, cfg);
	}

	if (!m_configs.contains(currentCpu))
	{
		currentCpu = m_configs.firstKey();
	}

	m_editingCpu = currentCpu;
	refreshCpuCombo();		// 组播配置此时已加载，把"CPU0"补成"CPU0（FCC1CPU1）"
	loadCpuToTable(currentCpu);
}

QMap<int, DebugConfig> DebugConfigUI::configStore()
{
	saveEditsToStore();
	return m_configs;
}

void DebugConfigUI::setPlatformProfile(const PlatformProfile &profile)
{
	m_profile = profile;
	if (mp_waveTypeDelegate != nullptr)
	{
		static_cast<WaveTypeDelegate *>(mp_waveTypeDelegate)->setMaxFreqHz(waveMaxFreqHz());
	}
	// R6：平台表变了，上一次校验结论作废
	m_allValidated = false;
	if (mp_btnSave != nullptr)
	{
		/* R5：保存按钮保持可点击（点击时自动校验） */
	}
}

void DebugConfigUI::setPlatformProfilePath(const QString &filePath)
{
	// 页内不再显示路径（入口在 Ribbon），只记下来给「重新加载平台表」和写回用
	m_profilePath = filePath;
}

void DebugConfigUI::slotReloadPlatformProfile()
{
	// R6：重新加载平台表 → 上一次校验结论作废（即使本次加载失败也不保留旧的"已校验"）
	m_allValidated = false;
	if (mp_btnSave != nullptr)
	{
		/* R5：保存按钮保持可点击（点击时自动校验） */
	}

	if (m_profilePath.isEmpty())
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("平台表路径未指定，无法加载"));
		return;
	}

	QFile file(m_profilePath);
	if (!file.open(QIODevice::ReadOnly))
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("平台表打不开：%1")
			.arg(QDir::toNativeSeparators(m_profilePath)));
		return;
	}
	const QByteArray data = file.readAll();
	file.close();

	PlatformProfile profile;
	std::vector<DcError> errors;
	parsePlatformProfile(QString::fromUtf8(data).toStdString(), profile, errors);
	m_profile = profile;
	if (mp_waveTypeDelegate != nullptr)
	{
		static_cast<WaveTypeDelegate *>(mp_waveTypeDelegate)->setMaxFreqHz(waveMaxFreqHz());
	}

	/* 平台表变了 → 每台 CPU 的 points[] 都要按新表重推（地址唯一来源是平台表）；
	   条目内容不动，但地址变了必须重新校验才能保存。 */
	for (auto it = m_configs.begin(); it != m_configs.end(); ++it)
	{
		std::vector<DcError> deriveErrs;
		dcApplyDerivedPoints(it.value(), m_profile, deriveErrs);
	}
	refreshPreview();
	/* R5：保存按钮保持可点击（点击时自动校验） */

	if (!profile.loaded)
	{
		mp_statusLabel->setText(QString::fromLocal8Bit(
			"平台表解析失败（%1 项问题），程序点地址未更新，请检查 XML").arg((int)errors.size()));
		return;
	}

	mp_statusLabel->setText(QString::fromLocal8Bit(
		"平台表已重新加载：%1 个程序点（%2 项提示），程序点地址已按新表重新推导，请重新校验")
		.arg((int)profile.points.size()).arg((int)errors.size()));
}

void DebugConfigUI::slotOpenPointTable()
{
	// 打开时带上当前 <Breakpoint limit>（0 = 未设定，对话框界面按 5 显示）
	PointTableEditor editor(m_profile.points, m_profile.breakpoint.limit, this);
	if (editor.exec() != QDialog::Accepted)
	{
		return;
	}

	QString errorText;
	const std::vector<ProfilePoint> points = editor.points();
	const uint32_t breakpointLimit = (uint32_t)editor.maxPointCount();
	if (!savePointsToProfileFile(points, breakpointLimit, &errorText))
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("程序点表写回失败：%1").arg(errorText));
		return;
	}

	// 写回成功 → 重新解析并按新表重新推导程序点地址（旧文件已备份为 .bak）
	slotReloadPlatformProfile();
	mp_statusLabel->setText(QString::fromLocal8Bit(
		"程序点表已写回 PlatformProfile.xml（旧文件存为 .bak）：%1 个程序点，最大程序点个数 %2，"
		"程序点地址已重新推导，请重新校验")
		.arg((int)points.size()).arg(breakpointLimit));
}

/* 把 <Breakpoint .../> 标签上的 limit 改成 N：provisional / note 等其余属性原样保留；
   原 XML 缺少 <Breakpoint> 标签时在 </PlatformProfile> 前自动补写一条。
   标签外的字节一律不动。 */
static QString rewriteBreakpointLimit(const QString &xml, uint32_t limit)
{
	const QString num = QString::number(limit);
	const int start = xml.indexOf(QLatin1String("<Breakpoint"));
	if (start >= 0)
	{
		const int tagEnd = xml.indexOf(QLatin1Char('>'), start);
		if (tagEnd < 0)
		{
			return xml;		// 标签不完整（非法 XML），不动
		}
		QString tag = xml.mid(start, tagEnd - start + 1);
		const QRegularExpression re(QString::fromLatin1("\\blimit\\s*=\\s*(\"[^\"]*\"|'[^']*')"));
		const QRegularExpressionMatch m = re.match(tag);
		if (m.hasMatch())
		{
			tag.replace(m.capturedStart(), m.capturedLength(),
						QString::fromLatin1("limit=\"%1\"").arg(num));
		}
		else
		{
			// 无 limit 属性：插到闭合的 "/>" 或 ">" 之前
			int insertAt = tag.size() - 1;
			if (insertAt > 0 && tag.at(insertAt - 1) == QLatin1Char('/'))
			{
				insertAt--;
			}
			tag.insert(insertAt, QString::fromLatin1(" limit=\"%1\"").arg(num));
		}
		return xml.left(start) + tag + xml.mid(tagEnd + 1);
	}

	// 无 <Breakpoint> 标签：在根标签结束前补写（provisional 保持从严的 true）
	const QString newTag = QString::fromLatin1("  <Breakpoint limit=\"%1\" provisional=\"true\"/>\n").arg(num);
	const int rootEnd = xml.lastIndexOf(QLatin1String("</PlatformProfile>"));
	if (rootEnd >= 0)
	{
		return xml.left(rootEnd) + newTag + xml.mid(rootEnd);
	}
	return xml + QLatin1Char('\n') + newTag;
}

bool DebugConfigUI::savePointsToProfileFile(const std::vector<ProfilePoint> &points, uint32_t breakpointLimit, QString *errorText)
{
	if (errorText != nullptr)
	{
		errorText->clear();
	}

	if (m_profilePath.isEmpty())
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("平台表路径未指定");
		}
		return false;
	}

	QFile inFile(m_profilePath);
	if (!inFile.open(QIODevice::ReadOnly))
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("打不开 %1").arg(QDir::toNativeSeparators(m_profilePath));
		}
		return false;
	}
	const QString text = QString::fromUtf8(inFile.readAll());
	inFile.close();

	const int begin = text.indexOf(QLatin1String("<Points"));
	const int end = text.indexOf(QLatin1String("</Points>"));
	if (begin < 0 || end < 0 || end < begin)
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("文件里找不到 <Points> 段");
		}
		return false;
	}

	const QString head = text.left(begin);
	const QString tail = text.mid(end + 9);		// "</Points>" 共 9 个字符

	// 原 <Points ...> 开始标签上的 provisional / note 原样保留
	const int tagEnd = text.indexOf(QLatin1Char('>'), begin);
	const QString pointsTag = (tagEnd > begin) ? text.mid(begin, tagEnd - begin + 1) : QString();
	QString provisional = tagAttr(pointsTag, QString::fromLatin1("provisional"));
	if (provisional.isEmpty())
	{
		provisional = QString::fromLatin1("true");
	}
	const QString pointsNote = tagAttr(pointsTag, QString::fromLatin1("note"));

	// 每个点的 note 按 id 保留（ProfilePoint 结构里没有这个字段）
	QMap<int, QString> notes;
	{
		const QString oldBlock = text.mid(begin, end - begin);
		const QRegularExpression re(QString::fromLatin1("id=\"(\\d+)\"[^>]*?note=\"([^\"]*)\""),
									QRegularExpression::DotMatchesEverythingOption);
		QRegularExpressionMatchIterator it = re.globalMatch(oldBlock);
		while (it.hasNext())
		{
			const QRegularExpressionMatch match = it.next();
			notes.insert(match.captured(1).toInt(), match.captured(2));
		}
	}

	// 生成新的 <Points> 块
	QString block;
	block += QString::fromLatin1("<Points count=\"%1\" provisional=\"%2\"")
		.arg((int)points.size())
		.arg(provisional);
	if (!pointsNote.isEmpty())
	{
		block += QString::fromLatin1(" note=\"%1\"").arg(pointsNote);
	}
	block += QString::fromLatin1(">\n\n");

	for (size_t i = 0; i < points.size(); i++)
	{
		const ProfilePoint &point = points[i];

		QString src = QString::fromLatin1(dcAddrSourceName(point.addrSource));
		if (src == QLatin1String("UNKNOWN"))
		{
			src = QString::fromLatin1("placeholder");	// 写回只认三态，否则下次解析报 BAD_VALUE
		}

		block += QString::fromLatin1("    <Point id=\"%1\" role=\"%2\" insnKind=\"%3\"\n"
									 "           desc=\"%4\"\n"
									 "           addr=\"%5\" addrSource=\"%6\"\n"
									 "           prio=\"%7\" enable=\"%8\"")
			.arg(point.ppId)
			.arg(xmlEscape(QString::fromUtf8(point.role.c_str())))
			.arg(xmlEscape(QString::fromUtf8(point.insnKind.c_str())))
			.arg(xmlEscape(QString::fromUtf8(point.desc.c_str())))
			.arg(formatAddr8(point.addr))
			.arg(src)
			.arg(point.prio)
			.arg(point.enable ? QString::fromLatin1("true") : QString::fromLatin1("false"));

		const QString note = notes.value((int)point.ppId);
		if (!note.isEmpty())
		{
			block += QString::fromLatin1(" note=\"%1\"").arg(note);
		}
		block += QString::fromLatin1("/>\n\n");
	}
	block += QString::fromLatin1("  </Points>");

	// 先备份，再整段替换（只动 <Points>...</Points> 与 <Breakpoint limit>，其余字节原样）
	const QString bakPath = m_profilePath + QString::fromLatin1(".bak");
	QFile::remove(bakPath);
	if (!QFile::copy(m_profilePath, bakPath))
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("备份失败（%1）").arg(QDir::toNativeSeparators(bakPath));
		}
		return false;
	}

	QFile outFile(m_profilePath);
	if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("写入失败，原文件已备份为 .bak");
		}
		return false;
	}
	// 同步写回「最大程序点个数」：<Breakpoint limit="N" .../>（保留原有 provisional 等属性）
	const QByteArray bytes = rewriteBreakpointLimit(head + block + tail, breakpointLimit).toUtf8();
	const qint64 written = outFile.write(bytes);
	outFile.close();

	if (written != bytes.size())
	{
		if (errorText != nullptr)
		{
			*errorText = QString::fromLocal8Bit("写入不完整，原文件已备份为 .bak");
		}
		return false;
	}
	return true;
}

DebugConfig DebugConfigUI::config()
{
	return readConfigFromTables();
}

void DebugConfigUI::loadCpuToTable(int cpuId)
{
	if (!m_configs.contains(cpuId))
	{
		DebugConfig cfg;
		cfg.cpuId = (uint8_t)cpuId;
		m_configs.insert(cpuId, cfg);
	}

	m_config = m_configs.value(cpuId);
	m_config.cpuId = (uint8_t)cpuId;

	m_errors.clear();
	m_warnings.clear();
	m_cellErrors.clear();
	m_parseFailed = false;
	m_model.clearErrors();

	/* points 没有界面表：直接从三类条目 + 心跳推导，覆盖掉配置里带的旧值
	   （旧值可能是更早的手工表，不能让它影响结果，见 DcPointDerive.h 第 2 条）。 */
	dcApplyDerivedPoints(m_config, m_profile, m_deriveErrors);
	m_configs.insert(cpuId, m_config);

	m_model.setItems(2, DebugConfigCodec::encodeSamples(m_config));
	m_model.setItems(3, DebugConfigCodec::encodeWrites(m_config));
	m_model.setItems(4, DebugConfigCodec::encodeWaves(m_config));

	for (int g = 2; g <= 4; g++)
	{
		rebuildTable(g);
	}

	// 运行参数控件跟着这一台走
	{
		const bool oldRebuilding = m_rebuilding;
		m_rebuilding = true;
		const int comboIndex = mp_cpuCombo->findData(cpuId);
		if (comboIndex >= 0)
		{
			mp_cpuCombo->setCurrentIndex(comboIndex);
		}
		mp_goModeCombo->setCurrentIndex(0);	// Q3：只有 auto 一项
		mp_autoGoCycleSpin->setValue((int)m_config.autoGoCycle);
		m_rebuilding = oldRebuilding;
	}
	updateGoCycleEnabled();

	// 推导出的程序点 + 槽位占用 + 地址门禁，一次性摊到预览区
	refreshPreview();

	/* R5：保存按钮保持可点击（点击时自动校验） */
	mp_statusLabel->setText(QString::fromLocal8Bit("CPU%1：采集 %2 / 写回 %3 / 波形 %4，尚未校验")
		.arg(cpuId)
		.arg((int)m_config.samples.size()).arg((int)m_config.writes.size())
		.arg((int)m_config.waves.size()));
}

void DebugConfigUI::rebuildTable(int group)
{
	QStandardItemModel *viewModel = mp_viewModels[group];
	if (viewModel == nullptr)
	{
		return;
	}

	const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(group);

	m_rebuilding = true;

	viewModel->removeRows(0, viewModel->rowCount());
	viewModel->setColumnCount((int)cols.size());

	const int rows = m_model.rowCount(group);
	for (int r = 0; r < rows; r++)
	{
		QList<QStandardItem *> items;
		for (size_t c = 0; c < cols.size(); c++)
		{
			QStandardItem *item = new QStandardItem(QString::fromStdString(m_model.cell(group, r, (int)c)));
			item->setEditable(!m_model.isCellReadOnly(group, r, (int)c));

			// 采集/写回/波形：类型列显示英文缩写（真值放 UserRole+1）
			if (group >= 2 && (int)c == kTypeColumn[group])
			{
				uint32_t typeValue = 0;
				DebugConfigCodec::strToU32(m_model.cell(group, r, (int)c), typeValue);
				item->setText(varTypeLabel(typeValue));
				item->setData((int)typeValue, kTypeValueRole);

				const uint8_t typeWidth = sit_type_width((uint8_t)typeValue);
				if (typeWidth > 0)
				{
					item->setToolTip(QString::fromLocal8Bit("type=%1（%2），宽度 %3 字节")
						.arg((int)typeValue).arg(varTypeLabel(typeValue)).arg((int)typeWidth));
				}
				else
				{
					item->setToolTip(QString::fromLocal8Bit("type=%1（%2），宽度需显式填写")
						.arg((int)typeValue).arg(varTypeLabel(typeValue)));
				}
			}

			// 宽度列：标量类型的宽度由类型唯一确定，直接只读（联动时自动填）
			if (group >= 2 && (int)c == kWidthColumn[group])
			{
				uint32_t typeValue = 0;
				DebugConfigCodec::strToU32(m_model.cell(group, r, kTypeColumn[group]), typeValue);
				if (varTypeIsScalar(typeValue))
				{
					item->setEditable(false);
					item->setToolTip(QString::fromLocal8Bit("由类型 %1 决定：%2 字节")
						.arg(varTypeLabel(typeValue)).arg((int)sit_type_width((uint8_t)typeValue)));
				}
				else
				{
					item->setToolTip(QString::fromLocal8Bit("array/struct 需要显式填宽度"));
				}
			}

			// 写回的目标值：按工程量输入，不再要求填 IEEE754 位模式
			if (group == 3 && (int)c == kValueColumn[3])
			{
				item->setToolTip(QString::fromLocal8Bit(
					"按变量类型填工程量：f32 直接写 1.5，整型写 -3，bool 写 true/false。\n"
					"以 0x 开头表示直接给位模式（高级用法，不做范围检查）。"));
			}

			/* 波形类型 / 注入方式（波形组）：中文显示，协议数字存 kEnumValueRole
			   （解码读 UserRole，不解析中文显示文本）。 */
			if (group == 4 && (int)c == kWaveTypeColumn)
			{
				uint32_t waveType = 0;
				if (DebugConfigCodec::strToU32(m_model.cell(group, r, (int)c), waveType))
				{
					item->setText(waveTypeLabel(waveType));
					item->setData((int)waveType, kEnumValueRole);
					item->setToolTip(QString::fromLocal8Bit(
						"波形类型：阶跃波（1）/ 三角波（2）/ 扫频正弦波（3）"));
				}
			}
			if (group == 4 && (int)c == kWaveInjectModeColumn)
			{
				uint32_t mode = 0;
				if (DebugConfigCodec::strToU32(m_model.cell(group, r, (int)c), mode))
				{
					item->setText(injectModeLabel(mode));
					item->setData((int)mode, kEnumValueRole);
					item->setToolTip(QString::fromLocal8Bit("注入方式：覆盖（0）/ 叠加（1）"));
				}
			}

			// 结束周期（写回 / 波形）：4294967295 统一显示「一直有效」，真值存 UserRole+3
			if (group >= 3 && (int)c == kEndCycleColumn[group])
			{
				uint32_t cycleValue = 0;
				if (DebugConfigCodec::strToU32(m_model.cell(group, r, (int)c), cycleValue))
				{
					item->setText(endCycleDisplayText(cycleValue));
					item->setData(QString::number(cycleValue), kEndCycleValueRole);
					item->setToolTip(cycleValue == DC_CYCLE_ALWAYS_VALID
						? QString::fromLocal8Bit(
							"「一直有效」（内部真值 4294967295）：本次试验期间一直生效；"
							"扫频正弦波不可选它（必须填有限结束周期）")
						: QString::fromLocal8Bit(
							"结束周期（闭区间含义：k ≤ 结束周期 时生效）；"
							"填 4294967295 或选「一直有效」即本次试验期间一直生效"));
				}
				else
				{
					item->setToolTip(QString::fromLocal8Bit("结束周期必须是正整数，或选「一直有效」"));
				}
			}

			// 波形幅值：工程量输入（自动与 Q16.16 互转），仍兼容 0x 原始位模式
			if (group == 4 && (int)c == kWaveAmpColumn)
			{
				item->setToolTip(QString::fromLocal8Bit(
					"按工程量输入幅值（如 10、1.5、-5），自动转 Q16.16 定点（×65536），\n"
					"允许范围：-32768 ~ 32767.9999（且不为 0）；以 0x 开头表示直接给原始 Q16.16 位模式。"));
			}

			// 采集组的 cpuId：显示完整名（真值存 UserRole+2），省得用户去查"CPU 2 是哪台"
			if (group == 2 && (int)c == kSampleCpuIdColumn)
			{
				uint32_t cpuValue = 0;
				DebugConfigCodec::strToU32(m_model.cell(group, r, (int)c), cpuValue);

				QString cpuName;
				const bool found = cpuFullNameOfConfig((int)cpuValue, cpuName);
				if (found)
				{
					item->setText(cpuName);
				}
				item->setData((int)cpuValue, kCpuValueRole);
				item->setToolTip(found
					? QString::fromLocal8Bit("协议 CPU 号 %1（%2）").arg((int)cpuValue).arg(cpuName)
					: QString::fromLocal8Bit("协议 CPU 号 %1；组播配置里查不到这台").arg((int)cpuValue));
			}

			items << item;
		}
		viewModel->appendRow(items);

		/* 波形组：先按波形类型设置频率格的只读/置灰样式（fillDefaults=false，不覆写用户已有输入），
		   再叠放红标错误底色与具体范围提示，避免红标或错误提示被冲掉。 */
		if (group == 4)
		{
			uint32_t waveType = 0;
			if (DebugConfigCodec::strToU32(m_model.cell(group, r, kWaveTypeColumn), waveType))
			{
				applyWaveFreqPolicy(viewModel, r, (int)waveType, false, waveMaxFreqHz());
			}
		}

		for (size_t c = 0; c < cols.size(); c++)
		{
			if (!cellIsError(group, r, (int)c))
			{
				continue;
			}
			QStandardItem *errItem = viewModel->item(r, (int)c);
			if (errItem == nullptr)
			{
				continue;
			}
			errItem->setBackground(QBrush(kErrorCellColor));
			errItem->setForeground(QBrush());
			const std::string errMsg = m_model.errorMessage(group, r, (int)c);
			errItem->setToolTip(!errMsg.empty()
				? QString::fromLocal8Bit(errMsg.c_str())
				: QString::fromLocal8Bit(
					"该单元格输入非法或为空（幅值请填 -32768 ~ 32767.9999 的工程量或 0x 位模式；"
					"周期请填正整数或「一直有效」；频率请填 1 ~ %1 Hz）").arg(waveMaxFreqHz()));
		}
	}

	m_rebuilding = false;

	/* ppId 下拉候选依赖推导结果（推导又依赖三张表），统一由 refreshPreview() 刷新，
	   这里不再单独刷一次——否则每次重建表都会白跑一遍推导。 */
}

void DebugConfigUI::syncTableToModel(int group)
{
	QStandardItemModel *viewModel = mp_viewModels[group];
	if (viewModel == nullptr)
	{
		return;
	}

	for (int r = 0; r < viewModel->rowCount(); r++)
	{
		for (int c = 0; c < viewModel->columnCount(); c++)
		{
			const QStandardItem *item = viewModel->item(r, c);
			if (item == nullptr)
			{
				continue;
			}

			// 类型列显示的是缩写，真值在 UserRole+1（不能拿显示文本去解码）
			if (group >= 2 && c == kTypeColumn[group])
			{
				const int typeValue = item->data(kTypeValueRole).toInt();
				m_model.setCell(group, r, c, DebugConfigCodec::u32ToStr((uint32_t)typeValue));
				continue;
			}

			// 采集组 cpuId 列显示的是完整名，真值在 UserRole+2
			if (group == 2 && c == kSampleCpuIdColumn)
			{
				const int cpuValue = item->data(kCpuValueRole).toInt();
				m_model.setCell(group, r, c, DebugConfigCodec::u32ToStr((uint32_t)cpuValue));
				continue;
			}

			// 波形组：波形类型 / 注入方式列显示中文，真值在 UserRole+4
			if (group == 4 && (c == kWaveTypeColumn || c == kWaveInjectModeColumn))
			{
				const QVariant enumValue = item->data(kEnumValueRole);
				if (enumValue.isValid())
				{
					m_model.setCell(group, r, c, DebugConfigCodec::u32ToStr((uint32_t)enumValue.toInt()));
				}
				else
				{
					m_model.setCell(group, r, c, item->text().trimmed().toStdString());
				}
				continue;
			}

			// 波形组：起始/终止频率被置灰时显示「—」，底层模型存 0；其余按单元格文本
			if (group == 4 && (c == kWaveFreqColumn || c == kWaveFreqEndColumn))
			{
				const QString text = item->text().trimmed();
				if (text == QString::fromLocal8Bit("—"))
				{
					m_model.setCell(group, r, c, "0");
				}
				else
				{
					m_model.setCell(group, r, c, text.toStdString());
				}
				continue;
			}

			// 结束周期列显示「一直有效」/十进制，真值在 UserRole+3；解析失败时退回单元格文本
			if (group >= 3 && c == kEndCycleColumn[group])
			{
				const QVariant endValue = item->data(kEndCycleValueRole);
				if (endValue.isValid())
				{
					m_model.setCell(group, r, c, endValue.toString().toStdString());
				}
				else
				{
					m_model.setCell(group, r, c, item->text().trimmed().toStdString());
				}
				continue;
			}

			m_model.setCell(group, r, c, item->text().toStdString());
		}
	}
}

void DebugConfigUI::clearHighlights()
{
	const bool oldRebuilding = m_rebuilding;
	m_rebuilding = true;

	for (int g = 2; g <= 4; g++)
	{
		QStandardItemModel *viewModel = mp_viewModels[g];
		if (viewModel == nullptr)
		{
			continue;
		}
		for (int r = 0; r < viewModel->rowCount(); r++)
		{
			for (int c = 0; c < viewModel->columnCount(); c++)
			{
				QStandardItem *item = viewModel->item(r, c);
				if (item != nullptr)
				{
					item->setBackground(QBrush());
					item->setForeground(QBrush());
					item->setToolTip(QString());
				}
			}

			// 波形组清红标后恢复禁用频率列的置灰样式与范围提示（不改用户输入）
			if (g == 4)
			{
				const QStandardItem *wtItem = viewModel->item(r, kWaveTypeColumn);
				if (wtItem != nullptr)
				{
					const QVariant enumVal = wtItem->data(kEnumValueRole);
					if (enumVal.isValid())
					{
						applyWaveFreqPolicy(viewModel, r, enumVal.toInt(), false, waveMaxFreqHz());
					}
				}
			}
		}
	}

	m_rebuilding = oldRebuilding;
}

void DebugConfigUI::markDirty()
{
	if (m_rebuilding)
	{
		return;		// 程序自己在填视图，不是用户编辑
	}

	m_errors.clear();
	m_warnings.clear();
	m_cellErrors.clear();
	m_parseFailed = false;
	m_model.clearErrors();
	clearHighlights();

	m_allValidated = false;		// R6：任何编辑/增删/扇出/运行参数改动都作废已校验状态
	/* R5：保存按钮保持可点击（点击时自动校验） */
	mp_statusLabel->setText(QString::fromLocal8Bit("CPU%1 已修改，尚未校验").arg(m_editingCpu));

	/* 引用关系一改，推导出的点表 / 槽位 / 门禁摘要都要跟着变。
	   refreshPreview 内部只同步模型（纯 C++ 的 setCell 不发 Qt 信号），不会递归回到这里。 */
	refreshPreview();
}

int DebugConfigUI::currentGroup() const
{
	if (mp_tabWidget == nullptr)
	{
		return 0;
	}
	const int index = mp_tabWidget->currentIndex();
	/* 三个 Tab 的 index 0/1/2 对应组别 2/3/4（组别 1 = points 已无界面表） */
	if (index < 0 || index > 2)
	{
		return 0;
	}
	return index + 2;
}

int DebugConfigUI::colForField(int group, const char *field) const
{
	if (field == nullptr || field[0] == '\0')
	{
		return -1;
	}

	const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(group);
	const std::string target(field);

	for (size_t c = 0; c < cols.size(); c++)
	{
		std::string name = cols[c];
		const size_t cut = name.find('(');		// "addr(只读)" -> "addr"、"slot(编译)" -> "slot"
		if (cut != std::string::npos)
		{
			name = name.substr(0, cut);
		}
		if (name == target)
		{
			return (int)c;
		}
	}

	// 兜底（忽略大小写、按后缀匹配）：校验器对波形组也报 field="width"，
	// 但那一列叫 "targetWidth"，精确匹配会落空，红标就标不上。
	for (size_t c = 0; c < cols.size(); c++)
	{
		std::string name = cols[c];
		const size_t cut = name.find('(');
		if (cut != std::string::npos)
		{
			name = name.substr(0, cut);
		}
		if (name.size() < target.size())
		{
			continue;
		}

		const size_t offset = name.size() - target.size();
		bool matched = true;
		for (size_t k = 0; k < target.size(); k++)
		{
			const int a = std::tolower((unsigned char)name[offset + k]);
			const int b = std::tolower((unsigned char)target[k]);
			if (a != b)
			{
				matched = false;
				break;
			}
		}
		if (matched)
		{
			return (int)c;
		}
	}
	return -1;
}

bool DebugConfigUI::cellIsError(int group, int row, int col) const
{
	if (m_model.hasError(group, row, col))
	{
		return true;
	}

	// 整行解析失败（col == -1）时该行每格都标红
	for (size_t i = 0; i < m_cellErrors.size(); i++)
	{
		if (m_cellErrors[i].group == group && m_cellErrors[i].row == row && m_cellErrors[i].col < 0)
		{
			return true;
		}
	}
	return false;
}

void DebugConfigUI::decodeTablesInto(DebugConfig &cfg)
{
	cfg = DebugConfig();
	cfg.cpuId = (uint8_t)m_editingCpu;
	cfg.goMode = DC_GO_AUTO;	// Q3：GO 只留 auto（下拉已锁定）
	cfg.autoGoCycle = (uint32_t)mp_autoGoCycleSpin->value();

	std::vector<int> badRows;
	decodeRows(&DebugConfigCodec::decodeSamples, rowsFromModel(2), cfg.samples, badRows);
	decodeRows(&DebugConfigCodec::decodeWrites, rowsFromModel(3), cfg.writes, badRows);
	decodeRows(&DebugConfigCodec::decodeWaves, rowsFromModel(4), cfg.waves, badRows);

	// points[] 一律推导：没有界面表，也没有第二个来源
	dcApplyDerivedPoints(cfg, m_profile, m_deriveErrors);
}

void DebugConfigUI::refreshPreview()
{
	/* 00c Step 4：预览控件已移到外部（同步调试页 + 调试配置页右栏各一个 DcPreviewPanel）。
	   本函数只负责：视图 -> 纯逻辑模型 -> 推导 points -> 更新 m_config 与门禁结论，
	   然后发 signalPreviewDataChanged，外部面板收到后自己 refresh()。 */
	for (int g = 2; g <= 4; ++g)
	{
		syncTableToModel(g);
	}

	DebugConfig cfg;
	decodeTablesInto(cfg);
	m_config = cfg;

	m_lastGate = evaluatePlatformGates(m_profile, cfg);
	refreshPpIdDelegates();

	emit signalPreviewDataChanged();
}

void DebugConfigUI::syncRunParamsToConfig()
{
	m_config.cpuId = (uint8_t)m_editingCpu;		// cpuId 由"当前编辑哪台"决定，不单独编辑
	m_config.goMode = DC_GO_AUTO;	// Q3：GO 只留 auto（下拉已锁定）
	m_config.autoGoCycle = (uint32_t)mp_autoGoCycleSpin->value();

	markDirty();	// m_rebuilding 置位时（loadCpuToTable 灌值）自动忽略
}

void DebugConfigUI::updateGoCycleEnabled()
{
	mp_autoGoCycleSpin->setEnabled(mp_goModeCombo->currentIndex() == 0);
}

void DebugConfigUI::revertCpuSpin()
{
	const bool oldRebuilding = m_rebuilding;
	m_rebuilding = true;
	const int comboIndex = mp_cpuCombo->findData(m_editingCpu);
	if (comboIndex >= 0)
	{
		mp_cpuCombo->setCurrentIndex(comboIndex);
	}
	m_rebuilding = oldRebuilding;
}

void DebugConfigUI::refreshCpuCombo()
{
	if (mp_cpuCombo == nullptr)
	{
		return;
	}

	/* 构造时 DataManager 可能还没加载组播配置，此时退化成只显示编号；
	   setConfigStore() 时还会再刷一次，那一次能拿到完整名。 */
	const int keepCpu = m_editingCpu;

	const bool oldRebuilding = m_rebuilding;
	m_rebuilding = true;
	mp_cpuCombo->clear();

	for (int cpu = 0; cpu <= 5; ++cpu)		// 6/7 为 BFCC 预留，暂不放开
	{
		QString name;
		const QString text = cpuFullNameOfConfig(cpu, name)
			? QString::fromLocal8Bit("CPU%1（%2）").arg(cpu).arg(name)
			: QString::fromLocal8Bit("CPU%1").arg(cpu);
		mp_cpuCombo->addItem(text, cpu);
	}

	const int comboIndex = mp_cpuCombo->findData(keepCpu);
	mp_cpuCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);

	m_rebuilding = oldRebuilding;
}

void DebugConfigUI::refreshPpIdDelegates()
{
	/* 候选 = **平台表里启用的程序点**，与"推导结果"无关。

	   这里曾经取推导结果（m_config.points），那是逻辑倒置：
	   推导集合 =「已经被引用的点 ∪ 心跳点」，而新增行的目的正是「建立引用」。
	   空配置时没有任何引用，只剩心跳点（PlatformProfile 的 CycleHeartbeat entry/exit），
	   于是下拉里只有 1 和 2 —— 用户根本没法把新行挂到 0/3/4 上。

	   平台表没加载时退化成推导结果：至少让已有的行还能显示自己的值。 */
	QStringList items;

	for (size_t i = 0; i < m_profile.points.size(); ++i)
	{
		if (!m_profile.points[i].enable)
		{
			continue;
		}
		items << QString::number((int)m_profile.points[i].ppId);
	}

	if (items.isEmpty())
	{
		for (size_t i = 0; i < m_config.points.size(); ++i)
		{
			items << QString::number((int)m_config.points[i].ppId);
		}
	}

	for (int g = 2; g <= 4; g++)
	{
		PpIdDelegate *delegate = static_cast<PpIdDelegate *>(mp_ppIdDelegates[g]);
		if (delegate != nullptr)
		{
			delegate->setItems(items);
		}
	}
}

void DebugConfigUI::saveEditsToStore()
{
	// 兜底同步：任何取值路径都先保证模型里是最新内容（正在编辑的单元格）
	for (int g = 2; g <= 4; g++)
	{
		syncTableToModel(g);
	}

	DebugConfig cfg = readConfigFromTables();
	cfg.cpuId = (uint8_t)m_editingCpu;

	m_config = cfg;
	m_configs.insert(m_editingCpu, cfg);
}

/* ------------------------------------------------------------------
 * 从 ELF 选变量（接 DcVarPickerDialog）
 * ------------------------------------------------------------------ */

bool DebugConfigUI::cpuFullNameOfConfig(int cpuId, QString &cpuFullName) const
{
	cpuFullName.clear();
	if (gp_dataManager == nullptr)
	{
		return false;
	}

	/* MulticastPortInfo.m_id 就是协议 CPU 号，m_cpuName 是 "FCC1CPU1" 这种完整名。
	   两者只能靠组播配置对起来，不能靠 m_cpuNameList 的下标猜（BFCC 的 id 有跳跃）。 */
	const QStringList &nameList = gp_dataManager->m_cpuNameList;
	for (int i = 0; i < nameList.size(); ++i)
	{
		MulticastPortInfo info;
		if (gp_dataManager->getCpuInfo(nameList.at(i), info) && (int)info.m_id == cpuId)
		{
			cpuFullName = nameList.at(i);
			return true;
		}
	}
	return false;
}

uint32_t DebugConfigUI::nextSampleVarId() const
{
	uint32_t maxId = 0;
	const int rowCount = m_model.rowCount(2);
	for (int r = 0; r < rowCount; ++r)
	{
		uint32_t id = 0;
		if (DebugConfigCodec::strToU32(m_model.cell(2, r, 0), id) && id > maxId)
		{
			maxId = id;
		}
	}
	return maxId + 1;
}

void DebugConfigUI::appendPickedVars(int group, const QList<DcPickedVar> &picked, uint8_t ppId)
{
	if (picked.isEmpty())
	{
		return;
	}

	/* 先把界面上的编辑落回模型，否则新行会按旧的行数插入，把用户刚改的内容挤乱 */
	syncTableToModel(group);

	/* 程序点由对话框选定后传进来，不再在这里"猜一个默认点"——
	   猜错的话（比如当前选中行是别的点）用户会得到一堆挂错位置的条目。 */
	const uint32_t ppIdValue = (uint32_t)ppId;

	uint32_t varId = (group == 2) ? nextSampleVarId() : 0;
	int added = 0;
	QStringList rejected;

	for (int i = 0; i < picked.size(); ++i)
	{
		const DcPickedVar &pickedVar = picked.at(i);

		DcVarSource src;
		src.name = pickedVar.varName.toStdString();
		src.elfTypeInt = pickedVar.elfTypeInt;
		src.reportedSize = pickedVar.reportedSize;
		src.isArray = pickedVar.isArray;
		src.isStruct = pickedVar.isStruct;
		src.isPointer = pickedVar.isPointer;
		src.isBitField = pickedVar.isBitField;
		src.arrayCount = pickedVar.arrayCount;

		DcVarMapped mapped;
		std::string why;
		const bool mappedOk = dcMapVarToSit(src, mapped, &why);

		/* 数组策略（2026-11-12）：整块数组**一条都不生成**，也不自动切片。
		   规则：数组只支持单个元素；要看全部元素请逐个添加（g_surface[0]、g_surface[1]…）。
		   正常路径下选数组时已强制输入下标，这里兜住"手工指定/旧配置"两种情况。 */
		if (pickedVar.isArray)
		{
			rejected << QString::fromLocal8Bit("%1（%2）")
				.arg(pickedVar.varName)
				.arg(QString::fromLocal8Bit("整块数组不允许，请按元素逐个添加（如 g_surface[0]）"));
			continue;
		}

		if (!mappedOk)
		{
			rejected << QString::fromLocal8Bit("%1（%2）")
				.arg(pickedVar.varName)
				.arg(QString::fromLocal8Bit(why.c_str()));
			continue;
		}

		DcRow row;
		if (group == 2)
		{
			row.cells.push_back(DebugConfigCodec::u32ToStr(varId++));
			row.cells.push_back(DebugConfigCodec::u32ToHex(pickedVar.addr));
			row.cells.push_back(pickedVar.varName.toStdString());	// 变量名：只存 XML
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.type));
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.width));
			row.cells.push_back(DebugConfigCodec::u32ToStr((uint32_t)m_editingCpu));	// 恒等于当前编辑 CPU
			row.cells.push_back(DebugConfigCodec::u32ToStr(ppIdValue));
			row.cells.push_back("0");			// slot：编译期分配
		}
		else if (group == 3)
		{
			row.cells.push_back(DebugConfigCodec::u32ToHex(pickedVar.addr));
			row.cells.push_back(pickedVar.varName.toStdString());
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.type));
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.width));
			row.cells.push_back("");			// targetValue：工程量由用户填，不替他想值
			row.cells.push_back("1");			// startCycle：默认 1
			row.cells.push_back(DebugConfigCodec::u32ToStr(DC_CYCLE_ALWAYS_VALID));	// endCycle：默认「一直有效」
			row.cells.push_back(DebugConfigCodec::u32ToStr(ppIdValue));
			row.cells.push_back("0");			// slot
		}
		else
		{
			/* 波形注入：选中的变量是"被注入的目标"。
			   类型/宽度进 targetType/targetWidth，地址进 targetAddr；
			   amp/freq 等由用户回表格填（freq 给 1，填 0 会被 WAVE_FREQ_INVALID 立刻拦住）。 */
			row.cells.push_back(DebugConfigCodec::u32ToStr((uint32_t)DC_WAVE_STEP));
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.type));
			row.cells.push_back(DebugConfigCodec::u32ToStr(mapped.width));
			row.cells.push_back("0");			// amp
			/* 波形默认阶跃波：阶跃波不使用频率参数，底层存 0（界面显示「—」）；
			   切到三角/扫频时由 applyWaveFreqPolicy 给默认值 */
			row.cells.push_back("0");			// freq：阶跃波不用，底层存 0
			row.cells.push_back("0");			// freqEnd：阶跃波不用，底层存 0
			row.cells.push_back("1");			// startCycle：默认 1
			row.cells.push_back(DebugConfigCodec::u32ToStr(DC_CYCLE_ALWAYS_VALID));	// endCycle：默认「一直有效」
			row.cells.push_back(DebugConfigCodec::u32ToHex(pickedVar.addr));
			row.cells.push_back(pickedVar.varName.toStdString());
			row.cells.push_back(DebugConfigCodec::u32ToStr((uint32_t)DC_INJECT_REPLACE));
			row.cells.push_back(DebugConfigCodec::u32ToStr(ppIdValue));
			row.cells.push_back("0");			// slot
		}

		m_model.addRow(group, row);
		++added;
	}

	rebuildTable(group);
	markDirty();

	QString groupName;
	switch (group)
	{
	case 2:		groupName = QString::fromLocal8Bit("变量采集"); break;
	case 3:		groupName = QString::fromLocal8Bit("常值写回"); break;
	default:	groupName = QString::fromLocal8Bit("波形注入"); break;
	}

	QString message = QString::fromLocal8Bit("已加入 %1 条到「%2」").arg(added).arg(groupName);
	if (!rejected.isEmpty())
	{
		message += QString::fromLocal8Bit("；未加入 %1 条：%2")
			.arg(rejected.size()).arg(rejected.join(QString::fromLocal8Bit("，")));
	}
	if (group == 3 && added > 0)
	{
		message += QString::fromLocal8Bit("。起始周期默认 1、结束周期默认「一直有效」，请按需补填目标值与周期");
	}
	if (group == 4 && added > 0)
	{
		message += QString::fromLocal8Bit(
			"。起始周期默认 1、结束周期默认「一直有效」，请补填幅值与频率（扫频正弦波须填有限结束周期）");
	}
	mp_statusLabel->setText(message);
}

/* ------------------------------------------------------------------
 * 多 CPU 扇出（第 5 步）
 * ------------------------------------------------------------------ */

QList<int> DebugConfigUI::cpuGroupMembers(int cpuId) const
{
	QList<int> members;

	QString selfName;
	if (!cpuFullNameOfConfig(cpuId, selfName))
	{
		return members;		// 组播配置没加载，无从判断分组
	}

	const int selfIndex = dcCpuIndexFromName(selfName.toStdString());
	if (selfIndex < 0)
	{
		return members;		// 名字里没有 CPU 序号
	}

	/* 0~5 与 refreshCpuCombo() 的范围保持一致；6/7 是 BFCC 预留，配置页没放开，
	   即使同组也不该被这里覆盖。 */
	for (int cpu = 0; cpu <= 5; ++cpu)
	{
		QString name;
		if (!cpuFullNameOfConfig(cpu, name))
		{
			continue;
		}
		if (dcCpuIndexFromName(name.toStdString()) == selfIndex)
		{
			members << cpu;
		}
	}

	return members;
}

void DebugConfigUI::slotApplyToOtherCpus()
{
	/* 先把表格里的编辑存住（未校验也留），否则复制出去的会是旧内容 */
	saveEditsToStore();

	const int srcCpu = m_editingCpu;
	QString srcName;
	if (!cpuFullNameOfConfig(srcCpu, srcName))
	{
		mp_statusLabel->setText(QString::fromLocal8Bit(
			"取不到 CPU%1 的完整名（组播配置未加载），无法判断它属于哪一组").arg(srcCpu));
		return;
	}

	const QList<int> members = cpuGroupMembers(srcCpu);
	if (members.size() <= 1)
	{
		mp_statusLabel->setText(QString::fromLocal8Bit(
			"CPU%1（%2）所在组没有其他机器可覆盖").arg(srcCpu).arg(srcName));
		return;
	}

	const DebugConfig srcCfg = m_configs.value(srcCpu);

	/* 候选 = 同 CPU 序号的其余台。跨序号不列出来：两组跑的是控制律的不同部分，
	   复制过去必然错，所以那几台连勾选的资格都没有。 */
	QList<FanoutCandidate> cands;
	for (int i = 0; i < members.size(); ++i)
	{
		const int cpu = members.at(i);
		if (cpu == srcCpu)
		{
			continue;
		}

		QString name;
		cpuFullNameOfConfig(cpu, name);

		/* 内存里没有这台的配置就按空配置比 —— 覆盖后它就是源的内容 */
		const DebugConfig dstCfg = m_configs.contains(cpu) ? m_configs.value(cpu) : DebugConfig();
		const DcConfigDiff diff = dcDiffConfig(srcCfg, dstCfg);

		FanoutCandidate cand;
		cand.cpuId = cpu;
		cand.name = name;
		cand.differs = diff.hasDifference();
		cand.diffSummary = cand.differs
			? QString::fromLocal8Bit(diff.summaryText().c_str())
			: QString::fromLocal8Bit("与当前相同");
		cands << cand;
	}

	const int selfIndex = dcCpuIndexFromName(srcName.toStdString());
	const QString groupLabel = QString::fromLocal8Bit("CPU%1 组").arg(selfIndex);
	const QString headline = QString::fromLocal8Bit(
		"把 CPU%1（%2）的配置应用到 %3 的哪些台？默认全选，可逐台取消。")
		.arg(srcCpu).arg(srcName).arg(groupLabel);

	/* 默认全选（保持"一次扇到全组"的用法），但允许只勾其中几台 */
	const QList<int> targets = pickFanoutTargets(this, headline, cands);
	if (targets.isEmpty())
	{
		return;		// 取消，或一台都没勾
	}

	int diffCpus = 0;
	for (int i = 0; i < cands.size(); ++i)
	{
		if (cands.at(i).differs && targets.contains(cands.at(i).cpuId))
		{
			++diffCpus;
		}
	}

	int applied = 0;
	for (int i = 0; i < targets.size(); ++i)
	{
		const int cpu = targets.at(i);
		DebugConfig &dst = m_configs[cpu];

		dcFanoutConfig(srcCfg, cpu, dst);

		/* 条目换了，points[] 必须跟着重推（dcFanoutConfig 故意不动它） */
		std::vector<DcError> deriveErrs;
		dcApplyDerivedPoints(dst, m_profile, deriveErrs);
		++applied;
	}

	/* 覆盖算"改配置"：作废上一次校验结论。markDirty 会改写状态栏，所以先调它再写提示。 */
	markDirty();

	const int skipped = (int)cands.size() - applied;
	QString text = QString::fromLocal8Bit(
		"已把 CPU%1 的配置应用到 %2 的 %3 台（其中 %4 台原有内容不同）")
		.arg(srcCpu).arg(groupLabel).arg(applied).arg(diffCpus);
	if (skipped > 0)
	{
		text += QString::fromLocal8Bit("；同组另 %1 台未改动").arg(skipped);
	}
	text += QString::fromLocal8Bit("：请重新校验后再保存");
	mp_statusLabel->setText(text);
}


void DebugConfigUI::switchEditingCpu(int cpuId)
{
	if (cpuId == m_editingCpu)
	{
		return;
	}
	if (cpuId < 0 || cpuId > 5)
	{
		revertCpuSpin();
		return;
	}

	/* R6：仅当切换前已校验、且目标 CPU 本来就在已校验的 m_configs 里时，才允许"纯查看"保持已校验；
	   否则（切到一台尚未纳入校验的新 CPU）切换会新建配置，必须作废。 */
	const bool keepValidated = m_allValidated && m_configs.contains(cpuId);

	// 先看当前表格有没有填错的行：有就拒绝切换（否则保存会把坏行丢掉）
	for (int g = 2; g <= 4; g++)
	{
		syncTableToModel(g);
	}
	const DebugConfig current = readConfigFromTables();		// 顺带填 m_cellErrors / m_parseFailed

	if (m_parseFailed)
	{
		m_allValidated = false;
		/* R5：保存按钮保持可点击（点击时自动校验） */
		paintErrors();		// 把坏行标红，让用户看到是哪几行
		mp_statusLabel->setText(QString::fromLocal8Bit("CPU%1 有 %2 行填错（已标红），先修正再切换 CPU")
			.arg(m_editingCpu).arg((int)m_cellErrors.size()));
		revertCpuSpin();
		return;
	}

	// 未校验也先把内容留住，切回来不丢
	DebugConfig keep = current;
	keep.cpuId = (uint8_t)m_editingCpu;
	m_configs.insert(m_editingCpu, keep);

	m_editingCpu = cpuId;
	loadCpuToTable(cpuId);		// 内部会把保存按钮置灰、状态栏写成"尚未校验"

	if (keepValidated)
	{
		/* R6：已校验状态下单纯切到另一台已校验的 CPU 查看（未触发编辑、当前表无解析错）：
		   保持已校验标志与保存按钮可用，不因"纯查看"破坏下发门控。 */
		m_allValidated = true;
		mp_btnSave->setEnabled(true);
		mp_statusLabel->setText(QString::fromLocal8Bit(
			"已切换到 CPU%1（仅查看，未修改）：全部 %2 台 CPU 配置仍为已校验状态，可直接保存或下发")
			.arg(cpuId).arg(m_configs.size()));
	}
	else
	{
		m_allValidated = false;
	}
}

uint32_t DebugConfigUI::waveMaxFreqHz() const
{
	uint32_t nyquistHz = (m_profile.timing.cycleUs > 0u)
		? (500000u / m_profile.timing.cycleUs) : 50u;
	return (nyquistHz == 0u) ? 1u : nyquistHz;
}

QString DebugConfigUI::formatErrorText(const DcError &err) const
{
	const uint32_t maxHz = waveMaxFreqHz();
	const uint32_t cycleUs = (m_profile.timing.cycleUs > 0u) ? m_profile.timing.cycleUs : 10000u;
	const double cycleMs = (double)cycleUs / 1000.0;

	switch (err.code)
	{
	case DC_E_WAVE_FREQ_INVALID:
		return QString::fromLocal8Bit(
			"频率超限或非法（当前控制周期 %1 ms，允许范围 1 ~ %2 Hz；扫频终止频率须与起始频率不同；阶跃波不使用频率）")
			.arg(QString::number(cycleMs, 'g', 4))
			.arg(maxHz);
	case DC_E_WAVE_AMP_ZERO:
		return QString::fromLocal8Bit(
			"波形幅值不能为 0（工程量允许范围：-32768 ~ 32767.9999，且不为 0）");
	case DC_E_CYCLE_WINDOW_INVALID:
		return QString::fromLocal8Bit(
			"周期区间非法（起始周期须 >= 1，且起始周期 <= 结束周期；结束周期可填正整数或选「一直有效」）");
	case DC_E_SWEEP_ENDCYCLE_INFINITE:
		return QString::fromLocal8Bit(
			"扫频正弦波必须填写有限的结束周期（例如 1000），不能选「一直有效」");
	case DC_E_PP_OVER_BP_LIMIT:
		if (m_profile.breakpoint.limit > 0u)
		{
			return QString::fromLocal8Bit("%1（当前上限 %2 个）")
				.arg(QString::fromLocal8Bit(dcErrorText(err.code)))
				.arg(m_profile.breakpoint.limit);
		}
		return QString::fromLocal8Bit(dcErrorText(err.code));
	default:
		return QString::fromLocal8Bit(dcErrorText(err.code));
	}
}

bool DebugConfigUI::validateConfig(const DebugConfig &cfg,
								   std::vector<DcError> &errors,
								   std::vector<DcError> &warnings) const
{
	errors.clear();
	warnings.clear();

	// 条目自查（03 号文 3.1.2 / 5.7.3）；H-P2-2 按平台周期计算奈奎斯特上限
	DcValidateOptions options;
	options.maxWaveFreqHz = waveMaxFreqHz();
	errors = validateDebugConfig(cfg, options);

	// 平台门禁（U08：地址门禁 + 时序拟定提示），提示项不阻断
	const DcGateResult gate = evaluatePlatformGates(m_profile, cfg);
	errors.insert(errors.end(), gate.errors.begin(), gate.errors.end());
	warnings = gate.warnings;

	return errors.empty() && gate.canBuildConfig();
}

void DebugConfigUI::paintErrors()
{
	// 能定位到单元格的错误 → 交给模型；组别=GENERAL 的只进文字摘要
	for (size_t i = 0; i < m_errors.size(); i++)
	{
		const DcError &err = m_errors[i];
		if (err.group < DC_GROUP_POINTS || err.group > DC_GROUP_WAVES || err.index < 0)
		{
			continue;
		}

		DcCellError cell;
		cell.group = (int)err.group;
		cell.row = err.index;
		cell.col = colForField((int)err.group, err.field);
		cell.message = formatErrorText(err).toLocal8Bit().toStdString();
		m_model.addError(cell);
	}

	for (int g = 2; g <= 4; g++)
	{
		rebuildTable(g);
	}
}

void DebugConfigUI::appendParseErrors(int group, const std::vector<int> &badRows)
{
	for (size_t i = 0; i < badRows.size(); i++)
	{
		DcCellError cell;
		cell.group = group;
		cell.row = badRows[i];
		cell.col = -1;		// 整行：定位不到唯一列时按行提示
		cell.message = "row parse failed";
		m_cellErrors.push_back(cell);
		m_parseFailed = true;
	}
}

void DebugConfigUI::slotAddRow()
{
	const int group = currentGroup();
	if (group < 2)
	{
		return;
	}

	/* 新增一行 = 先选程序点，再选变量（波形选的是注入目标）。
	   不再"先加空行、再去 ppId 列双击"——程序点是一行的第一个决策；
	   而且原来那个下拉里只有编号、看不到地址，很容易挂错点。 */
	QString cpuFullName;
	if (!cpuFullNameOfConfig(m_editingCpu, cpuFullName))
	{
		mp_statusLabel->setText(QString::fromLocal8Bit(
			"取不到 CPU%1 的完整名（组播配置未加载？），无法定位它用哪份 ELF").arg(m_editingCpu));
		return;
	}

	/* 先把已有编辑同步进模型：对话框确定后要按当前行数追加，模型不能落后 */
	for (int g = 2; g <= 4; ++g)
	{
		syncTableToModel(g);
	}

	QString elfBaseName;
	firstElfBaseName(cpuFullName, elfBaseName);		// 没有就算了：对话框里仍可"手工指定地址"

	DcVarPickerDialog dialog(cpuFullName, elfBaseName, m_profile.points, group, this);
	if (dialog.exec() != QDialog::Accepted)
	{
		return;		// 取消 → 一行都不加（不制造空行）
	}

	const uint8_t ppId = dialog.selectedPpId();
	if (dialog.manualAddr())
	{
		appendEmptyRow(group, ppId);
		return;
	}
	appendPickedVars(group, dialog.pickedVars(), ppId);
}

void DebugConfigUI::appendEmptyRow(int group, uint8_t ppId)
{
	if (group < 2 || group > 4)
	{
		return;
	}

	syncTableToModel(group);

	// 新行给默认值，让用户直接看到该填成什么格式（留空反而会被当成解析失败）
	const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(group);
	DcRow row;
	row.cells.resize(cols.size());
	for (size_t c = 0; c < cols.size(); c++)
	{
		if (cols[c].find("addr") != std::string::npos)
		{
			row.cells[c] = "0x0";
		}
		else if (cols[c] == "varName")
		{
			row.cells[c] = "";		// 手工地址本来就没有变量名
		}
		else
		{
			row.cells[c] = "0";
		}
	}

	// 采集组：变量号接着现有最大值往下编；cpuId 恒为当前编辑的这台
	if (group == 2)
	{
		row.cells[0] = DebugConfigCodec::u32ToStr(nextSampleVarId());
		row.cells[kSampleCpuIdColumn] = DebugConfigCodec::u32ToStr((uint32_t)m_editingCpu);
	}

	// 类型默认 u8、宽度默认 1：标量类型自洽，避免一新增行就报 TYPE_WIDTH_MISMATCH
	row.cells[kTypeColumn[group]] = DebugConfigCodec::u32ToStr((uint32_t)SIT_TYPE_U8);
	row.cells[kWidthColumn[group]] = "1";

	// 波形：默认阶跃波 + 覆盖；频率默认 0（阶跃波不使用频率参数，界面显示「—」）
	if (group == 4)
	{
		row.cells[kWaveTypeColumn] = DebugConfigCodec::u32ToStr((uint32_t)DC_WAVE_STEP);
		row.cells[kWaveInjectModeColumn] = DebugConfigCodec::u32ToStr((uint32_t)DC_INJECT_REPLACE);
	}

	// 写回 / 波形：起始周期默认 1，结束周期默认「一直有效」（真值 4294967295）
	if (group == 3 || group == 4)
	{
		row.cells[kStartCycleColumn[group]] = "1";
		row.cells[kEndCycleColumn[group]] = DebugConfigCodec::u32ToStr(DC_CYCLE_ALWAYS_VALID);
	}

	// 程序点由对话框选定，不再"猜一个默认点"
	row.cells[kPpIdColumn[group]] = DebugConfigCodec::u32ToStr((uint32_t)ppId);

	if (!m_model.addRow(group, row))
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("新增行失败"));
		return;
	}

	rebuildTable(group);
	markDirty();		// 顺带刷新预览（推导出的点表 / 槽位 / 门禁摘要）

	QStandardItemModel *viewModel = mp_viewModels[group];
	if (viewModel != nullptr && viewModel->rowCount() > 0)
	{
		const QModelIndex index = viewModel->index(viewModel->rowCount() - 1, 0);
		mp_tables[group]->setCurrentIndex(index);
		mp_tables[group]->scrollToBottom();
	}

	const QString cycleNote = (group == 3 || group == 4)
		? QString::fromLocal8Bit("（起始周期默认 1，结束周期默认「一直有效」）")
		: QString();
	mp_statusLabel->setText(QString::fromLocal8Bit(
		"已在程序点 %1 下新增一行（地址为空）：请填写地址、类型与宽度%2")
		.arg((int)ppId).arg(cycleNote));
}

bool DebugConfigUI::firstElfBaseName(const QString &cpuFullName, QString &elfName) const
{
	elfName.clear();

	ElfDataManager *manager = ElfDataManager::getInstance();
	const QHash<QString, ElfDataProc *> map = manager->m_elfFileDataProcMap.value(cpuFullName);

	QStringList names;
	for (auto it = map.constBegin(); it != map.constEnd(); ++it)
	{
		names << it.key();
	}
	if (names.isEmpty())
	{
		return false;
	}

	names.sort();
	elfName = names.first();
	return true;
}

void DebugConfigUI::slotRemoveRow()
{
	const int group = currentGroup();
	if (group == 0)
	{
		return;
	}

	QStandardItemModel *viewModel = mp_viewModels[group];
	if (viewModel == nullptr || mp_tables[group]->selectionModel() == nullptr)
	{
		return;
	}

	const QModelIndexList selected = mp_tables[group]->selectionModel()->selectedRows();
	if (selected.isEmpty())
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("请先选中要删除的行"));
		return;
	}

	// 删之前先把视图同步回模型，否则刚编辑过的内容会丢
	syncTableToModel(group);
	m_model.removeRow(group, selected.first().row());
	rebuildTable(group);
	markDirty();
}

void DebugConfigUI::slotValidate()
{
	applyValidation();
}

bool DebugConfigUI::applyValidation()
{
	// 1. 表格 → 模型 → 当前 CPU 的配置
	for (int g = 2; g <= 4; g++)
	{
		syncTableToModel(g);
	}

	m_model.clearErrors();
	m_errors.clear();
	m_warnings.clear();

	// 读回时顺带按当前平台表推导 points[]（填 m_cellErrors / m_parseFailed / m_deriveErrors）
	const DebugConfig current = readConfigFromTables();
	m_config = current;
	m_configs.insert(m_editingCpu, current);

	// 2. 当前 CPU 有坏行：坏行已被跳过，不能拿去保存
	if (m_parseFailed)
	{
		m_allValidated = false;
		paintErrors();
		/* R5：保存按钮保持可点击（点击时自动校验） */
		mp_statusLabel->setText(QString::fromLocal8Bit("CPU%1 有 %2 行填错（已标红），无法保存")
			.arg(m_editingCpu).arg((int)m_cellErrors.size()));
		return false;
	}

	// 3. 逐台校验：每台 CPU 各一份配置，不能只看当前这台
	int failedCpu = -1;
	std::vector<DcError> failedErrors;
	std::vector<DcError> failedWarnings;

	for (auto it = m_configs.begin(); it != m_configs.end(); ++it)
	{
		std::vector<DcError> errs;
		std::vector<DcError> warns;

		/* 每台都按**当前**平台表重推 points[]：否则"平台表改了地址但没切过那台 CPU"
		   会拿旧地址通过校验。顺带拿到推导期错误（超硬件断点上限）。 */
		std::vector<DcError> deriveErrs;
		dcApplyDerivedPoints(it.value(), m_profile, deriveErrs);

		if (!validateConfig(it.value(), errs, warns) || !deriveErrs.empty())
		{
			failedCpu = it.key();
			errs.insert(errs.end(), deriveErrs.begin(), deriveErrs.end());
			failedErrors.swap(errs);
			failedWarnings.swap(warns);
			break;
		}
	}

	if (failedCpu >= 0)
	{
		// 出错的那台不是当前这台就切过去，否则用户看不到错在哪
		if (failedCpu != m_editingCpu)
		{
			m_editingCpu = failedCpu;
			loadCpuToTable(failedCpu);
		}

		m_errors = failedErrors;
		m_warnings = failedWarnings;
		paintErrors();

		const int total = (int)m_errors.size();
		QString text = QString::fromLocal8Bit("CPU%1 校验未通过，共 %2 项：").arg(m_editingCpu).arg(total);
		const int showCount = (total < 3) ? total : 3;
		for (int i = 0; i < showCount; i++)
		{
			text += QString::fromLocal8Bit("\n · %1").arg(formatErrorText(m_errors[i]));
		}
		if (total > showCount)
		{
			text += QString::fromLocal8Bit("\n（其余 %1 项见红标单元格）").arg(total - showCount);
		}
		mp_statusLabel->setText(text);
		m_allValidated = false;
		/* R5：保存按钮保持可点击（点击时自动校验） */
		return false;
	}

	// 4. 全部通过
	for (int g = 2; g <= 4; g++)
	{
		rebuildTable(g);
	}
	m_allValidated = true;
	mp_btnSave->setEnabled(true);

	m_lastGate = evaluatePlatformGates(m_profile, m_config);
	refreshPreview();		// 预览与最后一次校验结论对齐

	QString text = QString::fromLocal8Bit("校验通过：共 %1 台 CPU（当前 CPU%2），可以保存")
		.arg(m_configs.size()).arg(m_editingCpu);
	if (!m_warnings.empty())
	{
		text += QString::fromLocal8Bit("；提示 %1 项（%2）")
			.arg((int)m_warnings.size())
			.arg(QString::fromLocal8Bit(dcErrorText(m_warnings[0].code)));
	}
	mp_statusLabel->setText(text);
	return true;
}

bool DebugConfigUI::validateAll(QString *errorSummaryOut)
{
	const bool ok = applyValidation();
	if (!ok && errorSummaryOut != nullptr)
	{
		QString summary = errorSummary();
		if (summary.trimmed().isEmpty() && mp_statusLabel != nullptr)
		{
			summary = mp_statusLabel->text();
		}
		*errorSummaryOut = summary;
	}
	return ok;
}

bool DebugConfigUI::isValidated() const
{
	/* 已校验 = applyValidation() 对全部 CPU 通过 且 界面没有尚未同步的编辑。
	   只要用户改过任何一格（itemChanged -> markDirty）或正在编辑器里改而未提交
	   （viewHasUnsavedEdits 检测到视图与模型不一致），一律视为未校验。 */
	return m_allValidated && !viewHasUnsavedEdits();
}

bool DebugConfigUI::viewHasUnsavedEdits() const
{
	for (int g = 2; g <= 4; ++g)
	{
		QStandardItemModel *viewModel = mp_viewModels[g];
		if (viewModel == nullptr)
		{
			continue;
		}
		const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(g);
		if (viewModel->rowCount() != m_model.rowCount(g)
			|| viewModel->columnCount() != (int)cols.size())
		{
			return true;
		}

		for (int r = 0; r < viewModel->rowCount(); ++r)
		{
			for (int c = 0; c < viewModel->columnCount(); ++c)
			{
				const QStandardItem *item = viewModel->item(r, c);
				if (item == nullptr)
				{
					continue;
				}

				// 与 syncTableToModel() 同一套映射：显示文本可能被汉化/替换，真值在 UserRole 里
				std::string value;
				if (g >= 2 && c == kTypeColumn[g])
				{
					value = DebugConfigCodec::u32ToStr((uint32_t)item->data(kTypeValueRole).toInt());
				}
				else if (g == 2 && c == kSampleCpuIdColumn)
				{
					value = DebugConfigCodec::u32ToStr((uint32_t)item->data(kCpuValueRole).toInt());
				}
				else if (g == 4 && (c == kWaveTypeColumn || c == kWaveInjectModeColumn))
				{
					const QVariant enumValue = item->data(kEnumValueRole);
					value = enumValue.isValid()
						? DebugConfigCodec::u32ToStr((uint32_t)enumValue.toInt())
						: item->text().trimmed().toStdString();
				}
				else if (g == 4 && (c == kWaveFreqColumn || c == kWaveFreqEndColumn))
				{
					const QString t = item->text().trimmed();
					value = (t == QString::fromLocal8Bit("—")) ? std::string("0") : t.toStdString();
				}
				else if (g >= 3 && c == kEndCycleColumn[g])
				{
					const QVariant endValue = item->data(kEndCycleValueRole);
					value = endValue.isValid()
						? endValue.toString().toStdString()
						: item->text().trimmed().toStdString();
				}
				else
				{
					value = item->text().toStdString();
				}

				if (value != m_model.cell(g, r, c))
				{
					return true;
				}
			}
		}
	}
	return false;
}

QString DebugConfigUI::errorSummary() const
{
	QString text = QString::fromLocal8Bit("CPU%1：").arg(m_editingCpu);

	for (size_t i = 0; i < m_errors.size(); i++)
	{
		const DcError &err = m_errors[i];
		if (i > 0)
		{
			text += QLatin1String("\n");
		}
		text += QString::fromLocal8Bit("%1[%2].%3：%4")
			.arg(QString::fromLocal8Bit(dcGroupName(err.group)))
			.arg(err.index)
			.arg(QString::fromLatin1(err.field != nullptr ? err.field : ""))
			.arg(formatErrorText(err));
	}

	for (size_t i = 0; i < m_cellErrors.size(); i++)
	{
		if (!text.isEmpty())
		{
			text += QLatin1String("\n");
		}
		text += QString::fromLocal8Bit("%1[%2] 行内有非法或空值")
			.arg(QString::fromLocal8Bit(dcGroupName((DcGroup)m_cellErrors[i].group)))
			.arg(m_cellErrors[i].row);
	}

	return text;
}

void DebugConfigUI::slotSave()
{
	// R5：保存前自动校验一次（界面上可能刚改过）；不通过则弹窗列明错误并定位到出错 CPU/单元格
	if (!applyValidation())
	{
		const QString summary = errorSummary();
		emit signalValidationFailed(summary);
		QMessageBox::warning(this, QString::fromLocal8Bit("保存失败"),
			QString::fromLocal8Bit("当前调试配置未通过校验，未写入任何文件。\n已自动定位到出错 CPU 并标红单元格：\n\n%1")
				.arg(summary));
		return;
	}

	saveEditsToStore();
	m_config = m_configs.value(m_editingCpu);

	emit signalConfigSaved(m_config);
	emit signalAllConfigsSaved(m_configs);
	emit signalPreviewDataChanged();

	mp_statusLabel->setText(QString::fromLocal8Bit("已保存 %1 台 CPU 的配置（configs/DebugConfig-<CPU号>.xml）")
		.arg(m_configs.size()));
}

std::vector<DcRow> DebugConfigUI::rowsFromModel(int group) const
{
	std::vector<DcRow> rows;

	const std::vector<std::string> cols = DebugConfigTableModel::columnsForGroup(group);
	const int count = m_model.rowCount(group);
	for (int r = 0; r < count; r++)
	{
		DcRow row;
		row.cells.resize(cols.size());
		for (size_t c = 0; c < cols.size(); c++)
		{
			row.cells[c] = m_model.cell(group, r, (int)c);
		}
		rows.push_back(row);
	}
	return rows;
}

DebugConfig DebugConfigUI::readConfigFromTables()
{
	m_cellErrors.clear();
	m_parseFailed = false;

	DebugConfig cfg;

	// cpuId 不进字节流，由"当前编辑哪台"决定；GO 门控从控件读
	cfg.cpuId = (uint8_t)m_editingCpu;
	cfg.goMode = DC_GO_AUTO;	// Q3：GO 只留 auto（下拉已锁定）
	cfg.autoGoCycle = (uint32_t)mp_autoGoCycleSpin->value();

	std::vector<int> badRows;

	decodeRows(&DebugConfigCodec::decodeSamples, rowsFromModel(2), cfg.samples, badRows);
	appendParseErrors(2, badRows);

	decodeRows(&DebugConfigCodec::decodeWrites, rowsFromModel(3), cfg.writes, badRows);
	appendParseErrors(3, badRows);

	decodeRows(&DebugConfigCodec::decodeWaves, rowsFromModel(4), cfg.waves, badRows);
	appendParseErrors(4, badRows);

	/* points[] 不再从表格读：一律由三类条目 + 心跳推导（DcPointDerive）。
	   推导期错误存进 m_deriveErrors，由 applyValidation 并入阻断项。 */
	dcApplyDerivedPoints(cfg, m_profile, m_deriveErrors);

	return cfg;
}

// ==================== 00c Step 4：外部预览 / 跨页跳转 ====================

void DebugConfigUI::setCpuNames(const QMap<int, QString> &names)
{
	// 供 DcPreviewPanel 的 CPU 列与过滤菜单用（0 -> "FCC1CPU1"）
	m_cpuNames = names;
	emit signalPreviewDataChanged();
}

void DebugConfigUI::setCurrentCpu(int cpuId)
{
	// 同步调试页"去配置"跳转时把当前选中的 CPU 带过来
	if (cpuId < 0 || cpuId > 5 || cpuId == m_editingCpu)
	{
		return;
	}
	switchEditingCpu(cpuId);
	// switchEditingCpu 内部走 loadCpuToTable -> refreshPreview -> signalPreviewDataChanged
}

void DebugConfigUI::setGoModeLockedAuto()
{
	// Q3：GO 只留 auto；manual 需要手动放行入口，本期不提供
	if (mp_goModeCombo != nullptr)
	{
		mp_goModeCombo->setCurrentIndex(0);
		mp_goModeCombo->setEnabled(false);
	}
}

bool DebugConfigUI::compileForCpu(int cpuId, CompiledConfig &out, QString &errorText)
{
	errorText.clear();

	if (!m_configs.contains(cpuId))
	{
		errorText = QString::fromLocal8Bit("该 CPU 没有配置");
		return false;
	}

	DebugConfig cfg = m_configs.value(cpuId);
	cfg.cpuId = (uint8_t)cpuId;

	// points 由引用关系重推（与保存、预览同口径；不读表格里可能残留的旧 points）
	std::vector<DcError> deriveErrors;
	dcApplyDerivedPoints(cfg, m_profile, deriveErrors);
	if (!deriveErrors.empty())
	{
		QStringList parts;
		for (size_t i = 0; i < deriveErrors.size() && i < 3; ++i)
		{
			parts << QString::fromLocal8Bit(dcErrorText(deriveErrors[i].code));
		}
		errorText = parts.join(QString::fromLocal8Bit("；"));
		return false;
	}

	CompileOptions opts;
	opts.maxWaveFreqHz = waveMaxFreqHz();

	// H-P2-3（TS19 R-11）：配置序号保持单调严格递增，防止同秒连点或离线时钟回退产生相同 seq
	uint32_t seq = uint32_t(QDateTime::currentMSecsSinceEpoch() / 1000);
	const uint32_t prevSeq = m_lastSeqByCpu.value(cpuId, 0u);
	if (seq <= prevSeq)
	{
		seq = prevSeq + 1u;
	}
	opts.seq = seq;

	std::vector<DcError> errors;
	if (!compileDebugConfig(cfg, out, errors, opts))
	{
		QStringList parts;
		for (size_t i = 0; i < errors.size() && i < 3; ++i)
		{
			parts << QString::fromLocal8Bit(dcErrorText(errors[i].code));
		}
		errorText = parts.isEmpty()
			? QString::fromLocal8Bit("编译失败")
			: parts.join(QString::fromLocal8Bit("；"));
		return false;
	}

	m_lastSeqByCpu.insert(cpuId, seq);
	return true;
}

bool DebugConfigUI::compileEmptyForCpu(int cpuId, CompiledConfig &out, QString &errorText)
{
	errorText.clear();

	DebugConfig cfg;
	cfg.cpuId = (uint8_t)cpuId;
	cfg.goMode = (uint8_t)DC_GO_AUTO;
	cfg.autoGoCycle = 0u;

	CompileOptions opts;
	opts.maxWaveFreqHz = 50u;

	uint32_t seq = uint32_t(QDateTime::currentMSecsSinceEpoch() / 1000);
	const uint32_t prevSeq = m_lastSeqByCpu.value(cpuId, 0u);
	if (seq <= prevSeq)
	{
		seq = prevSeq + 1u;
	}
	opts.seq = seq;

	std::vector<DcError> errors;
	if (!compileDebugConfig(cfg, out, errors, opts))
	{
		QStringList parts;
		for (size_t i = 0; i < errors.size() && i < 3; ++i)
		{
			parts << QString::fromLocal8Bit(dcErrorText(errors[i].code));
		}
		errorText = parts.isEmpty()
			? QString::fromLocal8Bit("编译空配置失败")
			: parts.join(QString::fromLocal8Bit("；"));
		return false;
	}

	m_lastSeqByCpu.insert(cpuId, seq);
	return true;
}
