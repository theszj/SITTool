#include "DeviceStatusBar.h"
#include <QFrame>

/*
	样式跟旧界面（同步调试页）保持一致：
	  · 外层 QFrame(Box|Raised) 描边面板
	  · 字号由父页面统一设为 12pt（见 SITTool::initMainTabWidgetUI）
	  · 项与项之间用 QFrame(VLine) 竖线分隔
*/
DeviceStatusBar::DeviceStatusBar(QWidget *parent)
	: QWidget(parent)
{
	QHBoxLayout *outerLayout = new QHBoxLayout(this);
	outerLayout->setContentsMargins(0, 0, 0, 0);
	outerLayout->setSpacing(0);

	QFrame *frame = new QFrame(this);
	frame->setFrameShape(QFrame::Box);
	frame->setFrameShadow(QFrame::Raised);
	frame->setMinimumHeight(36);
	outerLayout->addWidget(frame);

	QHBoxLayout *mainLayout = new QHBoxLayout(frame);
	mainLayout->setContentsMargins(12, 2, 12, 2);
	mainLayout->setSpacing(10);

	/* 顺序按 03 §3.6：在线数 / 配置状态 / 断点登记 / 丢包率 / 数据中断，最后放"时序拟定"提示。
	   S05 之前只有前两项 + 时序提示，缺的三项在这里补齐。 */

	mp_onlineLabel = new QLabel(QString::fromLocal8Bit("● 0/0 CPU 在线"));
	mp_onlineLabel->setMinimumHeight(30);

	mp_configLabel = new QLabel(QString::fromLocal8Bit("配置：未下发"));
	mp_configLabel->setMinimumHeight(30);

	mp_bpLabel = new QLabel(QString::fromLocal8Bit("断点：未上报"));
	mp_bpLabel->setMinimumHeight(30);

	mp_lossLabel = new QLabel(QString::fromLocal8Bit("丢包率：—"));
	mp_lossLabel->setMinimumHeight(30);

	mp_rxLabel = new QLabel(QString::fromLocal8Bit("回传：—"));
	mp_rxLabel->setMinimumHeight(30);

	mp_provisionalLabel = new QLabel(QString::fromLocal8Bit("时序为拟定值"));
	mp_provisionalLabel->setMinimumHeight(30);
	mp_provisionalLabel->setStyleSheet("color: #E67E22; font-weight: bold;");
	mp_provisionalLabel->setVisible(false);

	QFrame *sep1 = new QFrame(frame);
	sep1->setFrameShape(QFrame::VLine);
	sep1->setFrameShadow(QFrame::Sunken);

	QFrame *sep2 = new QFrame(frame);
	sep2->setFrameShape(QFrame::VLine);
	sep2->setFrameShadow(QFrame::Sunken);

	QFrame *sep3 = new QFrame(frame);
	sep3->setFrameShape(QFrame::VLine);
	sep3->setFrameShadow(QFrame::Sunken);

	QFrame *sep4 = new QFrame(frame);
	sep4->setFrameShape(QFrame::VLine);
	sep4->setFrameShadow(QFrame::Sunken);

	mainLayout->addWidget(mp_onlineLabel);
	mainLayout->addWidget(sep1);
	mainLayout->addWidget(mp_configLabel);
	mainLayout->addWidget(sep2);
	mainLayout->addWidget(mp_bpLabel);
	mainLayout->addWidget(sep3);
	mainLayout->addWidget(mp_lossLabel);
	mainLayout->addWidget(sep4);
	mainLayout->addWidget(mp_rxLabel);
	mainLayout->addStretch();
	mainLayout->addWidget(mp_provisionalLabel);
}

DeviceStatusBar::~DeviceStatusBar()
{
}

void DeviceStatusBar::slotUpdateOnlineCount(int online, int total)
{
	mp_onlineLabel->setText(QString::fromLocal8Bit("● %1/%2 CPU 在线").arg(online).arg(total));
}

void DeviceStatusBar::slotUpdateConfigStatus(const QString &status)
{
	mp_configLabel->setText(QString::fromLocal8Bit("配置：%1").arg(status));
}

void DeviceStatusBar::slotUpdateConfigStatusEx(const QString &status, int level)
{
	if (mp_configLabel == nullptr)
	{
		return;
	}

	mp_configLabel->setText(QString::fromLocal8Bit("配置：%1").arg(status));

	QString color;
	switch (level)
	{
	case 1: color = "#C05000"; break;	// 待下电重上电
	case 2: color = "#008000"; break;	// 已生效
	case 3: color = "#CC0000"; break;	// 失败
	case 4: color = "#B8860B"; break;	// S06：下发中（黄，03 §3.2.4）
	default: color.clear(); break;		// 普通
	}

	mp_configLabel->setStyleSheet(color.isEmpty()
		? QString()
		: QString("color: %1; font-weight: bold;").arg(color));
}

void DeviceStatusBar::slotTimingProvisional(bool provisional)
{
	mp_provisionalLabel->setVisible(provisional);
}

void DeviceStatusBar::slotTimingInfo(uint32_t cycleUs, bool provisional)
{
	if (mp_provisionalLabel == nullptr)
	{
		return;
	}

	/* cycleUs == 0：平台表没声明周期。这时显示"控制周期 0 ms"比不显示更糟，
	   索性把提示位留空（该位置在布局里已被 stretch 推到最右，隐藏不影响其他项）。 */
	if (cycleUs == 0)
	{
		mp_provisionalLabel->setVisible(false);
		return;
	}

	const QString period = QString::fromLocal8Bit("%1 ms")
		.arg(QString::number(double(cycleUs) / 1000.0, 'g', 4));

	mp_provisionalLabel->setText(provisional
		? QString::fromLocal8Bit("控制周期 %1（拟定值）").arg(period)
		: QString::fromLocal8Bit("控制周期 %1").arg(period));
	mp_provisionalLabel->setStyleSheet(provisional
		? QStringLiteral("color: #E67E22; font-weight: bold;")
		: QStringLiteral("color: #666666;"));
	mp_provisionalLabel->setVisible(true);
}

void DeviceStatusBar::slotUpdateBreakpoints(int used, int limit)
{
	if (mp_bpLabel == nullptr)
	{
		return;
	}

	/* S04：三种状态要分开显示，混成一个"0/0"就没人能判断是哪种情况：
	     limit <  0 → 设备明确报"不适用"（走插桩，没有断点数概念）
	     limit == 0 → 还没收到过 0x14 状态帧
	     limit >  0 → 正常 k/m */
	if (limit < 0)
	{
		mp_bpLabel->setText(QString::fromLocal8Bit("断点：不适用（插桩）"));
		return;
	}

	mp_bpLabel->setText(limit > 0
		? QString::fromLocal8Bit("断点：%1/%2").arg(used).arg(limit)
		: QString::fromLocal8Bit("断点：未上报"));
}

void DeviceStatusBar::slotUpdateLossRate(double percent)
{
	if (mp_lossLabel == nullptr)
	{
		return;
	}

	if (percent < 0.0)
	{
		mp_lossLabel->setText(QString::fromLocal8Bit("丢包率：—"));
		mp_lossLabel->setStyleSheet(QString());
		return;
	}

	mp_lossLabel->setText(QString::fromLocal8Bit("丢包率：%1%").arg(percent, 0, 'f', 2));

	// 阈值 03 §3.7 标"需核实"，先按 1% 转红提示，真值定了改这一处
	mp_lossLabel->setStyleSheet(percent >= 1.0
		? QString("color: #CC0000; font-weight: bold;")
		: QString());
}

void DeviceStatusBar::slotUpdateRxState(bool alive, const QString &lastOkText)
{
	if (mp_rxLabel == nullptr)
	{
		return;
	}

	if (alive)
	{
		mp_rxLabel->setText(QString::fromLocal8Bit("回传：正常"));
		mp_rxLabel->setStyleSheet(QString());
		return;
	}

	const QString tail = lastOkText.isEmpty() ? QString::fromLocal8Bit("—") : lastOkText;
	mp_rxLabel->setText(QString::fromLocal8Bit("回传中断 · 最后 %1").arg(tail));
	mp_rxLabel->setStyleSheet("color: #CC0000; font-weight: bold;");
}
