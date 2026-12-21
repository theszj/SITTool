#include "DcVarPickerDialog.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QLineEdit>
#include <QInputDialog>
#include <QTreeView>
#include <QTableWidget>
#include <QHeaderView>
#include <QPushButton>
#include <QLabel>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QItemSelectionModel>
#include <QApplication>
#include <QMessageBox>
#include <QRegExp>
#include <QComboBox>
#include <QBrush>
#include <QColor>

#include "Elf/ElfData/ElfDataManager.h"
#include "Elf/ElfData/ElfDataProc.h"
#include "Elf/ElfData/GlobalVarInfo.h"
#include "data/PrimitiveTypeTool.h"

namespace
{

/* sit_var_type_t → 界面缩写（与 DebugConfigUI 的 varTypeLabel 同一套写法，
   那边在匿名命名空间里不可见，这里留一份最小的） */
QString sitTypeLabel(uint32_t t)
{
	switch (t)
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

}	// namespace

DcVarPickerDialog::DcVarPickerDialog(const QString &cpuFullName, const QString &elfBaseName,
									 const std::vector<ProfilePoint> &profilePoints,
									 int targetGroup, QWidget *parent)
	: QDialog(parent)
	, m_cpuFullName(cpuFullName)
	, m_elfBaseName(elfBaseName)
	, m_profilePoints(profilePoints)
	, m_targetGroup(targetGroup)
{
	setWindowTitle(QString::fromLocal8Bit("选择程序点与变量"));
	resize(960, 560);		// 1366×768 的屏上留出任务栏也放得下
	initUi();
	initPointTable();
	initElfCombo();			// 内部决定最终 ELF 并加载变量树
}

void DcVarPickerDialog::initUi()
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(8, 8, 8, 8);
	mainLayout->setSpacing(6);

	/* 顶部：CPU 锁死只显示（跨 CPU 会选到别的机器的地址），ELF 可切（同一台机器的产物） */
	QHBoxLayout *headLayout = new QHBoxLayout();
	headLayout->setSpacing(8);
	headLayout->addWidget(new QLabel(QString::fromLocal8Bit("CPU：%1").arg(m_cpuFullName), this));
	headLayout->addSpacing(12);
	headLayout->addWidget(new QLabel(QString::fromLocal8Bit("ELF："), this));
	mp_elfCombo = new QComboBox(this);
	mp_elfCombo->setMinimumWidth(220);
	mp_elfCombo->setToolTip(QString::fromLocal8Bit(
		"同一台 CPU 下可能有多个已解析的 ELF，可在这里切换。\n"
		"CPU 本身不给切：调试配置按 CPU 各存一份，切到别的机器会选错地址。"));
	headLayout->addWidget(mp_elfCombo, 1);
	mainLayout->addLayout(headLayout);

	QSplitter *split = new QSplitter(Qt::Horizontal, this);

	/* ---- 左：程序点（必选、单选） ---- */
	QWidget *leftPane = new QWidget(split);
	QVBoxLayout *leftLayout = new QVBoxLayout(leftPane);
	leftLayout->setContentsMargins(0, 0, 0, 0);
	leftLayout->setSpacing(4);
	leftLayout->addWidget(new QLabel(QString::fromLocal8Bit("① 程序点（先选，一次一个）"), leftPane));

	mp_pointTable = new QTableWidget(leftPane);
	mp_pointTable->setColumnCount(3);
	mp_pointTable->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLocal8Bit("编号")
		<< QString::fromLocal8Bit("地址")
		<< QString::fromLocal8Bit("描述"));
	mp_pointTable->horizontalHeader()->setStretchLastSection(true);
	mp_pointTable->verticalHeader()->setVisible(false);
	mp_pointTable->verticalHeader()->setDefaultSectionSize(24);
	mp_pointTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_pointTable->setSelectionMode(QAbstractItemView::SingleSelection);
	mp_pointTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	mp_pointTable->setColumnWidth(0, 46);
	mp_pointTable->setColumnWidth(1, 104);
	leftLayout->addWidget(mp_pointTable, 1);

	/* 「当前程序点」显示框：表格行高只有 24px，描述会被省略号截断；
	   单独一块把选中的那个点完整摊开，确认"挂在哪、地址多少、做什么用" */
	mp_pointInfo = new QLabel(leftPane);
	mp_pointInfo->setWordWrap(true);
	mp_pointInfo->setMinimumHeight(56);
	mp_pointInfo->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	mp_pointInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
	leftLayout->addWidget(mp_pointInfo);

	split->addWidget(leftPane);
	leftPane->setMinimumWidth(300);
	leftPane->setMaximumWidth(420);

	/* ---- 右：变量（可多选，一次加多行，都挂同一个程序点） ---- */
	QWidget *rightPane = new QWidget(split);
	QVBoxLayout *rightLayout = new QVBoxLayout(rightPane);
	rightLayout->setContentsMargins(4, 0, 0, 0);
	rightLayout->setSpacing(4);
	rightLayout->addWidget(new QLabel(QString::fromLocal8Bit("② 变量（可多选）"), rightPane));

	mp_filter = new QLineEdit(rightPane);
	mp_filter->setPlaceholderText(QString::fromLocal8Bit("按变量名过滤"));
	rightLayout->addWidget(mp_filter);

	mp_tree = new QTreeView(rightPane);
	mp_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	mp_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	rightLayout->addWidget(mp_tree, 3);

	{
		QHBoxLayout *midBtns = new QHBoxLayout();
		midBtns->addStretch();
		QPushButton *toRight = new QPushButton(QString::fromLocal8Bit("加入 >>"), rightPane);
		QPushButton *toLeft = new QPushButton(QString::fromLocal8Bit("<< 移除"), rightPane);
		toRight->setMinimumWidth(90);
		toLeft->setMinimumWidth(90);
		midBtns->addWidget(toRight);
		midBtns->addWidget(toLeft);
		midBtns->addStretch();
		rightLayout->addLayout(midBtns);

		connect(toRight, &QPushButton::clicked, this, [this]() { addSelectedToList(); });
		connect(toLeft, &QPushButton::clicked, this, [this]() { removeSelectedFromList(); });
	}

	rightLayout->addWidget(new QLabel(QString::fromLocal8Bit("已选（确定后按顺序加入表格）"), rightPane));

	mp_list = new QTableWidget(rightPane);
	mp_list->setColumnCount(4);
	mp_list->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLocal8Bit("变量")
		<< QString::fromLocal8Bit("类型")
		<< QString::fromLocal8Bit("下发宽度")
		<< QString::fromLocal8Bit("地址"));
	mp_list->horizontalHeader()->setStretchLastSection(true);
	mp_list->horizontalHeader()->setDefaultSectionSize(110);
	mp_list->verticalHeader()->setVisible(false);
	mp_list->verticalHeader()->setDefaultSectionSize(24);
	mp_list->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
	mp_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
	rightLayout->addWidget(mp_list, 2);

	/* 点击「已选」行：若该变量下发宽度不可用，把完整中文原因显示到下方信息栏（tooltip 之外再给一处） */
	connect(mp_list, &QTableWidget::cellClicked, this, [this](int row, int) {
		if (row < 0 || row >= m_picked.size())
		{
			return;
		}
		QString shortReason;
		QString fullTip;
		if (!evaluateVarWidth(m_picked.at(row), nullptr, &shortReason, &fullTip))
		{
			setInfo(fullTip);
		}
	});

	split->addWidget(rightPane);
	split->setStretchFactor(0, 0);
	split->setStretchFactor(1, 1);
	split->setSizes(QList<int>() << 340 << 600);
	mainLayout->addWidget(split, 1);

	mp_info = new QLabel(this);
	mp_info->setWordWrap(true);
	mp_info->setMinimumHeight(32);
	mainLayout->addWidget(mp_info);

	QHBoxLayout *btnLayout = new QHBoxLayout();
	QPushButton *manual = new QPushButton(QString::fromLocal8Bit("手工指定地址"), this);
	manual->setMinimumSize(120, 30);
	manual->setToolTip(QString::fromLocal8Bit(
		"变量在 ELF 里找不到（被优化掉 / 符号表缺）时用：\n"
		"创建一个地址为 0 的空行，回表格里自己填地址与类型。"));
	btnLayout->addWidget(manual);
	btnLayout->addStretch();

	QPushButton *ok = new QPushButton(QString::fromLocal8Bit("确定"), this);
	QPushButton *cancel = new QPushButton(QString::fromLocal8Bit("取消"), this);
	ok->setMinimumSize(100, 30);
	cancel->setMinimumSize(100, 30);
	btnLayout->addWidget(ok);
	btnLayout->addWidget(cancel);
	mainLayout->addLayout(btnLayout);

	connect(ok, &QPushButton::clicked, this, [this]() { onAccept(); });
	connect(cancel, &QPushButton::clicked, this, [this]() { reject(); });
	connect(manual, &QPushButton::clicked, this, [this]() {
		if (!m_hasSelectedPoint)
		{
			setInfo(QString::fromLocal8Bit("请先在左边选一个程序点，再手工指定地址"));
			return;
		}
		m_manualAddr = true;
		m_picked.clear();
		accept();
	});

	/* 过滤：只隐藏顶层行（子节点随之隐藏），与同步调试的过滤口径一致 */
	connect(mp_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
		if (mp_proc == nullptr)
		{
			return;
		}
		const QModelIndex rootIndex = mp_tree->rootIndex();
		const int size = mp_proc->m_gvShowNameList.size();
		for (int i = 0; i < size; ++i)
		{
			const bool hit = text.isEmpty()
						  || mp_proc->m_gvShowNameList.at(i).contains(text, Qt::CaseInsensitive);
			mp_tree->setRowHidden(i, rootIndex, !hit);
		}
	});

	/* ELF 切换：只换变量树，不动已选列表（同一台 CPU 上的产物，地址同源） */
	connect(mp_elfCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
		const QString name = mp_elfCombo->currentText();
		if (name.isEmpty() || name == m_elfBaseName)
		{
			return;
		}
		m_elfBaseName = name;
		mp_proc = nullptr;
		initTree();
	});
}

void DcVarPickerDialog::initPointTable()
{
	mp_pointTable->setRowCount(0);

	for (size_t i = 0; i < m_profilePoints.size(); ++i)
	{
		const ProfilePoint &point = m_profilePoints[i];
		if (!point.enable)
		{
			continue;		// 平台表没启用的点不给选（地址门禁会拦）
		}

		const int row = mp_pointTable->rowCount();
		mp_pointTable->insertRow(row);

		const QString addrText = QString::fromLatin1("0x")
			+ QString::number(point.addr, 16).toUpper().rightJustified(8, QLatin1Char('0'));

		QTableWidgetItem *idItem = new QTableWidgetItem(QString::number((int)point.ppId));
		idItem->setData(Qt::UserRole, (int)point.ppId);
		QTableWidgetItem *addrItem = new QTableWidgetItem(addrText);
		/* desc 来自 PlatformProfile 的 XML 属性，是 **UTF-8** 字节：
		   解析时走的是 QString::fromUtf8(data).toStdString()，而 Qt5 的 toStdString()
		   等于 toUtf8()（不是本地编码）。所以这里必须 fromUtf8；
		   用 fromLocal8Bit 会按 GBK 解释 UTF-8，得到"锟斤拷"那串替换字符。
		   同理：代码里的中文字面量（如 dcDutyMaskText）才是 GBK，那类才用 fromLocal8Bit。 */
		QTableWidgetItem *descItem = new QTableWidgetItem(QString::fromUtf8(point.desc.c_str()));

		/* 地址不可用标红：与「编辑程序点表」同一判据（dcPointAddrUsable），
		   不满足就把原因写进 tooltip —— 只标红不说原因，用户不知道该改哪一格。 */
		if (!dcPointAddrUsable(point))
		{
			const QString why = QString::fromLocal8Bit(dcPointAddrIssue(point).c_str());
			addrItem->setBackground(QBrush(QColor(255, 205, 205)));
			addrItem->setToolTip(why);
			descItem->setToolTip(why);
		}

		mp_pointTable->setItem(row, 0, idItem);
		mp_pointTable->setItem(row, 1, addrItem);
		mp_pointTable->setItem(row, 2, descItem);
	}

	/* 默认选中第一行：绝大多数情况就是它，省一次点击 */
	if (mp_pointTable->rowCount() > 0)
	{
		mp_pointTable->selectRow(0);
		m_selectedPpId = (uint8_t)mp_pointTable->item(0, 0)->data(Qt::UserRole).toInt();
		m_hasSelectedPoint = true;
	}
	else
	{
		m_hasSelectedPoint = false;
		setInfo(QString::fromLocal8Bit(
			"平台表里没有启用的程序点。请先在 Ribbon「调试配置 - 平台表」里启用至少一个点，"
			"否则条目没有执行位置可挂。"));
	}

	updatePointInfo();

	connect(mp_pointTable, &QTableWidget::itemSelectionChanged, this, [this]() {
		const QList<QTableWidgetItem *> selected = mp_pointTable->selectedItems();
		if (selected.isEmpty())
		{
			m_hasSelectedPoint = false;
		}
		else
		{
			QTableWidgetItem *idItem = mp_pointTable->item(selected.first()->row(), 0);
			if (idItem != nullptr)
			{
				m_selectedPpId = (uint8_t)idItem->data(Qt::UserRole).toInt();
				m_hasSelectedPoint = true;
			}
		}
		updatePointInfo();
	});
}

void DcVarPickerDialog::updatePointInfo()
{
	if (mp_pointInfo == nullptr)
	{
		return;
	}

	if (!m_hasSelectedPoint)
	{
		mp_pointInfo->setText(QString::fromLocal8Bit("当前程序点：未选择"));
		mp_pointInfo->setStyleSheet(QString::fromLatin1("QLabel { background:#F0F0F0; padding:3px; }"));
		return;
	}

	const ProfilePoint *point = nullptr;
	for (size_t i = 0; i < m_profilePoints.size(); ++i)
	{
		if (m_profilePoints[i].ppId == m_selectedPpId)
		{
			point = &m_profilePoints[i];
			break;
		}
	}

	if (point == nullptr)
	{
		mp_pointInfo->setText(QString::fromLocal8Bit("当前程序点：%1（平台表里找不到）")
			.arg((int)m_selectedPpId));
		mp_pointInfo->setStyleSheet(QString::fromLatin1("QLabel { background:#FFCDCD; padding:3px; }"));
		return;
	}

	const QString addrText = QString::fromLatin1("0x")
		+ QString::number(point->addr, 16).toUpper().rightJustified(8, QLatin1Char('0'));

	QString text = QString::fromLocal8Bit("当前程序点：%1    地址 %2")
		.arg((int)point->ppId).arg(addrText);

	/* desc 是 UTF-8（来自 XML），见 initPointTable 里的说明 */
	const QString desc = QString::fromUtf8(point->desc.c_str());
	if (!desc.isEmpty())
	{
		text += QLatin1String("\n") + desc;
	}
	mp_pointInfo->setText(text);

	/* 地址不可用 → 红底 + 把原因直接写出来（"地址为 0（还没填）；地址来源：占位地址…"）；
	   可用 → 淡绿底。判据与「编辑程序点表」共用 dcPointAddrUsable，两边不会再说不同的话。 */
	const bool addrUsable = dcPointAddrUsable(*point);
	if (!addrUsable)
	{
		text += QLatin1String("\n") + QString::fromLocal8Bit(dcPointAddrIssue(*point).c_str());
	}
	mp_pointInfo->setText(text);

	mp_pointInfo->setStyleSheet(addrUsable
		? QString::fromLatin1("QLabel { background:#E8F4E8; padding:3px; }")
		: QString::fromLatin1("QLabel { background:#FFCDCD; padding:3px; }"));
}

void DcVarPickerDialog::initElfCombo()
{
	ElfDataManager *manager = ElfDataManager::getInstance();

	QStringList names;
	if (manager->m_elfFileDataProcMap.contains(m_cpuFullName))
	{
		const QHash<QString, ElfDataProc *> &map = manager->m_elfFileDataProcMap[m_cpuFullName];
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
		{
			names << it.key();
		}
	}
	names.sort();

	const bool oldBlocked = mp_elfCombo->blockSignals(true);
	mp_elfCombo->clear();
	mp_elfCombo->addItems(names);

	if (names.isEmpty())
	{
		m_lastError = QString::fromLocal8Bit(
			"CPU %1 没有已解析的 ELF（configs/ElfFile/ParseXML 下缺该 CPU 的解析结果，"
			"请先在同步调试页解析 ELF）").arg(m_cpuFullName);
		setInfo(m_lastError);
	}
	else
	{
		int index = names.indexOf(m_elfBaseName);
		if (index < 0)
		{
			index = 0;		// 传进来的名字不在列表里（配置过期）→ 退回第一个
		}
		m_elfBaseName = names.at(index);
		mp_elfCombo->setCurrentIndex(index);
	}
	mp_elfCombo->blockSignals(oldBlocked);

	if (!names.isEmpty())
	{
		initTree();
	}
}

void DcVarPickerDialog::initTree()
{
	ElfDataManager *manager = ElfDataManager::getInstance();

	if (!manager->m_elfFileDataProcMap.contains(m_cpuFullName))
	{
		m_lastError = QString::fromLocal8Bit(
			"CPU %1 没有已解析的 ELF（configs/ElfFile/ParseXML 下缺该 CPU 的解析结果，"
			"请先在同步调试页解析 ELF）").arg(m_cpuFullName);
		setInfo(m_lastError);
		return;
	}

	mp_proc = manager->m_elfFileDataProcMap.value(m_cpuFullName).value(m_elfBaseName, nullptr);
	if (mp_proc == nullptr || mp_proc->mp_varNameTreeModel == nullptr)
	{
		m_lastError = QString::fromLocal8Bit("ELF %1 未解析出变量表").arg(m_elfBaseName);
		setInfo(m_lastError);
		return;
	}

	mp_tree->setModel(mp_proc->mp_varNameTreeModel);
	mp_tree->setColumnWidth(0, 400);
	mp_tree->setColumnWidth(1, 140);

	/* S15 / Q-01·Q-03：把"符号 → 候选 → 可用"三个数字摆出来，
	   差在哪一步一眼能看出来（候选按 ElfSymbolFilter 的口径从符号表现算，
	   所以哪怕读的是旧 XML，这个数也是当前规则下的真值）。
	   树的行数 == m_gvNameList.size() == 可用数（updateEditVarTreeModel 一行一个变量），
	   所以"可用"与树行数永远相等；真正会小的是"候选 → 可用"这一段（gdb 没调试信息）。 */
	ElfSymbolFilterStat symbolStat;
	mp_proc->m_elfFileInfo.m_symbolTableInfo.getGVNameList(&symbolStat);

	QString info = QString::fromLocal8Bit(
		"实际 ELF：%1　　符号 %2　　候选 %3　　可用 %4　　可选：标量、结构体成员（展开选叶子）、数组（选中后可指定下标）")
		.arg(mp_proc->m_elfFileInfo.m_baseInfo.m_fileName)
		.arg(symbolStat.total)
		.arg(symbolStat.keep)
		.arg(mp_proc->m_gvNameList.size());

	/* 旧规则生成的解析结果：数字会明显偏小（只剩 GLOBAL），这里直接说清楚去哪儿重建。
	   入口是 S17 补的（原来 Ribbon 上没有 ELF 按钮，那段 ElfFileChoiceUI 是死代码）。 */
	if (mp_proc->m_elfFileInfo.m_baseInfo.m_parserVersion != CurrentElfParseVersion)
	{
		info += QString::fromLocal8Bit(
			"\n注意：这份解析结果是旧规则生成的（版本 %1，当前 %2）。"
			"重建路径：同步调试 → 构型管理 →「ELF 变量表」→ 确定")
			.arg(mp_proc->m_elfFileInfo.m_baseInfo.m_parserVersion)
			.arg(CurrentElfParseVersion);
	}

	setInfo(info);
}

bool DcVarPickerDialog::itemToVarPath(QStandardItem *item, DcVarPath &path) const
{
	if (item == nullptr)
	{
		return false;
	}

	path.templateName.clear();
	path.arraySizes.clear();
	path.hasPointer = false;

	/* 从叶子往上拼：叶子在前、根在后，所以每层都 prepend */
	while (item != nullptr)
	{
		QString text = item->text();

		/* 指针显示成 "*INPUT"，变量名本身是 INPUT；把 * 剥掉并记下来 */
		while (text.startsWith(QLatin1Char('*')))
		{
			text.remove(0, 1);
			path.hasPointer = true;
		}

		/* 该节点若带维度，文本形如 "a[700]" / "a[2][3]"，取出基础名与各维尺寸 */
		QString baseName;
		QList<int> sizes;
		int pos = 0;
		bool parsed = true;
		while (pos < text.size())
		{
			const int leftBracket = text.indexOf(QLatin1Char('['), pos);
			if (leftBracket < 0)
			{
				baseName += text.mid(pos);
				break;
			}
			baseName += text.mid(pos, leftBracket - pos);

			const int rightBracket = text.indexOf(QLatin1Char(']'), leftBracket);
			if (rightBracket < 0)
			{
				parsed = false;
				break;
			}
			bool convertOk = false;
			const int dimSize = text.mid(leftBracket + 1, rightBracket - leftBracket - 1).toInt(&convertOk);
			if (!convertOk || dimSize <= 0)
			{
				parsed = false;
				break;
			}
			sizes << dimSize;
			pos = rightBracket + 1;
		}
		if (!parsed || baseName.isEmpty())
		{
			return false;
		}

		QString segment = baseName;
		for (int i = 0; i < sizes.size(); ++i)
		{
			segment += QLatin1String("[]");
		}

		path.templateName.prepend(segment);
		/* 尺寸按维度顺序插到最前面（与模板里的 [] 顺序对齐） */
		for (int i = sizes.size() - 1; i >= 0; --i)
		{
			path.arraySizes.prepend(sizes.at(i));
		}

		if (item->parent() != nullptr)
		{
			path.templateName.prepend(QLatin1Char('.'));
		}
		item = item->parent();
	}

	return !path.templateName.isEmpty();
}

bool DcVarPickerDialog::askArrayIndex(const DcVarPath &path, QString &varName)
{
	/* 数组策略（2026-11-12）：**只允许单个元素，不允许整块**。
	   原因：整块数组在配置块里只有 type=ARRAY + width，没有元素类型，
	   上位机解不出值、目标机也无法按元素语义校验；而且元素个数一变，槽位布局整片漂移。
	   要看全部元素 → 由用户逐个添加（g_surface[0]、g_surface[1]…），槽位归属一目了然。 */
	QString rangeText;
	for (int i = 0; i < path.arraySizes.size(); ++i)
	{
		if (i > 0)
		{
			rangeText += QString::fromLocal8Bit("，");
		}
		rangeText += QString::fromLocal8Bit("第 %1 维 0~%2")
			.arg(i + 1).arg(path.arraySizes.at(i) - 1);
	}

	for (;;)
	{
		const QString label = QString::fromLocal8Bit(
			"%1\n维度：%2\n\n请输入下标（多维用逗号分隔，如 1,2）。\n"
			"数组只支持单个元素：要看全部元素请逐个添加。")
			.arg(path.templateName).arg(rangeText);

		bool ok = false;
		const QString input = QInputDialog::getText(this,
			QString::fromLocal8Bit("选择数组元素"), label,
			QLineEdit::Normal, QString(), &ok);
		if (!ok)
		{
			return false;			// 用户放弃这一项
		}

		const QString text = input.trimmed();
		if (text.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("需要下标"),
				QString::fromLocal8Bit("数组只支持单个元素，必须给出下标（如 0）。\n"
									   "要看全部元素请逐个添加。"));
			continue;
		}

		const QStringList parts = text.split(QRegExp(QString::fromLatin1("[,，\\s]+")),
											 QString::SkipEmptyParts);
		if (parts.size() != path.arraySizes.size())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("维数不符"),
				QString::fromLocal8Bit("这个变量有 %1 维，你给了 %2 个下标。")
					.arg(path.arraySizes.size()).arg(parts.size()));
			continue;
		}

		QList<int> indices;
		bool inRange = true;
		for (int i = 0; i < parts.size(); ++i)
		{
			bool convertOk = false;
			const int value = parts.at(i).toInt(&convertOk);
			if (!convertOk || value < 0 || value >= path.arraySizes.at(i))
			{
				inRange = false;
				break;
			}
			indices << value;
		}
		if (!inRange)
		{
			QMessageBox::information(this, QString::fromLocal8Bit("下标越界"),
				QString::fromLocal8Bit("下标超出范围：%1").arg(rangeText));
			continue;
		}

		/* 按顺序把 [] 换成 [n] */
		QString result;
		int used = 0;
		for (int i = 0; i < path.templateName.size(); ++i)
		{
			if (path.templateName.at(i) == QLatin1Char('[')
				&& i + 1 < path.templateName.size()
				&& path.templateName.at(i + 1) == QLatin1Char(']')
				&& used < indices.size())
			{
				result += QString::fromLatin1("[%1]").arg(indices.at(used++));
				++i;
			}
			else
			{
				result += path.templateName.at(i);
			}
		}

		varName = result;
		return true;
	}
}

void DcVarPickerDialog::addSelectedToList()
{
	if (mp_proc == nullptr || mp_tree->selectionModel() == nullptr)
	{
		return;
	}

	const QModelIndexList rows = mp_tree->selectionModel()->selectedRows(0);
	QStringList rejected;
	int added = 0;
	const int firstNewIndex = m_picked.size();

	for (int i = 0; i < rows.size(); ++i)
	{
		QStandardItem *item = mp_proc->mp_varNameTreeModel->itemFromIndex(rows.at(i));

		DcVarPath path;
		if (!itemToVarPath(item, path))
		{
			continue;
		}

		/* 带维度就问下标：**必须给**（数组只支持单个元素，不再允许整块）。
		   给数字 = 单个元素；想覆盖全部元素就多选几次、逐个添加。 */
		QString varName = path.templateName;
		if (!path.arraySizes.isEmpty())
		{
			if (!askArrayIndex(path, varName))
			{
				continue;			// 用户放弃这一项
			}
		}

		bool duplicated = false;
		for (int k = 0; k < m_picked.size(); ++k)
		{
			if (m_picked.at(k).varName == varName)
			{
				duplicated = true;
				break;
			}
		}
		if (duplicated)
		{
			continue;
		}

		/* 结构体 / 指针必须针对"这个变量本身"判断。
		   不能用 m_gvNameModeMap[gvName]——那是**顶层全局变量**的属性：
		   AlisubMsgTable[].field 的 gvName 是 AlisubMsgTable（struct），会一律误判成结构体。 */
		bool isStructVar = false;
		if (!mp_proc->isVarNameStruct(varName, isStructVar))
		{
			rejected << QString::fromLocal8Bit("%1（解析不出类型）").arg(varName);
			continue;
		}

		bool isPointerVar = path.hasPointer;
		if (!isPointerVar)
		{
			bool pointerByType = false;
			if (mp_proc->isVarNamePointer(varName, pointerByType))
			{
				isPointerVar = pointerByType;
			}
		}

		/* "整块数组"只看名字里有没有 []；a[3] 是单元素，不算整块 */
		const bool isArrayBlock = varName.contains(QLatin1String("[]"));

		if (isStructVar)
		{
			rejected << (isArrayBlock
				? QString::fromLocal8Bit("%1（结构体数组，请展开后选成员并给出下标）").arg(varName)
				: QString::fromLocal8Bit("%1（整个结构体，请展开后选成员）").arg(varName));
			continue;
		}

		QString typeName;
		if (!mp_proc->getTypeNameWithVarName(varName, typeName))
		{
			rejected << QString::fromLocal8Bit("%1（取不到类型）").arg(varName);
			continue;
		}
		const QString oriTypeName = mp_proc->getOriTypeName(typeName);
		if (!isPrimitiveType(oriTypeName) || !g_ptNameInfoMap.contains(oriTypeName))
		{
			rejected << QString::fromLocal8Bit("%1（非原始类型）").arg(varName);
			continue;
		}
		const PTInfo ptInfo = g_ptNameInfoMap.value(oriTypeName);

		bool isBitField = false;
		{
			VarTypeInfo typeInfo;
			if (mp_proc->getTypeWithVarName(varName, typeInfo))
			{
				isBitField = (typeInfo.m_isBitField != 0);
			}
		}

		/* 整块数组：元素个数 = 各维尺寸相乘；取不到就记 0，由映射层报"元素个数为 0" */
		quint64 arrayCount = 1;
		if (isArrayBlock)
		{
			const QString noneArrayName = mp_proc->varNameRemoveArrayInfo(varName);
			int arrayDim = 0;
			QList<int> arraySizes;
			if (mp_proc->getArraySizeListWithNoneArrayInfoVarName(noneArrayName, arrayDim, arraySizes)
				&& !arraySizes.isEmpty())
			{
				for (int s = 0; s < arraySizes.size(); ++s)
				{
					arrayCount *= (quint64)arraySizes.at(s);
				}
			}
			else
			{
				arrayCount = 0;
			}
		}

		DcPickedVar picked;
		picked.varName = varName;
		picked.typeName = oriTypeName;
		picked.elfTypeInt = ptInfo.m_intValue;
		picked.reportedSize = ptInfo.m_size;
		picked.isArray = isArrayBlock;
		picked.isStruct = isStructVar;
		picked.isPointer = isPointerVar;
		picked.isBitField = isBitField;
		picked.arrayCount = arrayCount;
		m_picked.append(picked);
		++added;
	}

	refreshListTable();

	/* 本次新加入里若有"下发宽度不可用"的变量（long long / 8 字节 long / 写回或注入组的 double…），
	   在信息栏直接把完整中文原因说清楚，别只让用户看到"不可用"三个字 */
	QStringList unusableNotes;
	for (int i = firstNewIndex; i < m_picked.size(); ++i)
	{
		QString shortReason;
		QString fullTip;
		if (!evaluateVarWidth(m_picked.at(i), nullptr, &shortReason, &fullTip))
		{
			unusableNotes << fullTip;
		}
	}

	QString message;
	if (!rejected.isEmpty())
	{
		message = QString::fromLocal8Bit("已加入 %1 个；以下未加入：%2")
			.arg(added).arg(rejected.join(QString::fromLocal8Bit("，")));
	}
	else
	{
		message = QString::fromLocal8Bit("已加入 %1 个，共 %2 个待下发。")
			.arg(added).arg(m_picked.size());
	}
	if (!unusableNotes.isEmpty())
	{
		message += QString::fromLocal8Bit(
			"\n下发宽度不可用：%1\n（原因见「下发宽度」列与悬停提示；点「确定」时会被阻止加入主表，"
			"请先「<< 移除」这些变量或改选合法类型）")
			.arg(unusableNotes.join(QString::fromLocal8Bit("；")));
	}
	setInfo(message);
}

void DcVarPickerDialog::removeSelectedFromList()
{
	QList<int> rows;
	const QModelIndexList selected = mp_list->selectionModel() != nullptr
		? mp_list->selectionModel()->selectedRows(0) : QModelIndexList();
	for (int i = 0; i < selected.size(); ++i)
	{
		rows << selected.at(i).row();
	}

	/* 从后往前删，避免下标位移 */
	for (int i = rows.size() - 1; i >= 0; --i)
	{
		const int row = rows.at(i);
		if (row >= 0 && row < m_picked.size())
		{
			m_picked.removeAt(row);
		}
	}

	refreshListTable();
	setInfo(QString::fromLocal8Bit("共 %1 个待下发。").arg(m_picked.size()));
}

bool DcVarPickerDialog::evaluateVarWidth(const DcPickedVar &picked, DcVarMapped *mapped,
										 QString *shortReason, QString *fullTip) const
{
	if (shortReason != nullptr)
	{
		shortReason->clear();
	}
	if (fullTip != nullptr)
	{
		fullTip->clear();
	}
	if (mapped != nullptr)
	{
		*mapped = DcVarMapped();
	}

	DcVarSource src;
	src.name = picked.varName.toStdString();
	src.elfTypeInt = picked.elfTypeInt;
	src.reportedSize = picked.reportedSize;
	src.isArray = picked.isArray;
	src.isStruct = picked.isStruct;
	src.isPointer = picked.isPointer;
	src.isBitField = picked.isBitField;
	src.arrayCount = picked.arrayCount;

	DcVarMapped local;
	std::string why;
	const bool ok = dcMapVarToSit(src, local, &why);

	/* 常值写回 / 波形注入：协议里目标值只有 4 字节，f64（8 字节）放不下；
	   采集组允许 f64（回传按槽位搬运，宽度 8B）。 */
	if (ok && (m_targetGroup == 3 || m_targetGroup == 4) && !dcWriteTypeSupported(local.type))
	{
		if (shortReason != nullptr)
		{
			*shortReason = QString::fromLocal8Bit("不支持8B浮点");
		}
		if (fullTip != nullptr)
		{
			*fullTip = (m_targetGroup == 3)
				? QString::fromLocal8Bit(
					"%1：8 字节 double/f64 不能用于常值写回（单变量宽度上限 4 字节，"
					"协议里写回目标值只有 4 字节）；请改选 float 或 1/2/4 字节整型")
					.arg(picked.varName)
				: QString::fromLocal8Bit(
					"%1：8 字节 double/f64 不能用于波形注入（注入目标只支持 1/2/4 字节标量，"
					"不支持 f64）；请改选 float 或 1/2/4 字节整型")
					.arg(picked.varName);
		}
		return false;
	}

	if (ok)
	{
		if (mapped != nullptr)
		{
			*mapped = local;
		}
		return true;
	}

	const QString whyText = QString::fromLocal8Bit(why.c_str());
	QString shortText;
	if (picked.isPointer)
	{
		shortText = QString::fromLocal8Bit("指针");
	}
	else if (picked.isBitField)
	{
		shortText = QString::fromLocal8Bit("位域");
	}
	else if (picked.isStruct)
	{
		shortText = QString::fromLocal8Bit("结构体");
	}
	else if (picked.isArray)
	{
		shortText = QString::fromLocal8Bit("整块数组");
	}
	else if (picked.elfTypeInt >= 11 && picked.elfTypeInt <= 20)
	{
		/* 11~15 = long 系（目标 AArch64 LP64 占 8 字节）；16~20 = long long 系 */
		shortText = QString::fromLocal8Bit("不支持8B整型");
	}
	else if (picked.elfTypeInt == 23)
	{
		shortText = QString::fromLocal8Bit("不支持16B浮点");
	}
	else if (picked.elfTypeInt == 24)
	{
		shortText = QString::fromLocal8Bit("void 不可取值");
	}
	else
	{
		shortText = QString::fromLocal8Bit("类型不支持");
	}

	if (shortReason != nullptr)
	{
		*shortReason = shortText;
	}
	if (fullTip != nullptr)
	{
		QString tip = picked.varName + QString::fromLocal8Bit("：") + whyText;
		if ((m_targetGroup == 3 || m_targetGroup == 4)
			&& picked.elfTypeInt >= 11 && picked.elfTypeInt <= 20)
		{
			tip += (m_targetGroup == 3)
				? QString::fromLocal8Bit("；常值写回同样只支持 1/2/4 字节标量类型")
				: QString::fromLocal8Bit("；波形注入同样只支持 1/2/4 字节标量类型");
		}
		*fullTip = tip;
	}
	return false;
}

void DcVarPickerDialog::refreshListTable()
{
	mp_list->setRowCount(m_picked.size());

	for (int i = 0; i < m_picked.size(); ++i)
	{
		const DcPickedVar &picked = m_picked.at(i);

		mp_list->setItem(i, 0, new QTableWidgetItem(picked.varName));

		QString typeText = picked.typeName;
		if (picked.isArray)
		{
			typeText = QString::fromLocal8Bit("%1[]").arg(picked.typeName);
		}
		if (picked.isBitField)
		{
			typeText = QString::fromLocal8Bit("位域 %1").arg(picked.typeName);
		}
		if (picked.isPointer)
		{
			typeText = QString::fromLocal8Bit("指针 %1").arg(picked.typeName);
		}
		mp_list->setItem(i, 1, new QTableWidgetItem(typeText));

		/* 下发宽度：按目标组跑一次映射（采集允许 f64；常值写回/波形注入单变量只允许 ≤4 字节），
		   让"这个变量最终会占几字节 / 能不能下发"在选的时候就看得见；
		   不可用时列内直接显示简明原因（完整原因放 tooltip），别只写"不可用"让用户反复试。 */
		DcVarMapped mapped;
		QString shortReason;
		QString fullTip;
		const bool ok = evaluateVarWidth(picked, &mapped, &shortReason, &fullTip);

		QTableWidgetItem *widthItem = nullptr;
		if (ok)
		{
			widthItem = new QTableWidgetItem(QString::fromLocal8Bit("%1 / %2B")
				.arg(sitTypeLabel(mapped.type)).arg((int)mapped.width));
			if (mapped.abiSizeMismatch)
			{
				widthItem->setToolTip(QString::fromLocal8Bit(
					"上位机按自己的 ABI 报的是 %1 字节，目标机（ELF64/AArch64）实为 %2 字节，"
					"已按目标 ABI 取 %2 字节").arg(picked.reportedSize).arg((int)mapped.width));
			}
		}
		else
		{
			/* 数组策略（2026-11-12）：不再"自动切块"——整块数组一律不可用。
			   想采集全部元素 → 在左侧逐个选元素（每次都输入下标），槽位归属才清楚。 */
			widthItem = new QTableWidgetItem(QString::fromLocal8Bit("不可用(%1)").arg(shortReason));
			widthItem->setForeground(QBrush(QColor(200, 40, 40)));

			QString tip = fullTip;
			if (picked.isArray || picked.isStruct)
			{
				tip += QString::fromLocal8Bit(
					"\n\n数组只支持单个元素：请重新选择它，在弹出框里输入下标（如 0）。\n"
					"要看全部元素请逐个添加。");
			}
			widthItem->setToolTip(tip);
		}
		mp_list->setItem(i, 2, widthItem);

		/* 地址列：解析前显示"待解析"，解析后显示真实地址（失败标红） */
		QString addrText;
		if (picked.addrResolved)
		{
			addrText = QString::fromLatin1("0x")
				+ QString::number((qulonglong)picked.addr, 16)
					.rightJustified(8, QLatin1Char('0')).toUpper();
		}
		else if (m_addressResolved)
		{
			addrText = QString::fromLocal8Bit("未解析");
		}
		else
		{
			addrText = QString::fromLocal8Bit("确定时解析");
		}
		QTableWidgetItem *addrItem = new QTableWidgetItem(addrText);
		if (!picked.addrResolved && m_addressResolved)
		{
			addrItem->setForeground(QBrush(QColor(200, 40, 40)));
		}
		mp_list->setItem(i, 3, addrItem);
	}
}

bool DcVarPickerDialog::symbolAddressOf(const QString &varName, quint32 &addr) const
{
	addr = 0;
	if (mp_proc == nullptr)
	{
		return false;
	}

	/* 只处理顶层变量。符号表里只有符号地址：
	   "a.b"（struct 成员）与 "a[3]"（数组元素）都要再算偏移，不能直接当符号地址用。 */
	if (varName.contains(QLatin1Char('.')) || varName.contains(QLatin1Char('[')))
	{
		return false;
	}

	const QList<SymbolItem> &items = mp_proc->m_elfFileInfo.m_symbolTableInfo.m_symbolItemList;
	for (int i = 0; i < items.size(); ++i)
	{
		const SymbolItem &item = items.at(i);
		if (item.m_name != varName)
		{
			continue;
		}
		/* 只要 OBJECT（变量），且地址非 0（0 是 UND/未定义符号） */
		if (!item.isObject() || item.m_address == 0)
		{
			continue;
		}
		addr = (quint32)item.m_address;
		return true;
	}
	return false;
}

void DcVarPickerDialog::resolveAddresses()
{
	if (m_picked.isEmpty() || mp_proc == nullptr)
	{
		return;
	}

	/* 第一优先：ELF 符号表。读 readelf 时就已经在内存里了，不用起 gdb，
	   也不受"地址缓存缺失"影响。目标 ELF 是 EXEC（非 PIE），符号地址就是运行地址。 */
	QList<int> pending;
	for (int i = 0; i < m_picked.size(); ++i)
	{
		quint32 symbolAddr = 0;
		if (symbolAddressOf(m_picked.at(i).varName, symbolAddr))
		{
			m_picked[i].addr = symbolAddr;
			m_picked[i].addrResolved = true;
		}
		else
		{
			pending << i;
		}
	}

	if (pending.isEmpty())
	{
		m_addressResolved = true;
		return;
	}

	/* 第二优先：地址缓存 + gdb（struct 成员、数组元素、非 OBJECT 符号走这条）。
	   地址表里的 key 是变量名本身，数组整体（a[]）查不到——要去掉数组信息查基址。 */
	QList<GVNameType> queryList;
	QStringList queryNames;
	for (int k = 0; k < pending.size(); ++k)
	{
		const int i = pending.at(k);
		QString queryName = m_picked.at(i).varName;
		if (m_picked.at(i).isArray)
		{
			queryName = mp_proc->varNameRemoveArrayInfo(queryName);
		}
		queryNames << queryName;

		GVNameType gvInfo(queryName, m_picked.at(i).typeName);
		gvInfo.m_cpuFullName = m_cpuFullName;
		gvInfo.m_elfBaseName = m_elfBaseName;
		queryList << gvInfo;
	}

	QApplication::setOverrideCursor(Qt::WaitCursor);

	QMap<QString, QMap<QString, ElfVarProtocolInfo>> varInfoMap;
	ElfDataManager *manager = ElfDataManager::getInstance();
	manager->getElfVarProtocolInfoMap(queryList, varInfoMap);

	QApplication::restoreOverrideCursor();

	const QMap<QString, ElfVarProtocolInfo> elfMap = varInfoMap.value(m_elfBaseName);
	for (int k = 0; k < pending.size(); ++k)
	{
		const int i = pending.at(k);
		const QString queryName = queryNames.at(k);
		if (!elfMap.contains(queryName))
		{
			continue;
		}
		m_picked[i].addr = elfMap.value(queryName).m_address;
		m_picked[i].addrResolved = (m_picked[i].addr != 0);
	}

	m_addressResolved = true;
}

void DcVarPickerDialog::onAccept()
{
	/* 程序点是"这一行挂在哪执行"，没有它条目必然被 PP_NOT_ENABLED 拦住 */
	if (!m_hasSelectedPoint)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("提示"),
			QString::fromLocal8Bit("请先在左边选一个程序点。\n"
				"（条目必须挂在一个已启用的程序点上，否则下发时没有执行位置）"));
		return;
	}

	if (m_picked.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("提示"),
			QString::fromLocal8Bit("还没有选择变量。\n"
				"如果变量在 ELF 里找不到，请用「手工指定地址」。"));
		return;
	}

	/* 已选列表里若还有"下发宽度不可用"的变量（8 字节整型 / 写回或注入组的 double 等），
	   直接拦住，别把必败行带回主表 */
	QStringList unusable;
	for (int i = 0; i < m_picked.size(); ++i)
	{
		QString shortReason;
		QString fullTip;
		if (!evaluateVarWidth(m_picked.at(i), nullptr, &shortReason, &fullTip))
		{
			unusable << fullTip;
		}
	}
	if (!unusable.isEmpty())
	{
		const QString message = QString::fromLocal8Bit(
			"以下变量的「下发宽度」不可用，不能加入主表：\n  %1\n\n"
			"请先在「已选」中选中它们点「<< 移除」，或改选合法的标量类型"
			"（采集不支持 8 字节整型；常值写回与波形注入只支持 1/2/4 字节标量，不支持 double/f64）。")
			.arg(unusable.join(QString::fromLocal8Bit("\n  ")));
		setInfo(message);
		QMessageBox::warning(this, QString::fromLocal8Bit("下发宽度不可用"), message);
		return;
	}

	resolveAddresses();

	/* 把解析到的地址显示出来：用户点确定之前就能看到"哪些没解析到" */
	refreshListTable();

	int unresolved = 0;
	for (int i = 0; i < m_picked.size(); ++i)
	{
		if (!m_picked.at(i).addrResolved)
		{
			++unresolved;
		}
	}

	if (unresolved > 0)
	{
		QStringList unresolvedNames;
		for (int i = 0; i < m_picked.size(); ++i)
		{
			if (!m_picked.at(i).addrResolved)
			{
				unresolvedNames << m_picked.at(i).varName;
			}
		}
		QString nameText = unresolvedNames.mid(0, 6).join(QString::fromLocal8Bit("、"));
		if (unresolvedNames.size() > 6)
		{
			nameText += QString::fromLocal8Bit(" 等");
		}

		const int ret = QMessageBox::warning(this, QString::fromLocal8Bit("地址未解析"),
			QString::fromLocal8Bit(
				"有 %1 个变量没有解析出地址：\n%2\n\n"
				"它们既不在本 ELF 的符号表里，用 gdb 也查不到。常见原因：\n"
				"  · 这个变量不属于当前 ELF（选错了 ELF）；\n"
				"  · 变量被编译优化掉，或只在函数内部可见。\n\n"
				"仍要加入吗？加入后地址为 0，校验会拦住保存。")
				.arg(unresolved).arg(nameText),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
		if (ret != QMessageBox::Yes)
		{
			return;
		}
	}

	accept();
}

void DcVarPickerDialog::setInfo(const QString &text)
{
	if (mp_info != nullptr)
	{
		mp_info->setText(text);
	}
}
