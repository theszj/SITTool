#include "TsDiPanel.h"

#include <QCheckBox>
#include <QFont>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWidget>

TsDiPanel::TsDiPanel(QWidget *parent)
	: QDockWidget(parent)
	, m_statusLabel(NULL)
{
	setObjectName(QString::fromLatin1("diDock"));
	setWindowTitle(QString::fromLocal8Bit("虚拟 DI"));
	setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	/* 不给关闭按钮：没有菜单能把它加回来；可移动/浮动即可 */
	setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
	setMinimumWidth(380);

	buildUi();
}

TsDiPanel::~TsDiPanel()
{
}

void TsDiPanel::buildUi()
{
	QWidget *content = new QWidget(this);
	QVBoxLayout *root = new QVBoxLayout(content);
	root->setContentsMargins(6, 6, 6, 6);
	root->setSpacing(6);

	QGridLayout *grid = new QGridLayout();
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(4);

	const char *kHeaders[6] = { "设备", "GSE", "复位", "停止", "故障复位", "写使能" };
	for (int c = 0; c < 6; ++c)
	{
		QLabel *h = new QLabel(QString::fromLocal8Bit(kHeaders[c]), content);
		QFont f = h->font();
		f.setBold(true);
		h->setFont(f);
		grid->addWidget(h, 0, c);
	}

	for (int d = 0; d < (int)ts::kDiDeviceCount; ++d)
	{
		const QString devName = QString::fromLatin1(ts::DiscreteBank::deviceName((uint8_t)d));
		QString title = devName;
		if (d == DISC_BFCC)
		{
			title += QString::fromLocal8Bit("（无实例）");
		}

		QLabel *name = new QLabel(title, content);
		if (d == DISC_BFCC)
		{
			name->setToolTip(QString::fromLocal8Bit(
				"BFCC 无以太网、无实例：动作只在本面板记录，不产生协议效果"));
		}

		DeviceRow &row = m_rows[d];
		row.nameLabel = name;

		row.gse = new QCheckBox(content);
		row.gse->setChecked(m_bank.level((uint8_t)d, SIG_GSE));
		row.gse->setToolTip(QString::fromLocal8Bit(
			"GSE 总门（高=有效）：低时其余 4 路 DI 被忽略；不拦 0x01/0x09 等以太网命令"));

		row.rst = new QPushButton(QString::fromLocal8Bit("复位"), content);
		row.rst->setCheckable(true);
		row.rst->setToolTip(QString::fromLocal8Bit(
			"DIF_RESET（上升沿触发一次，同 0x03）：cycle=0、变量回初值、GO 保持；按住不重复"));

		row.att = new QPushButton(QString::fromLocal8Bit("停止"), content);
		row.att->setCheckable(true);
		row.att->setToolTip(QString::fromLocal8Bit(
			"DIF_ATT（上升沿触发一次）：停控制律、撤 GO；不受 0x02 的“未 GO”守卫"));

		row.freset = new QPushButton(QString::fromLocal8Bit("故障复位"), content);
		row.freset->setCheckable(true);
		row.freset->setToolTip(QString::fromLocal8Bit(
			"DIF_FAIL_RESET（上升沿触发一次）：清 FAULT；网络失败置的 FAULT 不清"));

		row.wr = new QCheckBox(content);
		row.wr->setChecked(m_bank.level((uint8_t)d, SIG_FLASH_WR_EN));
		row.wr->setToolTip(QString::fromLocal8Bit(
			"DIF_FLASH_WR_EN：写使能有效值 = GSE && 本开关；低时 0x09 第一片即 fail:write_disabled"));

		connect(row.gse, &QCheckBox::toggled, this, [this, d](bool on)
		{
			onLevelToggled(d, SIG_GSE, on);
		});
		connect(row.rst, &QPushButton::toggled, this, [this, d](bool on)
		{
			onLevelToggled(d, SIG_RESET, on);
		});
		connect(row.att, &QPushButton::toggled, this, [this, d](bool on)
		{
			onLevelToggled(d, SIG_ATT, on);
		});
		connect(row.freset, &QPushButton::toggled, this, [this, d](bool on)
		{
			onLevelToggled(d, SIG_FAIL_RESET, on);
		});
		connect(row.wr, &QCheckBox::toggled, this, [this, d](bool on)
		{
			onLevelToggled(d, SIG_FLASH_WR_EN, on);
		});

		grid->addWidget(name, d + 1, 0);
		grid->addWidget(row.gse, d + 1, 1);
		grid->addWidget(row.rst, d + 1, 2);
		grid->addWidget(row.att, d + 1, 3);
		grid->addWidget(row.freset, d + 1, 4);
		grid->addWidget(row.wr, d + 1, 5);
	}

	m_statusLabel = new QLabel(QString::fromLocal8Bit(
		"就绪：GSE=高、写使能=高（与首次推给实例的值一致）"), content);
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setMinimumHeight(44);
	m_statusLabel->setStyleSheet(QString::fromLatin1(
		"color:#333;background:#F3F3F3;border:1px solid #DDDDDD;padding:4px;"));

	QPushButton *resetAll = new QPushButton(QString::fromLocal8Bit("恢复初始态"), content);
	resetAll->setToolTip(QString::fromLocal8Bit(
		"GSE=高、写使能=高、其余低；只推电平，不触发复位/停止"));
	connect(resetAll, &QPushButton::clicked, this, &TsDiPanel::onResetAllClicked);

	QLabel *hint = new QLabel(QString::fromLocal8Bit(
		"高=有效；复位/停止/故障复位为上升沿触发一次（按住不重复，需拨回再拨起）。\n"
		"GSE 低时其余 4 路被忽略（电平仍记录）；写使能 = GSE && 写使能开关。\n"
		"BFCC 无以太网实例：动作只在本面板记录，不产生协议效果。"), content);
	hint->setWordWrap(true);
	hint->setStyleSheet(QString::fromLatin1("color:#666666;"));

	root->addLayout(grid);
	root->addWidget(m_statusLabel);
	root->addWidget(resetAll);
	root->addWidget(hint);
	root->addStretch(1);

	setWidget(content);
}

void TsDiPanel::onLevelToggled(int device, int signal, bool on)
{
	if (device < 0 || device >= (int)ts::kDiDeviceCount)
	{
		return;
	}

	ts::DiEvent ev;
	if (!m_bank.setLevel((uint8_t)device, (uint8_t)signal, on, &ev))
	{
		return;		/* 电平没变（程序化设置被 QSignalBlocker 挡住时不会走到这里） */
	}

	int action = (int)ts::DiActionNone;
	if (ev.action == ts::DiActionReset || ev.action == ts::DiActionStop
		|| ev.action == ts::DiActionFailReset)
	{
		action = (int)ev.action;
	}

	pushDevice(device, action);

	const QString dev = QString::fromLatin1(ts::DiscreteBank::deviceName((uint8_t)device));
	const QString sig = signalText(signal);

	if (ev.masked)
	{
		setStatus(QString::fromLocal8Bit("%1 %2：被 GSE 屏蔽（电平已记录，未产生动作）")
				  .arg(dev).arg(sig));
	}
	else if (signal == SIG_GSE)
	{
		setStatus(on
				  ? QString::fromLocal8Bit("%1 GSE：已使能（其余 4 路放行）").arg(dev)
				  : QString::fromLocal8Bit("%1 GSE：已撤（其余 4 路忽略，写使能失效）").arg(dev));
	}
	else if (signal == SIG_FLASH_WR_EN)
	{
		setStatus(m_bank.writeEnabled((uint8_t)device)
				  ? QString::fromLocal8Bit("%1 写使能：有效（GSE 高且开关闭合）").arg(dev)
				  : QString::fromLocal8Bit("%1 写使能：无效（0x09 第一片将 fail:write_disabled）").arg(dev));
	}
	else if (action != (int)ts::DiActionNone)
	{
		const QString effect =
			(action == (int)ts::DiActionReset) ? QString::fromLocal8Bit("周期清零、变量回初值，GO 保持")
			: (action == (int)ts::DiActionStop) ? QString::fromLocal8Bit("停控制律、撤 GO")
			: QString::fromLocal8Bit("清 FAULT");
		setStatus(QString::fromLocal8Bit("%1 %2：已触发（%3）").arg(dev).arg(sig).arg(effect));
	}
	else
	{
		setStatus(QString::fromLocal8Bit("%1 %2：电平已记录").arg(dev).arg(sig));
	}
}

void TsDiPanel::onResetAllClicked()
{
	m_bank.reset();

	for (int d = 0; d < (int)ts::kDiDeviceCount; ++d)
	{
		QSignalBlocker bg(m_rows[d].gse);
		QSignalBlocker br(m_rows[d].rst);
		QSignalBlocker ba(m_rows[d].att);
		QSignalBlocker bf(m_rows[d].freset);
		QSignalBlocker bw(m_rows[d].wr);

		m_rows[d].gse->setChecked(m_bank.level((uint8_t)d, SIG_GSE));
		m_rows[d].rst->setChecked(m_bank.level((uint8_t)d, SIG_RESET));
		m_rows[d].att->setChecked(m_bank.level((uint8_t)d, SIG_ATT));
		m_rows[d].freset->setChecked(m_bank.level((uint8_t)d, SIG_FAIL_RESET));
		m_rows[d].wr->setChecked(m_bank.level((uint8_t)d, SIG_FLASH_WR_EN));
	}

	/* 只推电平，不触发动作：避免"恢复初始态"顺手复位/停机 */
	notifyAll();
	setStatus(QString::fromLocal8Bit(
		"已恢复初始态：GSE=高、写使能=高、其余低（未触发复位/停止）"));
}

void TsDiPanel::pushDevice(int device, int action)
{
	const bool gse = m_bank.gse((uint8_t)device);
	const bool wr = m_bank.writeEnabled((uint8_t)device);
	emit discreteChanged(device, gse, wr, action);
}

void TsDiPanel::notifyAll()
{
	for (int d = 0; d < (int)ts::kDiDeviceCount; ++d)
	{
		pushDevice(d, (int)ts::DiActionNone);
	}
}

void TsDiPanel::setStatus(const QString &text)
{
	if (m_statusLabel != NULL)
	{
		m_statusLabel->setText(text);
	}
}

void TsDiPanel::highlightDevice(int device)
{
	for (int d = 0; d < (int)ts::kDiDeviceCount; ++d)
	{
		QLabel *lbl = m_rows[d].nameLabel;
		if (lbl == NULL)
		{
			continue;
		}
		const QString devName = QString::fromLatin1(ts::DiscreteBank::deviceName((uint8_t)d));
		const QString base = (d == DISC_BFCC)
			? (devName + QString::fromLocal8Bit("（无实例）"))
			: devName;
		if (d == device)
		{
			lbl->setText(QString(QChar(0x25B6)) + QLatin1Char(' ') + base);
			lbl->setStyleSheet(QString::fromLatin1("color:#0078D4;font-weight:bold;"));
		}
		else
		{
			lbl->setText(base);
			lbl->setStyleSheet(QString());
		}
	}
}

QString TsDiPanel::signalText(int signal)
{
	switch (signal)
	{
	case SIG_GSE:			return QString::fromLatin1("GSE");
	case SIG_RESET:			return QString::fromLatin1("DIF_RESET");
	case SIG_ATT:			return QString::fromLatin1("DIF_ATT");
	case SIG_FAIL_RESET:	return QString::fromLatin1("DIF_FAIL_RESET");
	case SIG_FLASH_WR_EN:	return QString::fromLatin1("DIF_FLASH_WR_EN");
	default:				return QString::fromLatin1("?");
	}
}
