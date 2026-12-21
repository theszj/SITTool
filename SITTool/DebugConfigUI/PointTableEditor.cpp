#include "PointTableEditor.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTableWidget>
#include <QHeaderView>
#include <QComboBox>
#include <QPushButton>
#include <QLabel>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QStringList>
#include <QItemSelectionModel>
#include <QSet>
#include <QFont>
#include <QBrush>
#include <QColor>
#include <QSpinBox>
#include <QVariant>

#include <algorithm>

namespace
{
/* 列下标（加列时同步改 COL_COUNT）
   可见 5 列：程序点号 / 地址 / 地址来源 / 启用 / 说明；
   COL_PRIO、COL_INSN 保留为隐藏列（既有行原值随表带回，新增行写默认值）；
   用途（role）列已删除，原值存「程序点号」格的 Qt::UserRole。 */
enum
{
	COL_PP_ID = 0,
	COL_ADDR,
	COL_SRC,
	COL_ENABLE,
	COL_PRIO,
	COL_INSN,
	COL_DESC,
	COL_COUNT
};

/* 协议 SIT_CFG_PTS_MAX = 16；PlatformProfile.breakpoint.limit 为 0（未设定）时界面默认 5 */
const int kMaxPointLimit = 16;
const int kDefaultPointLimit = 5;

QFont tableFont()
{
	QFont font;
	font.setPointSize(12);
	return font;
}

/* addr 显示成 0x00000000 形式（与 XML 里一致） */
QString formatAddr(uint32_t addr)
{
	QString text = QString::number(addr, 16).toUpper();
	while (text.size() < 8)
	{
		text.prepend(QLatin1Char('0'));
	}
	return QString::fromLatin1("0x") + text;
}

/* "0x80001234" / "12345" → uint32；失败返回 false */
bool parseAddr(const QString &text, uint32_t *out)
{
	const QString trimmed = text.trimmed();
	bool ok = false;
	if (trimmed.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
	{
		*out = trimmed.mid(2).toUInt(&ok, 16);
	}
	else
	{
		*out = trimmed.toUInt(&ok, 10);
	}
	return ok;
}
}

PointTableEditor::PointTableEditor(const std::vector<ProfilePoint> &points, uint32_t breakpointLimit, QWidget *parent)
	: QDialog(parent)
{
	m_points = points;
	m_initialBreakpointLimit = breakpointLimit;

	initUi();

	for (size_t i = 0; i < m_points.size(); i++)
	{
		addRow(m_points[i]);
	}
}

void PointTableEditor::initUi()
{
	setWindowTitle(QString::fromLocal8Bit("编辑程序点表（PlatformProfile.xml / Points）"));
	resize(900, 460);

	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(8, 8, 8, 8);
	mainLayout->setSpacing(6);

	// 工具行
	QHBoxLayout *toolLayout = new QHBoxLayout();
	toolLayout->setSpacing(6);

	mp_btnAdd = new QPushButton(QString::fromLocal8Bit("新增程序点"));
	mp_btnDel = new QPushButton(QString::fromLocal8Bit("删除选中"));
	mp_btnAdd->setMinimumSize(110, 30);
	mp_btnDel->setMinimumSize(110, 30);
	toolLayout->addWidget(mp_btnAdd);
	toolLayout->addWidget(mp_btnDel);
	toolLayout->addStretch();

	/* 最大程序点个数（1~16）：打开时取 PlatformProfile.breakpoint.limit，0（未设定）按 5 显示；
	   新增/确定时按该值拦截，确认后写回 XML 的 <Breakpoint limit="N"/>。 */
	QLabel *maxLabel = new QLabel(QString::fromLocal8Bit("最大程序点个数："), this);
	mp_spinMaxPoints = new QSpinBox(this);
	mp_spinMaxPoints->setRange(1, kMaxPointLimit);
	mp_spinMaxPoints->setMinimumWidth(70);
	mp_spinMaxPoints->setToolTip(QString::fromLocal8Bit(
		"程序点总行数不得超过该值；范围 1~%1（对应协议 SIT_CFG_PTS_MAX）").arg(kMaxPointLimit));
	{
		int limit = (int)m_initialBreakpointLimit;
		if (limit <= 0)
		{
			limit = kDefaultPointLimit;
		}
		if (limit > kMaxPointLimit)
		{
			limit = kMaxPointLimit;
		}
		mp_spinMaxPoints->setValue(limit);
	}
	toolLayout->addWidget(maxLabel);
	toolLayout->addWidget(mp_spinMaxPoints);

	mainLayout->addLayout(toolLayout);

	// 表格
	mp_table = new QTableWidget(0, COL_COUNT, this);
	QStringList headers;
	headers << QString::fromLocal8Bit("程序点号")
			<< QString::fromLocal8Bit("地址")
			<< QString::fromLocal8Bit("地址来源")
			<< QString::fromLocal8Bit("启用")
			<< QString::fromLocal8Bit("优先级")
			<< QString::fromLocal8Bit("指令类型")
			<< QString::fromLocal8Bit("说明");
	mp_table->setHorizontalHeaderLabels(headers);
	/* 优先级与指令类型列界面上隐藏（既有行保留原值、新增行写默认值），用途列已删除 */
	mp_table->setColumnHidden(COL_PRIO, true);
	mp_table->setColumnHidden(COL_INSN, true);
	mp_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
	mp_table->verticalHeader()->setDefaultSectionSize(28);
	mp_table->horizontalHeader()->setStretchLastSection(true);
	mp_table->setFont(tableFont());
	mainLayout->addWidget(mp_table, 1);

	// 说明
	QLabel *hint = new QLabel(QString::fromLocal8Bit(
		"红底 = 该点地址不可用（地址为 0，或「地址来源」不是「已核对可用」）；鼠标悬停在红格上看具体原因。\n"
		"「地址」填飞控方给出的指令地址（0x…）；「地址来源」选「已核对可用」才能通过地址门禁；"
		"「程序点号」取值 0~15 且不能重复；备注在写回时按程序点号原样保留。\n"
		"程序点总行数不能超过「最大程序点个数」（1~16）。"));
	hint->setWordWrap(true);
	mainLayout->addWidget(hint);

	// 按钮
	QDialogButtonBox *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	buttonBox->button(QDialogButtonBox::Ok)->setText(QString::fromLocal8Bit("确定"));
	buttonBox->button(QDialogButtonBox::Cancel)->setText(QString::fromLocal8Bit("取消"));
	buttonBox->button(QDialogButtonBox::Ok)->setMinimumSize(100, 30);
	buttonBox->button(QDialogButtonBox::Cancel)->setMinimumSize(100, 30);
	mainLayout->addWidget(buttonBox);

	connect(buttonBox, &QDialogButtonBox::accepted, this, &PointTableEditor::onAccept);
	connect(buttonBox, &QDialogButtonBox::rejected, this, &PointTableEditor::reject);

	connect(mp_btnAdd, &QPushButton::clicked, this, [this]() {
		// 新增前按「最大程序点个数」拦截（按表格总行数，不区分是否为空行）
		const int maxPoints = mp_spinMaxPoints->value();
		if (mp_table->rowCount() >= maxPoints)
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("程序点表"),
				QString::fromLocal8Bit("已达到最大程序点个数（%1 个），无法继续新增").arg(maxPoints));
			return;
		}

		// 新行 ppId 取 0~15 内最小未占用编号，避免有高编号（如 15）时递增越界
		QSet<int> usedIds;
		for (int r = 0; r < mp_table->rowCount(); r++)
		{
			const QTableWidgetItem *item = mp_table->item(r, COL_PP_ID);
			if (item == nullptr)
			{
				continue;
			}
			bool ok = false;
			const int id = item->text().trimmed().toInt(&ok);
			if (ok && id >= 0 && id < kMaxPointLimit)
			{
				usedIds.insert(id);
			}
		}
		int nextId = 0;
		while (usedIds.contains(nextId) && nextId < kMaxPointLimit - 1)
		{
			++nextId;
		}

		ProfilePoint point;
		point.ppId = (uint8_t)nextId;
		point.addr = 0;
		point.addrSource = DC_ADDR_SRC_PLACEHOLDER;
		point.enable = false;
		point.prio = 0;
		point.role = "observe";
		point.insnKind = "nop_anchor";

		addRow(point);
		mp_table->scrollToBottom();
	});

	connect(mp_btnDel, &QPushButton::clicked, this, [this]() { removeSelectedRows(); });
}

void PointTableEditor::addRow(const ProfilePoint &point)
{
	const int row = mp_table->rowCount();
	mp_table->insertRow(row);

	/* 用途列已删除：原 role 挂在「程序点号」格的 UserRole 上随行带回
	   （既有行保留原值，新增行由 point.role="observe" 提供；写回 XML 时再取出）。 */
	QTableWidgetItem *ppItem = new QTableWidgetItem(QString::number(point.ppId));
	ppItem->setData(Qt::UserRole, QString::fromUtf8(point.role.c_str()));
	mp_table->setItem(row, COL_PP_ID, ppItem);

	/* 地址列标红：与「选择程序点」对话框同一个判据（dcPointAddrUsable），
	   不满足就把原因写进 tooltip —— 只标红不说原因，用户根本不知道该改哪一格。 */
	QTableWidgetItem *addrItem = new QTableWidgetItem(formatAddr(point.addr));
	if (!dcPointAddrUsable(point))
	{
		addrItem->setBackground(QBrush(QColor(255, 205, 205)));
		addrItem->setToolTip(QString::fromLocal8Bit(dcPointAddrIssue(point).c_str()));
	}
	else
	{
		addrItem->setToolTip(QString::fromLocal8Bit("地址可用（来源已标记为 verified）"));
	}
	mp_table->setItem(row, COL_ADDR, addrItem);

	QComboBox *srcBox = new QComboBox(mp_table);
	srcBox->setFont(tableFont());
	srcBox->addItem(QString::fromLocal8Bit("占位地址（不可实机使用）"), (int)DC_ADDR_SRC_PLACEHOLDER);
	srcBox->addItem(QString::fromLocal8Bit("飞控方提供（待现场核对）"), (int)DC_ADDR_SRC_FROM_VENDOR);
	srcBox->addItem(QString::fromLocal8Bit("已核对可用"), (int)DC_ADDR_SRC_VERIFIED);
	{
		int index = srcBox->findData((int)point.addrSource);
		if (index < 0)
		{
			index = 0;		// 文件里写了 UNKNOWN 之类 → 按 placeholder 处理（写回只认三态）
		}
		srcBox->setCurrentIndex(index);
	}
	mp_table->setCellWidget(row, COL_SRC, srcBox);

	QTableWidgetItem *enableItem = new QTableWidgetItem();
	enableItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
	enableItem->setCheckState(point.enable ? Qt::Checked : Qt::Unchecked);
	mp_table->setItem(row, COL_ENABLE, enableItem);

	mp_table->setItem(row, COL_PRIO, new QTableWidgetItem(QString::number(point.prio)));
	mp_table->setItem(row, COL_INSN, new QTableWidgetItem(QString::fromUtf8(point.insnKind.c_str())));
	mp_table->setItem(row, COL_DESC, new QTableWidgetItem(QString::fromUtf8(point.desc.c_str())));
}

void PointTableEditor::removeSelectedRows()
{
	const QModelIndexList selected = mp_table->selectionModel()->selectedRows();
	if (selected.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("程序点表"),
			QString::fromLocal8Bit("请先在表格里选中要删除的行"));
		return;
	}

	QList<int> rows;
	for (int i = 0; i < selected.size(); i++)
	{
		rows << selected.at(i).row();
	}
	std::sort(rows.begin(), rows.end());

	for (int i = rows.size() - 1; i >= 0; i--)
	{
		mp_table->removeRow(rows.at(i));
	}
}

bool PointTableEditor::collectFromTable(QString *errorText)
{
	std::vector<ProfilePoint> points;
	QSet<int> seenIds;

	for (int r = 0; r < mp_table->rowCount(); r++)
	{
		const QTableWidgetItem *ppItem = mp_table->item(r, COL_PP_ID);
		if (ppItem == nullptr || ppItem->text().trimmed().isEmpty())
		{
			continue;		// 空行忽略
		}

		bool ok = false;
		const int ppId = ppItem->text().trimmed().toInt(&ok);
		if (!ok || ppId < 0 || ppId >= kMaxPointLimit)
		{
			*errorText = QString::fromLocal8Bit("第 %1 行：程序点号必须是 0~%2 的整数")
				.arg(r + 1).arg(kMaxPointLimit - 1);
			return false;
		}
		if (seenIds.contains(ppId))
		{
			*errorText = QString::fromLocal8Bit("第 %1 行：ppId=%2 重复").arg(r + 1).arg(ppId);
			return false;
		}
		seenIds.insert(ppId);

		ProfilePoint point;
		point.ppId = (uint8_t)ppId;

		const QTableWidgetItem *addrItem = mp_table->item(r, COL_ADDR);
		uint32_t addr = 0;
		if (addrItem == nullptr || !parseAddr(addrItem->text(), &addr))
		{
			*errorText = QString::fromLocal8Bit("第 %1 行：addr 填不对（十进制或 0x 十六进制）").arg(r + 1);
			return false;
		}
		point.addr = addr;

		const QComboBox *srcBox = qobject_cast<QComboBox *>(mp_table->cellWidget(r, COL_SRC));
		if (srcBox == nullptr)
		{
			*errorText = QString::fromLocal8Bit("第 %1 行：addrSource 控件缺失").arg(r + 1);
			return false;
		}
		point.addrSource = (DcAddrSource)srcBox->currentData().toInt();

		const QTableWidgetItem *enableItem = mp_table->item(r, COL_ENABLE);
		point.enable = (enableItem != nullptr && enableItem->checkState() == Qt::Checked);

		const QTableWidgetItem *prioItem = mp_table->item(r, COL_PRIO);
		const int prio = (prioItem != nullptr) ? prioItem->text().trimmed().toInt(&ok) : 0;
		if (prioItem == nullptr || !ok || prio < 0 || prio > 255)
		{
			*errorText = QString::fromLocal8Bit("第 %1 行：prio 必须是 0~255 的整数").arg(r + 1);
			return false;
		}
		point.prio = (uint8_t)prio;

		/* 用途列已从界面删除：原 role 存在程序点号格的 UserRole 里（既有行原值 / 新增行 observe） */
		QString roleText = ppItem->data(Qt::UserRole).toString().trimmed();
		if (roleText.isEmpty())
		{
			roleText = QString::fromLatin1("observe");
		}
		point.role = roleText.toUtf8().toStdString();

		const QTableWidgetItem *insnItem = mp_table->item(r, COL_INSN);
		const QTableWidgetItem *descItem = mp_table->item(r, COL_DESC);

		point.insnKind = (insnItem != nullptr) ? insnItem->text().trimmed().toUtf8().toStdString()
											   : std::string("nop_anchor");
		point.desc = (descItem != nullptr) ? descItem->text().trimmed().toUtf8().toStdString()
										   : std::string();

		points.push_back(point);
	}

	m_points = points;
	return true;
}

void PointTableEditor::onAccept()
{
	QString errorText;
	if (!collectFromTable(&errorText))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("程序点表"), errorText);
		return;
	}

	/* 用户可能把「最大程序点个数」调小到低于现有行数：确认时按有效行数再拦一次 */
	const int maxPoints = mp_spinMaxPoints->value();
	if ((int)m_points.size() > maxPoints)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("程序点表"),
			QString::fromLocal8Bit("当前程序点总数（%1 个）已超过最大程序点个数（%2 个）。\n"
								   "请删除多余行，或调大「最大程序点个数」后再确定。")
				.arg((int)m_points.size()).arg(maxPoints));
		return;
	}

	accept();
}

int PointTableEditor::maxPointCount() const
{
	return (mp_spinMaxPoints != nullptr) ? mp_spinMaxPoints->value() : kDefaultPointLimit;
}
