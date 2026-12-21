#include "UMSim_Convert.h"
#include "TargetSim/TsInstance.h"
#include "TargetSim/TsDiscrete.h"
#include "TsDiPanel.h"
#include "TsFaultPanel.h"
#include "../shared/proto/proto_def.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringList>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QScrollBar>
#include <QVBoxLayout>

#include <string.h>

namespace
{

uint16_t be16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
		| ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

uint64_t be64(const uint8_t *p)
{
	return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}

QString varTypeName(int type)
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

QString ageText(uint32_t ageMs)
{
	if (ageMs == 0xFFFFFFFFu)
	{
		return QString::fromLocal8Bit("从未");
	}
	if (ageMs < 1000u)
	{
		return QString::fromLocal8Bit("%1 ms").arg(ageMs);
	}
	return QString::fromLocal8Bit("%1 s").arg(ageMs / 1000.0, 0, 'f', 1);
}

void describeInstanceState(const ts::InstanceSnapshot &s, QString &text, QString &color)
{
	if (!s.threadRunning)
	{
		text = QString::fromLocal8Bit("未启动");
		color = QString::fromLatin1("#808080");
	}
	else if (!s.netOk)
	{
		text = QString::fromLocal8Bit("网络失败");
		color = QString::fromLatin1("#C00000");
	}
	else if (s.state == (uint8_t)SIT_DBG_STATE_FAULT)
	{
		text = QString::fromLocal8Bit("故障 FAULT");
		color = QString::fromLatin1("#C00000");
	}
	else if (!s.powered)
	{
		text = QString::fromLocal8Bit("上电中");
		color = QString::fromLatin1("#808080");
	}
	else if (!s.rtLoaded)
	{
		text = QString::fromLocal8Bit("SAFE_MODE");
		color = QString::fromLatin1("#C00000");
	}
	else if (s.coreState == 4u)
	{
		text = QString::fromLocal8Bit("已停机(可下发)");
		color = QString::fromLatin1("#0066B8");
	}
	else if (s.paused)
	{
		text = QString::fromLocal8Bit("暂停");
		color = QString::fromLatin1("#C07000");
	}
	else if (s.unregMask != 0)
	{
		text = QString::fromLocal8Bit("降级");
		color = QString::fromLatin1("#C07000");
	}
	else if (s.goActive)
	{
		text = QString::fromLocal8Bit("运行中");
		color = QString::fromLatin1("#107C10");
	}
	else
	{
		text = QString::fromLocal8Bit("就绪");
		color = QString::fromLatin1("#107C10");
	}
}

} /* namespace */

UMSim_Convert::UMSim_Convert(QWidget *parent)
	: QMainWindow(parent)
	, m_diPanel(nullptr)
	, m_faultPanel(nullptr)
	, m_refreshTimer(nullptr)
	, m_configLoaded(false)
	, m_selectedCpu(-1)
	, m_disconnectAllButton(nullptr)
	, m_allowCfgInRunCheck(nullptr)
	, m_dashBox(nullptr)
	, m_dashTitleLabel(nullptr)
	, m_dashStateLabel(nullptr)
	, m_dashSeqLabel(nullptr)
	, m_dashActionLabel(nullptr)
	, m_logCurrentOnlyCheck(nullptr)
	, m_logHeartbeatCheck(nullptr)
	, m_logClearButton(nullptr)
	, m_logOpenDiagButton(nullptr)
	, m_varSummaryLabel(nullptr)
	, m_forceAllCyclicCheck(nullptr)
	, m_lastVarSchemaVersion(0u)
	, m_lastVarSchemaCpu(-1)
	, m_packetEnableCheck(nullptr)
	, m_packetDetailCheck(nullptr)
	, m_pktCurrentOnlyCheck(nullptr)
	, m_packetClearButton(nullptr)
	, m_packetCountLabel(nullptr)
	, m_packetDropped(0)
{
	for (int i = 0; i < 5; ++i)
	{
		m_dashPpLabels[i] = nullptr;
	}
	ui.setupUi(this);

	initUI();
	initConnects();
	initTargetSim();

	/* 500 ms 取一次快照刷新卡片：比 10 ms 周期慢两个量级，
	   不参与实时路径，也不会把 UI 拖进协议层 */
	m_refreshTimer = new QTimer(this);
	m_refreshTimer->setInterval(500);
	connect(m_refreshTimer, &QTimer::timeout, this, &UMSim_Convert::refreshCards);
	m_refreshTimer->start();
}

UMSim_Convert::~UMSim_Convert()
{
	if (m_refreshTimer != nullptr)
	{
		m_refreshTimer->stop();
	}

	/* 先停线程再删对象：TsInstance 析构里还会再 stop 一次（幂等） */
	stopAllInstances();
	qDeleteAll(m_instances);
	m_instances.clear();
}

void UMSim_Convert::initUI()
{
	setWindowTitle(QString::fromLocal8Bit("目标机仿真程序 %1").arg(gp_setting->getAppVersion()));

	/* U1：重命名顶部全局按钮，消除"全部停止=断网"的歧义 */
	ui.startAllButton->setText(QString::fromLocal8Bit("一键全部上电"));
	ui.startAllButton->setToolTip(QString::fromLocal8Bit(
		"对全部 6 台重读 NVM 重新上电（未启动的先启动；新落盘配置立即生效）"));
	ui.stopAllButton->setText(QString::fromLocal8Bit("全部停机(待下发)"));
	ui.stopAllButton->setToolTip(QString::fromLocal8Bit(
		"使全部 6 台核心进入 STOP 并撤 GO，保持 UDP 在线，可随时接收 0x12 配置下发"));

	m_disconnectAllButton = new QPushButton(QString::fromLocal8Bit("断开网络"), this);
	m_disconnectAllButton->setToolTip(QString::fromLocal8Bit(
		"停止全部 6 个实例线程并关闭 UDP 套接字（彻底离线，收不到任何命令）"));
	const int stopIdx = ui.runLayout->indexOf(ui.stopAllButton);
	if (stopIdx >= 0)
	{
		ui.runLayout->insertWidget(stopIdx + 1, m_disconnectAllButton);
	}

	m_allowCfgInRunCheck = new QCheckBox(QString::fromLocal8Bit("允许运行中下发"), this);
	m_allowCfgInRunCheck->setChecked(true);
	m_allowCfgInRunCheck->setToolTip(QString::fromLocal8Bit(
		"仿真便捷开关（方案 3A）：勾选时运行中收到 0x12 直接写非活跃槽（点「重新上电」生效）；\n"
		"取消勾选则按真机 Q-06 严格门禁返回 BUSY(5)"));
	const int summaryIdx = ui.runLayout->indexOf(ui.statusSummaryLabel);
	if (summaryIdx >= 0)
	{
		ui.runLayout->insertWidget(summaryIdx, m_allowCfgInRunCheck);
	}

	ui.cycleSpin->setRange(1, 1000);
	ui.cycleSpin->setValue(10);
	ui.cycleSpin->setToolTip(QString::fromLocal8Bit(
		"改周期后点「重载配置」生效（会重建 6 个实例）"));

	const QString cfgPath = QDir::current().absoluteFilePath(QString::fromLatin1("configs/TargetSim.xml"));
	ui.configPathEdit->setText(cfgPath);
	ui.configPathEdit->setCursorPosition(0);

	ui.logEdit->setReadOnly(true);
	ui.logEdit->setMaximumBlockCount(3000);

	/* U1：事件日志顶部工具栏（仅当前 CPU / 显示心跳 / 清空 / 打开诊断日志） */
	{
		const int tabIdx = ui.mainTabWidget->indexOf(ui.tabLog);
		if (tabIdx >= 0)
		{
			ui.mainTabWidget->setTabText(tabIdx, QString::fromLocal8Bit("事件日志"));
		}
		QHBoxLayout *logBar = new QHBoxLayout();
		logBar->setSpacing(8);
		m_logCurrentOnlyCheck = new QCheckBox(QString::fromLocal8Bit("仅当前 CPU"), this);
		m_logCurrentOnlyCheck->setChecked(true);
		m_logCurrentOnlyCheck->setToolTip(QString::fromLocal8Bit(
			"只看左侧当前选中 CPU 的独立日志；取消勾选可汇总全部 6 台"));
		m_logHeartbeatCheck = new QCheckBox(QString::fromLocal8Bit("显示周期心跳"), this);
		m_logHeartbeatCheck->setChecked(false);
		m_logHeartbeatCheck->setToolTip(QString::fromLocal8Bit(
			"默认关闭以防刷屏（实时计数已在上方固定仪表显示，5 s summary 仍写入 core_diag.log）"));
		m_logClearButton = new QPushButton(QString::fromLocal8Bit("清空当前日志"), this);
		m_logOpenDiagButton = new QPushButton(QString::fromLocal8Bit("打开诊断文件"), this);
		m_logOpenDiagButton->setToolTip(QString::fromLocal8Bit(
			"用文本编辑器打开当前选中 CPU 的 core_diag.log"));
		logBar->addWidget(m_logCurrentOnlyCheck);
		logBar->addWidget(m_logHeartbeatCheck);
		logBar->addWidget(m_logClearButton);
		logBar->addWidget(m_logOpenDiagButton);
		logBar->addStretch(1);
		ui.logLayout->insertLayout(0, logBar);
	}

	/* U2：变量监视顶部工具条与 7 列定义（含「驱动」列） */
	{
		QHBoxLayout *varBar = new QHBoxLayout();
		varBar->setSpacing(8);
		m_varSummaryLabel = new QLabel(
			QString::fromLocal8Bit("当前 CPU：未加载（外部 ELF 地址自动按 自增 / 正弦 / 恒定为1 循环驱动）"), this);
		m_forceAllCyclicCheck = new QCheckBox(QString::fromLocal8Bit("固有桩变量也改用三循环"), this);
		m_forceAllCyclicCheck->setChecked(false);
		m_forceAllCyclicCheck->setToolTip(QString::fromLocal8Bit(
			"默认仅外部 ELF 变量走 自增/正弦/恒定为1，TargetSim.xml 固有 8 变量保留物理模型；\n"
			"勾选后连同已配置到本机的固有桩变量一并改用三循环（方便现场单步验证写回/采集）"));
		varBar->addWidget(m_varSummaryLabel, 1);
		varBar->addWidget(m_forceAllCyclicCheck);
		ui.varLayout->insertLayout(0, varBar);
	}

	ui.varTable->setColumnCount(7);
	ui.varTable->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLatin1("CPU")
		<< QString::fromLocal8Bit("变量")
		<< QString::fromLocal8Bit("地址")
		<< QString::fromLocal8Bit("类型")
		<< QString::fromLocal8Bit("驱动")
		<< QString::fromLocal8Bit("值")
		<< QString::fromLocal8Bit("更新时间"));
	ui.varTable->horizontalHeader()->setStretchLastSection(true);
	ui.varTable->verticalHeader()->setVisible(false);
	ui.varTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	ui.varTable->setSelectionBehavior(QAbstractItemView::SelectRows);

	ui.packetTable->setColumnCount(6);
	ui.packetTable->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLocal8Bit("时间")
		<< QString::fromLocal8Bit("方向")
		<< QString::fromLatin1("CPU")
		<< QString::fromLocal8Bit("命令")
		<< QString::fromLocal8Bit("长度")
		<< QString::fromLocal8Bit("内容"));
	ui.packetTable->horizontalHeader()->setStretchLastSection(true);
	ui.packetTable->verticalHeader()->setVisible(false);
	ui.packetTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	ui.packetTable->setSelectionBehavior(QAbstractItemView::SelectRows);

	/* TS17 / U1：报文日志开关、按 CPU 过滤与清空 */
	{
		const int pktTabIdx = ui.mainTabWidget->indexOf(ui.tabPackets);
		if (pktTabIdx >= 0)
		{
			ui.mainTabWidget->setTabText(pktTabIdx, QString::fromLocal8Bit("报文监视"));
		}
		QHBoxLayout *pktBar = new QHBoxLayout();
		pktBar->setSpacing(8);
		m_packetEnableCheck = new QCheckBox(QString::fromLocal8Bit("记录报文"), this);
		m_packetEnableCheck->setChecked(true);
		m_packetDetailCheck = new QCheckBox(QString::fromLocal8Bit("详细（含周期帧）"), this);
		m_packetDetailCheck->setChecked(false);
		m_packetDetailCheck->setToolTip(QString::fromLocal8Bit(
			"开启后 TxFrame/状态帧也进表；100 Hz × 6 台会明显变慢，排障时再开"));
		m_pktCurrentOnlyCheck = new QCheckBox(QString::fromLocal8Bit("仅当前 CPU"), this);
		m_pktCurrentOnlyCheck->setChecked(true);
		m_packetClearButton = new QPushButton(QString::fromLocal8Bit("清空"), this);
		m_packetCountLabel = new QLabel(QString::fromLocal8Bit("0 行"), this);
		pktBar->addWidget(m_packetEnableCheck);
		pktBar->addWidget(m_packetDetailCheck);
		pktBar->addWidget(m_pktCurrentOnlyCheck);
		pktBar->addWidget(m_packetClearButton);
		pktBar->addWidget(m_packetCountLabel);
		pktBar->addStretch(1);
		ui.packetLayout->insertLayout(0, pktBar);
	}

	/* TS17：配置路径可浏览（原来只能看固定路径） */
	QPushButton *browseButton = new QPushButton(QString::fromLocal8Bit("浏览…"), this);
	const int reloadIdx = ui.runLayout->indexOf(ui.reloadButton);
	if (reloadIdx >= 0)
	{
		ui.runLayout->insertWidget(reloadIdx, browseButton);
	}
	connect(browseButton, &QPushButton::clicked, this, [this]()
	{
		const QString path = QFileDialog::getOpenFileName(
			this, QString::fromLocal8Bit("选择目标机配置"), QDir::currentPath(),
			QString::fromLocal8Bit("TargetSim 配置 (*.xml);;所有文件 (*.*)"));
		if (path.isEmpty())
		{
			return;
		}
		ui.configPathEdit->setText(path);
		ui.configPathEdit->setCursorPosition(0);
		reloadConfig();
	});

	/* U1：右侧顶部固定实时仪表条（不修改 .ui，把 mainTabWidget 包进 rightPanel） */
	{
		m_dashBox = new QGroupBox(QString::fromLocal8Bit("当前 CPU 实时状态仪表"), this);
		QVBoxLayout *dashLayout = new QVBoxLayout(m_dashBox);
		dashLayout->setContentsMargins(10, 6, 10, 6);
		dashLayout->setSpacing(4);

		QHBoxLayout *row1 = new QHBoxLayout();
		row1->setSpacing(10);
		m_dashTitleLabel = new QLabel(QString::fromLocal8Bit("CPU0"), m_dashBox);
		QFont tf = m_dashTitleLabel->font();
		tf.setBold(true);
		m_dashTitleLabel->setFont(tf);
		m_dashStateLabel = new QLabel(QString::fromLocal8Bit("未启动"), m_dashBox);
		m_dashSeqLabel = new QLabel(QString::fromLocal8Bit("boot=- | 生效 seq=-"), m_dashBox);
		row1->addWidget(m_dashTitleLabel);
		row1->addWidget(m_dashStateLabel);
		row1->addWidget(m_dashSeqLabel, 1);
		dashLayout->addLayout(row1);

		QHBoxLayout *row2 = new QHBoxLayout();
		row2->setSpacing(6);
		row2->addWidget(new QLabel(QString::fromLocal8Bit("断点命中："), m_dashBox));
		for (int i = 0; i < 5; ++i)
		{
			m_dashPpLabels[i] = new QLabel(QString::fromLatin1("PP%1 0").arg(i), m_dashBox);
			m_dashPpLabels[i]->setMinimumWidth(86);
			row2->addWidget(m_dashPpLabels[i]);
		}
		row2->addStretch(1);
		dashLayout->addLayout(row2);

		m_dashActionLabel = new QLabel(
			QString::fromLocal8Bit("采集：- | 写回：- | 波形：- | TxFrame：-"), m_dashBox);
		dashLayout->addWidget(m_dashActionLabel);

		ui.mainLayout->removeWidget(ui.mainTabWidget);
		QWidget *rightPanel = new QWidget(this);
		QVBoxLayout *rightLayout = new QVBoxLayout(rightPanel);
		rightLayout->setContentsMargins(0, 0, 0, 0);
		rightLayout->setSpacing(6);
		rightLayout->addWidget(m_dashBox);
		rightLayout->addWidget(ui.mainTabWidget, 1);
		ui.mainLayout->addWidget(rightPanel, 1);
	}

	ui.instancesLabel->setText(QString::fromLocal8Bit("目标机实例（点击卡片切换视图）"));
	for (int cpuId = 0; cpuId < 6; ++cpuId)
	{
		QWidget *card = createCpuCard(cpuId);
		ui.cpuCardLayout->addWidget(card);
	}

	/* TS15c：虚拟 DI 面板（右侧 dock）。4 台设备 × 5 路，面板持有 DiscreteBank */
	m_diPanel = new TsDiPanel(this);
	addDockWidget(Qt::RightDockWidgetArea, m_diPanel);

	/* TS16c：故障注入面板填进现有 Tab（不改 .ui，代码插入） */
	m_faultPanel = new TsFaultPanel(this);
	ui.faultLayout->insertWidget(0, m_faultPanel);
	ui.faultHintLabel->setVisible(false);

	setStatusSummary(QString::fromLocal8Bit("0/6 在线"));
	statusBar()->showMessage(QString::fromLocal8Bit("就绪（点击左侧 CPU 卡片可切换独立日志/变量/报文/故障）"));
	selectCpu(0);
}

void UMSim_Convert::initConnects()
{
	connect(ui.startAllButton, &QPushButton::clicked, this, &UMSim_Convert::powerOnAllInstances);
	connect(ui.stopAllButton, &QPushButton::clicked, this, &UMSim_Convert::stopCoreAllInstances);
	connect(m_disconnectAllButton, &QPushButton::clicked, this, &UMSim_Convert::stopAllInstances);
	connect(ui.reloadButton, &QPushButton::clicked, this, &UMSim_Convert::reloadConfig);
	connect(m_allowCfgInRunCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyAllowCfgInRun();
	});
	connect(m_forceAllCyclicCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyForceAllCyclic();
	});

	/* U1：事件日志工具栏 */
	connect(m_logCurrentOnlyCheck, &QCheckBox::toggled, this, [this](bool)
	{
		reloadLogView();
	});
	connect(m_logHeartbeatCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyHeartbeatLogSetting();
	});
	connect(m_logClearButton, &QPushButton::clicked, this, [this]()
	{
		if (m_logCurrentOnlyCheck->isChecked() && m_selectedCpu >= 0 && m_selectedCpu < 6)
		{
			m_cpuLogs[m_selectedCpu].clear();
		}
		else
		{
			m_allLogs.clear();
		}
		ui.logEdit->clear();
	});
	connect(m_logOpenDiagButton, &QPushButton::clicked, this, [this]()
	{
		for (int i = 0; i < m_instances.size(); ++i)
		{
			if ((int)m_instances.at(i)->def().cpuId == m_selectedCpu)
			{
				QDesktopServices::openUrl(QUrl::fromLocalFile(m_instances.at(i)->coreDiagLogPath()));
				return;
			}
		}
	});

	/* TS17 / U1：报文日志开关、过滤与清空 */
	connect(m_packetEnableCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyPacketSettings();
	});
	connect(m_packetDetailCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyPacketSettings();
	});
	connect(m_pktCurrentOnlyCheck, &QCheckBox::toggled, this, [this](bool)
	{
		reloadPacketView();
	});
	connect(m_packetClearButton, &QPushButton::clicked, this, [this]()
	{
		ui.packetTable->setRowCount(0);
		m_pendingPackets.clear();
		if (m_pktCurrentOnlyCheck->isChecked() && m_selectedCpu >= 0 && m_selectedCpu < 6)
		{
			m_cpuPackets[m_selectedCpu].clear();
		}
		else
		{
			m_allPackets.clear();
		}
		m_packetDropped = 0;
		m_packetCountLabel->setText(QString::fromLocal8Bit("0 行"));
	});

	connect(ui.mainTabWidget, &QTabWidget::currentChanged, this, [this](int)
	{
		if (ui.mainTabWidget->currentWidget() == ui.tabVars)
		{
			updateVarTable();
		}
		else if (ui.mainTabWidget->currentWidget() == ui.tabPackets)
		{
			flushPackets();
		}
	});

	/* TS15c：面板判定出的 DI 动作 → 该 FCC 的 2 个实例 */
	connect(m_diPanel, &TsDiPanel::discreteChanged,
			this, &UMSim_Convert::onDiscreteChanged);

	/* TS16c：故障面板 → 按 CPU 分发；切换目标时立即刷新计数 */
	connect(m_faultPanel, &TsFaultPanel::applyRequested,
			this, &UMSim_Convert::onFaultApplyRequested);
	connect(m_faultPanel, &TsFaultPanel::resetAllRequested,
			this, &UMSim_Convert::onFaultResetAllRequested);
	connect(m_faultPanel, &TsFaultPanel::cpuSelectionChanged,
			this, [this](int) { refreshFaultStats(); });
}

void UMSim_Convert::initTargetSim()
{	appendLog(QString::fromLocal8Bit("TS04：单实例会话与命令路由（6 实例各自线程 + 组播收包）"));
	appendLog(QString::fromLocal8Bit("旧 UMSim 接收/解析线程已停建。"));

	if (!loadSimConfig(true))
	{
		setStatusSummary(QString::fromLocal8Bit("配置未加载"));
		return;
	}

	rebuildInstances();
	startAllInstances();
}

bool UMSim_Convert::loadSimConfig(bool verbose)
{
	QString path = ui.configPathEdit->text().trimmed();
	if (path.isEmpty())
	{
		path = QDir::current().absoluteFilePath(QString::fromLatin1("configs/TargetSim.xml"));
	}

	QString err;
	if (!m_simConfig.load(path, err))
	{
		m_configLoaded = false;
		appendLog(QString::fromLocal8Bit("配置加载失败：%1").arg(err));
		return false;
	}

	m_configLoaded = true;
	if (verbose)
	{
		appendLog(QString::fromLocal8Bit("配置：%1（实例 %2 / 点 %3 / 变量 %4，周期 %5 ms）")
				  .arg(QDir::toNativeSeparators(path))
				  .arg(m_simConfig.instances().size())
				  .arg(m_simConfig.points().size())
				  .arg(m_simConfig.vars().size())
				  .arg(m_simConfig.timing().cycleMs));
	}

	/* 周期以界面上的数值为准：加载配置时同步一次；改完点「重载配置」生效 */
	ui.cycleSpin->setValue(m_simConfig.timing().cycleMs);
	return true;
}

void UMSim_Convert::reloadConfig()
{
	appendLog(QString::fromLocal8Bit("重载配置：先停全部实例，再按新配置重建"));
	stopAllInstances();
	if (!loadSimConfig(true))
	{
		return;
	}
	rebuildInstances();
	startAllInstances();
}

/* 变量行为字符串 → 枚举（TsSimConfig 保持字符串，桩侧要枚举） */
static ts::VarBehavior behaviorFromName(const QString &s)
{
	if (s == QLatin1String("counter"))
	{
		return ts::VarCounter;
	}
	if (s == QLatin1String("sine"))
	{
		return ts::VarSine;
	}
	if (s == QLatin1String("derived"))
	{
		return ts::VarDerived;
	}
	return ts::VarConst;
}

void UMSim_Convert::rebuildInstances()
{
	qDeleteAll(m_instances);
	m_instances.clear();

	/* 本机程序点表：上电时用来做地址门禁（D4） */
	std::vector<ts::LocalPoint> localPoints;
	for (int k = 0; k < m_simConfig.points().size(); ++k)
	{
		const ts::SimPointDef &p = m_simConfig.points().at(k);
		localPoints.push_back(ts::LocalPoint(p.id, p.addr));
	}

	/* 变量表：控制律桩按名字绑定（g_pitch_cmd / g_gain_scale / ...） */
	std::vector<ts::SimVar> vars;
	for (int k = 0; k < m_simConfig.vars().size(); ++k)
	{
		const ts::SimVarDef &v = m_simConfig.vars().at(k);
		ts::SimVar sv;
		sv.name = v.name.toStdString();
		sv.addr = v.addr;
		sv.type = v.type;
		sv.width = v.width;
		sv.behavior = behaviorFromName(v.behavior);
		sv.init = v.init;
		sv.amp = v.amp;
		sv.period = v.period;
		vars.push_back(sv);
	}

	const int cycleMs = ui.cycleSpin->value();

	const QVector<ts::SimInstanceDef> &defs = m_simConfig.instances();
	for (int i = 0; i < defs.size(); ++i)
	{
		const ts::SimInstanceDef &d = defs.at(i);
		if (!d.enable)
		{
			appendLog(QString::fromLocal8Bit("实例 %1（CPU%2）在配置里未启用，跳过")
					  .arg(d.name).arg((int)d.cpuId));
			continue;
		}

		/* 不传 parent：Qt 禁止 moveToThread 带 parent 的对象；生命周期由本类管理 */
		ts::TsInstance *inst = new ts::TsInstance(d, ts::TsInstance::defaultMulticastGroup(),
												 localPoints, vars, cycleMs);
		connect(inst, &ts::TsInstance::logLine, this, &UMSim_Convert::onInstanceLog);
		connect(inst, &ts::TsInstance::packetLine, this, &UMSim_Convert::onPacketLine);
		m_instances.append(inst);
	}

	appendLog(QString::fromLocal8Bit("已创建 %1 个实例，组播组 %2，本地点表 %3 个，变量 %4 个，周期 %5 ms")
			  .arg(m_instances.size()).arg(ts::TsInstance::defaultMulticastGroup())
			  .arg(localPoints.size()).arg(vars.size()).arg(cycleMs));

	/* TS15c：面板是 DI 的唯一输入源，新实例建好后先把当前电平推一遍 */
	if (m_diPanel != nullptr)
	{
		m_diPanel->notifyAll();
	}

	/* 新实例的故障开关都是默认值，面板跟着回默认并保留当前 CPU 选择 */
	if (m_faultPanel != nullptr)
	{
		m_faultPanel->resetToDefaults();
		m_faultPanel->setSelectedCpu(m_selectedCpu);
	}
	if (m_diPanel != nullptr && m_selectedCpu >= 0)
	{
		m_diPanel->highlightDevice(m_selectedCpu / 2);
	}

	/* TS17 / U1 / U2：变量表按当前 CPU 重建；推送报文/下发门禁/心跳/三循环开关到所有实例 */
	buildVarRows();
	applyPacketSettings();
	applyAllowCfgInRun();
	applyHeartbeatLogSetting();
	applyForceAllCyclic();
}

void UMSim_Convert::startAllInstances()
{
	if (!m_configLoaded)
	{
		appendLog(QString::fromLocal8Bit("配置未加载，无法启动实例"));
		return;
	}
	if (m_instances.isEmpty())
	{
		appendLog(QString::fromLocal8Bit("没有可启动的实例"));
		return;
	}

	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->start();
	}
	statusBar()->showMessage(QString::fromLocal8Bit("已请求启动 %1 个实例").arg(m_instances.size()), 3000);
}

void UMSim_Convert::stopAllInstances()
{
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->stop();
	}
}

void UMSim_Convert::powerOnAllInstances()
{
	if (!m_configLoaded || m_instances.isEmpty())
	{
		appendLog(QString::fromLocal8Bit("配置未加载或无实例，无法上电"));
		return;
	}
	for (int i = 0; i < m_instances.size(); ++i)
	{
		ts::TsInstance *inst = m_instances.at(i);
		if (!inst->isRunning())
		{
			inst->start();
		}
		else
		{
			inst->powerOn();
		}
	}
	statusBar()->showMessage(QString::fromLocal8Bit("已向 %1 台目标机下达重新上电").arg(m_instances.size()), 3000);
}

void UMSim_Convert::stopCoreAllInstances()
{
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->stopCore();
	}
	statusBar()->showMessage(QString::fromLocal8Bit("已请求全部目标机核心停机（保持 UDP 在线，可下发配置）"), 3000);
}

void UMSim_Convert::onInstanceLog(int cpuId, const QString &text)
{
	const QString ts = QDateTime::currentDateTime().toString(QString::fromLatin1("HH:mm:ss.zzz"));
	const QString cpuLine = QString::fromLatin1("[%1] %2").arg(ts).arg(text);
	const QString allLine = QString::fromLatin1("[%1] [CPU%2] %3").arg(ts).arg(cpuId).arg(text);

	if (cpuId >= 0 && cpuId < 6)
	{
		m_cpuLogs[cpuId].append(cpuLine);
		if (m_cpuLogs[cpuId].size() > 3000)
		{
			m_cpuLogs[cpuId].removeFirst();
		}
	}
	m_allLogs.append(allLine);
	if (m_allLogs.size() > 5000)
	{
		m_allLogs.removeFirst();
	}

	const bool onlyCur = (m_logCurrentOnlyCheck == nullptr) || m_logCurrentOnlyCheck->isChecked();
	if (!onlyCur)
	{
		ui.logEdit->appendPlainText(allLine);
	}
	else if (cpuId == m_selectedCpu)
	{
		ui.logEdit->appendPlainText(cpuLine);
	}
}

/* TS15c：面板的 DI 变化 → 同 FCC 的所有实例（FCC1 → CPU0/CPU1） */
void UMSim_Convert::onDiscreteChanged(int device, bool gse, bool writeEnabled, int action)
{
	const char *devName = ts::DiscreteBank::deviceName((uint8_t)device);
	const QString prefix = QString::fromLatin1(devName);

	appendLog(QString::fromLocal8Bit("[DI] %1：GSE=%2，写使能=%3，action=%4")
			  .arg(prefix)
			  .arg(gse ? QString::fromLocal8Bit("高") : QString::fromLocal8Bit("低"))
			  .arg(writeEnabled ? QString::fromLocal8Bit("有效") : QString::fromLocal8Bit("无效"))
			  .arg(QString::fromLatin1(ts::DiscreteBank::actionName((uint8_t)action))));

	int matched = 0;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		/* 实例名 FCC1CPU1 / FCC1CPU2 以设备名开头；BFCC 没有实例 */
		if (!m_instances.at(i)->def().name.startsWith(prefix))
		{
			continue;
		}
		m_instances.at(i)->applyDiscrete(gse, writeEnabled, (uint8_t)action);
		++matched;
	}

	if (matched == 0)
	{
		appendLog(QString::fromLocal8Bit("[DI] %1 没有对应实例：动作仅记录，不产生协议效果")
				  .arg(prefix));
	}
}

/* TS16c：故障面板下发。cpuSel = -1 表示 6 台都写 */
void UMSim_Convert::onFaultApplyRequested(int cpuSel, int dropRate, int stopTxSec,
										  int corruptMode, int bpLimit, uint32_t missMask,
										  bool halfWrite, int noAckMode, bool wrongSeq,
										  int ackDelayMs)
{
	int applied = 0;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		ts::TsInstance *inst = m_instances.at(i);
		if (cpuSel >= 0 && (int)inst->def().cpuId != cpuSel)
		{
			continue;
		}
		inst->applyFaults(dropRate, stopTxSec, corruptMode, bpLimit,
						  missMask, halfWrite, noAckMode, wrongSeq, ackDelayMs);
		++applied;
	}

	const QString noAckText = (noAckMode == -1) ? QString::fromLocal8Bit("全部")
		: (noAckMode == 0 ? QString::fromLocal8Bit("关")
						  : QString::fromLocal8Bit("仅第 %1 片").arg(noAckMode));

	appendLog(QString::fromLocal8Bit(
		"[故障] %1：drop=%2% stopTx=%3s corrupt=%4 bpLimit=%5 missPp=0x%6 noAck=%7 seq+1=%8 delay=%9ms（%10 台）")
		.arg(cpuSel < 0 ? QString::fromLocal8Bit("全部 CPU") : QString::fromLatin1("CPU%1").arg(cpuSel))
		.arg(dropRate).arg(stopTxSec).arg(corruptMode).arg(bpLimit)
		.arg(missMask, 4, 16, QLatin1Char('0'))
		.arg(noAckText)
		.arg(wrongSeq ? QString::fromLocal8Bit("是") : QString::fromLocal8Bit("否"))
		.arg(ackDelayMs).arg(applied));

	refreshFaultStats();
}

void UMSim_Convert::onFaultResetAllRequested()
{
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->resetFaults();
	}
	appendLog(QString::fromLocal8Bit("[故障] 全部 CPU 关闭故障（bpLimit=5）"));
	refreshFaultStats();
}

/* TS16c：把快照里的故障计数写到面板（500 ms 一次） */
void UMSim_Convert::refreshFaultStats()
{
	if (m_faultPanel == nullptr)
	{
		return;
	}

	const int sel = m_faultPanel->selectedCpu();
	uint32_t txDrop = 0;
	uint32_t ackDrop = 0;
	uint32_t miss = 0;
	uint32_t cfgCorrupt = 0;
	uint32_t cfgHalf = 0;
	uint32_t bpChanges = 0;
	bool stopped = false;
	int count = 0;
	int bpMin = -1;
	int bpMax = -1;

	for (int i = 0; i < m_instances.size(); ++i)
	{
		ts::TsInstance *inst = m_instances.at(i);
		if (sel >= 0 && (int)inst->def().cpuId != sel)
		{
			continue;
		}
		const ts::InstanceSnapshot s = inst->snapshot();
		txDrop += s.faultTxDropped;
		ackDrop += s.faultAcksDropped;
		miss += s.faultMissSuppressed;
		cfgCorrupt += s.faultCfgCorrupt;
		cfgHalf += s.faultCfgHalfWrite;
		bpChanges += s.faultBpChanges;
		stopped = stopped || s.faultTxStopped;

		const int bp = (int)s.bpLimit;
		if (bpMin < 0 || bp < bpMin)
		{
			bpMin = bp;
		}
		if (bpMax < 0 || bp > bpMax)
		{
			bpMax = bp;
		}
		++count;
	}

	const QString target = (sel < 0) ? QString::fromLocal8Bit("全部 CPU")
									 : QString::fromLatin1("CPU%1").arg(sel);
	const QString bpText = (bpMin < 0) ? QString::fromLatin1("-")
		: (bpMin == bpMax ? QString::number(bpMin)
						  : QString::fromLatin1("%1~%2").arg(bpMin).arg(bpMax));

	const QString text = QString::fromLocal8Bit(
		"目标 %1（%2 台）；bpLimit %3\n"
		"Tx 丢 %4 / 停发 %5；CfgAck 丢 %6；miss 抑制 %7\n"
		"配置损坏 %8 / 半写 %9；bp 变更 %10")
		.arg(target).arg(count).arg(bpText)
		.arg(txDrop)
		.arg(stopped ? QString::fromLocal8Bit("是") : QString::fromLocal8Bit("否"))
		.arg(ackDrop).arg(miss)
		.arg(cfgCorrupt).arg(cfgHalf).arg(bpChanges);

	m_faultPanel->setStatsText(text);
}

/* ------------------------------------------------------------------
 * TS17：变量监视表
 * ------------------------------------------------------------------ */

void UMSim_Convert::buildVarRows()
{
	m_varRows.clear();
	ui.varTable->setRowCount(0);

	ts::TsInstance *inst = nullptr;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if ((int)m_instances.at(i)->def().cpuId == m_selectedCpu)
		{
			inst = m_instances.at(i);
			break;
		}
	}
	if (inst == nullptr)
	{
		m_lastVarSchemaVersion = 0u;
		m_lastVarSchemaCpu = m_selectedCpu;
		if (m_varSummaryLabel != nullptr)
		{
			m_varSummaryLabel->setText(QString::fromLocal8Bit("当前 CPU：未启动"));
		}
		return;
	}

	const ts::InstanceSnapshot s = inst->snapshot();
	const QVector<ts::VarWatchRow> rows = inst->varWatchRows();
	const QString cpuName = inst->def().name;

	for (int v = 0; v < rows.size(); ++v)
	{
		const ts::VarWatchRow &r = rows.at(v);
		const int row = ui.varTable->rowCount();
		ui.varTable->insertRow(row);

		ui.varTable->setItem(row, 0, new QTableWidgetItem(cpuName));
		ui.varTable->setItem(row, 1, new QTableWidgetItem(r.name));
		ui.varTable->setItem(row, 2, new QTableWidgetItem(
			QString::fromLatin1("0x") + QString::fromLatin1("%1")
				.arg(r.addr, 8, 16, QLatin1Char('0')).toUpper()));
		ui.varTable->setItem(row, 3, new QTableWidgetItem(varTypeName(r.type)));
		ui.varTable->setItem(row, 4, new QTableWidgetItem(r.driver));
		ui.varTable->setItem(row, 5, new QTableWidgetItem(formatVarValue(r.snap, r.type, r.width)));
		ui.varTable->setItem(row, 6, new QTableWidgetItem(ageText(r.snap.ageMs)));

		m_varRows.push_back(VarRow((int)inst->def().cpuId, v));
	}

	m_lastVarSchemaVersion = s.varSchemaVersion;
	m_lastVarSchemaCpu = m_selectedCpu;
	if (m_varSummaryLabel != nullptr)
	{
		m_varSummaryLabel->setText(QString::fromLocal8Bit(
			"当前 %1：共 %2 个监视变量（自动装配外部/三循环 ELF %3 个）")
			.arg(cpuName).arg(rows.size()).arg(s.dynVarCount));
	}

	ui.varTable->resizeColumnsToContents();
}

void UMSim_Convert::updateVarTable()
{
	ts::TsInstance *inst = nullptr;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if ((int)m_instances.at(i)->def().cpuId == m_selectedCpu)
		{
			inst = m_instances.at(i);
			break;
		}
	}
	if (inst == nullptr)
	{
		return;
	}

	const ts::InstanceSnapshot s = inst->snapshot();
	if (m_selectedCpu != m_lastVarSchemaCpu || s.varSchemaVersion != m_lastVarSchemaVersion)
	{
		buildVarRows();
		return;
	}

	const QVector<ts::VarWatchRow> rows = inst->varWatchRows();
	if (rows.size() != ui.varTable->rowCount())
	{
		buildVarRows();
		return;
	}

	for (int row = 0; row < rows.size(); ++row)
	{
		const ts::VarWatchRow &r = rows.at(row);
		QTableWidgetItem *item = ui.varTable->item(row, 4);
		if (item != nullptr)
		{
			item->setText(r.driver);
		}
		item = ui.varTable->item(row, 5);
		if (item != nullptr)
		{
			item->setText(formatVarValue(r.snap, r.type, r.width));
		}
		item = ui.varTable->item(row, 6);
		if (item != nullptr)
		{
			item->setText(ageText(r.snap.ageMs));
		}
	}
}

QString UMSim_Convert::formatVarValue(const ts::VarValueSnap &v, int type, int width) const
{
	if (!v.valid)
	{
		return QString::fromLocal8Bit("—");
	}

	switch (type)
	{
	case SIT_TYPE_U8:
		return QString::number((uint)v.raw[0]);
	case SIT_TYPE_I8:
		return QString::number((int)(int8_t)v.raw[0]);
	case SIT_TYPE_U16:
		return QString::number((uint)be16(v.raw));
	case SIT_TYPE_I16:
		return QString::number((int)(int16_t)be16(v.raw));
	case SIT_TYPE_U32:
		return QString::number((uint)be32(v.raw));
	case SIT_TYPE_I32:
		return QString::number((int)(int32_t)be32(v.raw));
	case SIT_TYPE_F32:
		{
			const uint32_t u = be32(v.raw);
			float f;
			memcpy(&f, &u, sizeof(f));
			return QString::number((double)f, 'g', 9);
		}
	case SIT_TYPE_F64:
		{
			const uint64_t u = be64(v.raw);
			double d;
			memcpy(&d, &u, sizeof(d));
			return QString::number(d, 'g', 12);
		}
	case SIT_TYPE_BOOL:
		return v.raw[0] != 0 ? QString::fromLocal8Bit("true") : QString::fromLocal8Bit("false");
	default:
		break;
	}

	/* array/struct 或未知类型：显示前 8 字节 hex */
	const int n = (width < 8) ? width : 8;
	QString hex;
	for (int i = 0; i < n; ++i)
	{
		if (i != 0)
		{
			hex += QLatin1Char(' ');
		}
		hex += QString::fromLatin1("%1").arg((int)v.raw[i], 2, 16, QLatin1Char('0')).toUpper();
	}
	if (width > 8)
	{
		hex += QString::fromLatin1(" ...");
	}
	return hex;
}

/* ------------------------------------------------------------------
 * TS17：报文日志
 * ------------------------------------------------------------------ */

void UMSim_Convert::onPacketLine(int cpuId, bool tx, uint16_t cmd, int len, const QString &hex)
{
	if (m_packetEnableCheck == nullptr || !m_packetEnableCheck->isChecked())
	{
		return;
	}

	QStringList row;
	row << QDateTime::currentDateTime().toString(QString::fromLatin1("HH:mm:ss.zzz"))
		<< (tx ? QString::fromLocal8Bit("发") : QString::fromLocal8Bit("收"))
		<< QString::fromLatin1("CPU%1").arg(cpuId)
		<< (QString::fromLatin1("0x") + QString::fromLatin1("%1")
				.arg((int)cmd, 2, 16, QLatin1Char('0')).toUpper())
		<< QString::number(len)
		<< hex;

	PacketEntry entry;
	entry.cpuId = cpuId;
	entry.cols = row;
	m_pendingPackets.push_back(entry);

	if (m_pendingPackets.size() > 5000)
	{
		m_pendingPackets.remove(0, m_pendingPackets.size() - 5000);
		++m_packetDropped;
	}
}

void UMSim_Convert::flushPackets()
{
	if (m_pendingPackets.isEmpty())
	{
		return;
	}

	const bool onlyCur = (m_pktCurrentOnlyCheck == nullptr) || m_pktCurrentOnlyCheck->isChecked();
	const bool tabVisible = (ui.mainTabWidget->currentWidget() == ui.tabPackets);

	QScrollBar *bar = ui.packetTable->verticalScrollBar();
	const bool atBottom = (bar == nullptr) || (bar->value() >= bar->maximum() - 2);

	if (tabVisible)
	{
		ui.packetTable->setUpdatesEnabled(false);
	}
	for (int i = 0; i < m_pendingPackets.size(); ++i)
	{
		const PacketEntry &pe = m_pendingPackets.at(i);
		if (pe.cpuId >= 0 && pe.cpuId < 6)
		{
			m_cpuPackets[pe.cpuId].push_back(pe.cols);
			if (m_cpuPackets[pe.cpuId].size() > 2000)
			{
				m_cpuPackets[pe.cpuId].remove(0, m_cpuPackets[pe.cpuId].size() - 2000);
			}
		}
		m_allPackets.push_back(pe);
		if (m_allPackets.size() > 5000)
		{
			m_allPackets.remove(0, m_allPackets.size() - 5000);
		}

		if (tabVisible && (!onlyCur || pe.cpuId == m_selectedCpu))
		{
			const int r = ui.packetTable->rowCount();
			ui.packetTable->insertRow(r);
			for (int c = 0; c < pe.cols.size() && c < ui.packetTable->columnCount(); ++c)
			{
				ui.packetTable->setItem(r, c, new QTableWidgetItem(pe.cols.at(c)));
			}
		}
	}
	m_pendingPackets.clear();

	if (tabVisible)
	{
		if (ui.packetTable->rowCount() > 5000)
		{
			ui.packetTable->model()->removeRows(0, ui.packetTable->rowCount() - 5000);
		}
		ui.packetTable->setUpdatesEnabled(true);
		if (m_packetCountLabel != nullptr)
		{
			m_packetCountLabel->setText(QString::fromLocal8Bit("%1 行%2")
				.arg(ui.packetTable->rowCount())
				.arg(m_packetDropped > 0
					 ? QString::fromLocal8Bit("（缓冲丢 %1）").arg(m_packetDropped)
					 : QString()));
		}
		if (atBottom)
		{
			ui.packetTable->scrollToBottom();
		}
	}
}

void UMSim_Convert::reloadPacketView()
{
	flushPackets();
	const bool onlyCur = (m_pktCurrentOnlyCheck == nullptr) || m_pktCurrentOnlyCheck->isChecked();
	ui.packetTable->setUpdatesEnabled(false);
	ui.packetTable->setRowCount(0);

	if (onlyCur && m_selectedCpu >= 0 && m_selectedCpu < 6)
	{
		const QVector<QStringList> &rows = m_cpuPackets[m_selectedCpu];
		for (int i = 0; i < rows.size(); ++i)
		{
			const QStringList &cols = rows.at(i);
			const int r = ui.packetTable->rowCount();
			ui.packetTable->insertRow(r);
			for (int c = 0; c < cols.size() && c < ui.packetTable->columnCount(); ++c)
			{
				ui.packetTable->setItem(r, c, new QTableWidgetItem(cols.at(c)));
			}
		}
	}
	else
	{
		for (int i = 0; i < m_allPackets.size(); ++i)
		{
			const QStringList &cols = m_allPackets.at(i).cols;
			const int r = ui.packetTable->rowCount();
			ui.packetTable->insertRow(r);
			for (int c = 0; c < cols.size() && c < ui.packetTable->columnCount(); ++c)
			{
				ui.packetTable->setItem(r, c, new QTableWidgetItem(cols.at(c)));
			}
		}
	}
	ui.packetTable->setUpdatesEnabled(true);
	if (m_packetCountLabel != nullptr)
	{
		m_packetCountLabel->setText(QString::fromLocal8Bit("%1 行").arg(ui.packetTable->rowCount()));
	}
	ui.packetTable->scrollToBottom();
}

void UMSim_Convert::applyPacketSettings()
{
	const bool enabled = (m_packetEnableCheck != nullptr) && m_packetEnableCheck->isChecked();
	const bool detail = (m_packetDetailCheck != nullptr) && m_packetDetailCheck->isChecked();

	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->setPacketLog(enabled, detail);
	}
	if (!enabled)
	{
		m_pendingPackets.clear();
	}
}

void UMSim_Convert::applyAllowCfgInRun()
{
	const bool allow = (m_allowCfgInRunCheck != nullptr) && m_allowCfgInRunCheck->isChecked();
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->setAllowCfgInRun(allow);
	}
}

void UMSim_Convert::applyHeartbeatLogSetting()
{
	const bool show = (m_logHeartbeatCheck != nullptr) && m_logHeartbeatCheck->isChecked();
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->setShowHeartbeatLog(show);
	}
}

void UMSim_Convert::applyForceAllCyclic()
{
	const bool on = (m_forceAllCyclicCheck != nullptr) && m_forceAllCyclicCheck->isChecked();
	for (int i = 0; i < m_instances.size(); ++i)
	{
		m_instances.at(i)->setForceAllCyclic(on);
	}
}

void UMSim_Convert::clearNvmOnCard(int cpuId)
{
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if ((int)m_instances.at(i)->def().cpuId == cpuId)
		{
			m_instances.at(i)->clearNvm();
			return;
		}
	}
	appendLog(QString::fromLocal8Bit("CPU%1 没有对应实例，无法清 NVM").arg(cpuId));
}

void UMSim_Convert::powerOnOnCard(int cpuId)
{
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if ((int)m_instances.at(i)->def().cpuId == cpuId)
		{
			m_instances.at(i)->powerOn();
			return;
		}
	}
	appendLog(QString::fromLocal8Bit("CPU%1 没有对应实例，无法上电").arg(cpuId));
}

void UMSim_Convert::refreshCards()
{
	if (m_instances.isEmpty())
	{
		updateSummary();
		refreshFaultStats();
		flushPackets();
		return;
	}

	for (int i = 0; i < m_instances.size(); ++i)
	{
		const ts::InstanceSnapshot s = m_instances.at(i)->snapshot();
		if ((int)s.cpuId >= m_cpuCards.size())
		{
			continue;
		}
		CpuCardUi &card = m_cpuCards[(int)s.cpuId];

		QString text;
		QString color;
		describeInstanceState(s, text, color);
		card.stateLabel->setText(text);
		card.stateLabel->setStyleSheet(QString::fromLatin1("color:%1;font-weight:bold;").arg(color));

		card.seqLabel->setText(QString::fromLatin1("boot %1   active %2(%3)   pending %4")
							   .arg(s.bootSeq).arg(s.activeSeq)
							   .arg(s.cfgSlot != 0 ? QString(QChar(s.cfgSlot)) : QString::fromLatin1("-"))
							   .arg(s.pendingSeq));

		const bool hasPending = (s.pendingSeq != 0u && s.pendingSeq != s.activeSeq);
		card.powerButton->setStyleSheet(
			hasPending
			? QString::fromLatin1("background-color:#FFF4CE;border:1px solid #C87F00;color:#8A5300;font-weight:bold;")
			: QString());
		card.powerButton->setToolTip(
			hasPending
			? QString::fromLocal8Bit("新配置已落盘（pending seq=%1），点击「重新上电」立即生效").arg(s.pendingSeq)
			: QString::fromLocal8Bit("重新上电：重读 nvm_a/b，boot.seq+1，重新登记断点"));

		const QString bpText = (s.bpLimit == 0xFF)
			? QString::fromLatin1("-/-")
			: QString::fromLatin1("%1/%2").arg((int)s.bpUsed).arg((int)s.bpLimit);
		const QString rxText = (s.lastRxAgeMs == 0xFFFFFFFFu)
			? QString::fromLocal8Bit("从未")
			: QString::fromLocal8Bit("%1ms").arg(s.lastRxAgeMs);
		card.statLabel->setText(QString::fromLocal8Bit("bp %1  tx %2  drop %3  rx %4")
							   .arg(bpText)
							   .arg(s.txDataFrames)
							   .arg(s.txDrop + s.faultTxDropped)
							   .arg(rxText));

		card.stopRunButton->setEnabled(s.threadRunning);
		const bool stoppedOrWait = (s.coreState == 4u) || (s.rtLoaded && !s.goActive);
		card.stopRunButton->setText(stoppedOrWait
									? QString::fromLocal8Bit("运行")
									: QString::fromLocal8Bit("停机"));

		card.statLabel->setToolTip(QString::fromLocal8Bit(
			"命令帧 %1\n非法帧 %2\n自身应答回环 %3\n发送失败 %4\n0x14 请求 %5\n"
			"tick %6，最大间隔 %7 us\n最近收包 %8\n周期上报 %9\n"
			"配置分片 %10/%11（已提交 %12 次，末次 result %13）\nNVM %14\n"
			"运行态：%15，组 %16，槽位 %17，断点 %18/%19，unreg 0x%20\n"
			"地址不符 %21 点，丢弃采集 %22 条\n"
			"控制周期 %23 拍（漏 %24），间隔 %25~%26 us，末拍 %27 us\n"
			"PP 命中 %28\n"
			"采集 %29 条（成功 %30 次）\n"
			"采集异常：未映射 %31，槽位越界 %32，宽度非法 %33，ppId 越界 %34，跨组 %35\n"
			"写回 %36 条（写 %37 次，恢复 %38 次）\n"
			"写回异常：slot 越界 %39，配置非法 %40，未映射 %41\n"
			"波形 %42 条（写 %43 次）\n"
			"波形异常：配置非法 %44，未映射 %45\n"
			"回传 TxFrame %46 帧（incomplete %47），下一包号 %48\n"
			"本拍漏点 0x%49")
			.arg(s.rxCommands).arg(s.parseErrors).arg(s.ignoredAcks).arg(s.txDrop)
			.arg(s.statusReqCount).arg(s.tickCount).arg(s.maxTickGapUs)
			.arg(s.lastRxAgeMs == 0xFFFFFFFFu
				 ? QString::fromLocal8Bit("从未")
				 : QString::fromLocal8Bit("%1 ms 前").arg(s.lastRxAgeMs))
			.arg(s.statusPeriodic ? QString::fromLocal8Bit("开") : QString::fromLocal8Bit("关"))
			.arg(s.cfgFragRecv).arg(s.cfgFragCnt).arg(s.cfgCommits).arg((int)s.cfgLastResult)
			.arg(s.cfgReady ? QString::fromLocal8Bit("可用") : QString::fromLocal8Bit("不可用"))
			.arg(s.rtLoaded ? QString::fromLocal8Bit("已加载") : QString::fromLocal8Bit("未加载"))
			.arg((int)s.rtGroups).arg(s.rtSlots)
			.arg((int)s.bpUsed).arg((int)s.bpLimit)
			.arg((int)s.unregMask, 4, 16, QLatin1Char('0'))
			.arg(s.addrMismatch).arg(s.sampleRejected)
			.arg(s.cyclesRun).arg(s.missedCycles)
			.arg(s.cycleMinUs).arg(s.cycleMaxUs).arg(s.cycleLastUs)
			.arg(QString::fromLatin1("0:%1 1:%2 2:%3 3:%4 4:%5")
				 .arg(s.hitCount[0]).arg(s.hitCount[1]).arg(s.hitCount[2])
				 .arg(s.hitCount[3]).arg(s.hitCount[4]))
			.arg(s.sampleEntries).arg(s.sampleRuns)
			.arg(s.sampleUnmapped).arg(s.sampleSlotErr).arg(s.sampleBadWidth)
			.arg(s.sampleBadPp).arg(s.sampleCrossGroup)
			.arg(s.writeEntries).arg(s.writeWrites).arg(s.writeRestores)
			.arg(s.writeWrapErr).arg(s.writeBadCfg).arg(s.writeUnmapped)
			.arg(s.waveEntries).arg(s.waveApplied)
			.arg(s.waveBadCfg).arg(s.waveUnmapped)
			.arg(s.txDataFrames).arg(s.txIncompleteFrames).arg((int)s.txPktSeq)
			.arg((int)s.missMask, 4, 16, QLatin1Char('0')));

		/* TS13：构型结果追加一行（不塞进上面 49 个占位符，免得数错） */
		{
			QString tip = card.statLabel->toolTip();
			tip += QString::fromLocal8Bit("\n构型 %1（%2 个 ELF）")
				.arg(s.configStatus == 1 ? QString::fromLocal8Bit("成功")
					 : s.configStatus == 2 ? QString::fromLocal8Bit("失败")
					 : QString::fromLocal8Bit("未请求"))
				.arg((int)s.configElfCount);

			/* TS14：固化进度（目标机侧已写片数 / 总片数） */
			const uint32_t fragTotal = (s.solTotalBytes + 1023u) / 1024u;
			tip += QString::fromLocal8Bit("\n固化 %1/%2 片%3（crc32 0x%4）")
				.arg(s.solFragments).arg(fragTotal)
				.arg(s.solCompleted ? QString::fromLocal8Bit("，已校验") : QString())
				.arg(s.solCrc32, 8, 16, QLatin1Char('0'));

			/* TS15：DI 状态（面板推给本实例的值） */
			tip += QString::fromLocal8Bit("\nDI：GSE %1，写使能 %2，最近动作 %3（累计 %4）")
				.arg(s.diGse ? QString::fromLocal8Bit("高") : QString::fromLocal8Bit("低"))
				.arg(s.diFlashWrEn ? QString::fromLocal8Bit("有效") : QString::fromLocal8Bit("无效"))
				.arg(QString::fromLatin1(ts::DiscreteBank::actionName(s.diLastAction)))
				.arg(s.diActions);

			card.statLabel->setToolTip(tip);
		}
	}

	updateSummary();
	updateDashboard();
	refreshFaultStats();

	/* TS17：变量页可见才刷新；报文始终入缓冲并分桶 */
	if (ui.mainTabWidget->currentWidget() == ui.tabVars)
	{
		updateVarTable();
	}
	flushPackets();
}

void UMSim_Convert::updateDashboard()
{
	if (m_dashTitleLabel == nullptr)
	{
		return;
	}
	ts::TsInstance *inst = nullptr;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if ((int)m_instances.at(i)->def().cpuId == m_selectedCpu)
		{
			inst = m_instances.at(i);
			break;
		}
	}
	if (inst == nullptr)
	{
		m_dashTitleLabel->setText(QString::fromLocal8Bit("CPU%1（未就绪）").arg(m_selectedCpu));
		m_dashStateLabel->setText(QString::fromLocal8Bit("未启动"));
		m_dashStateLabel->setStyleSheet(QString::fromLatin1("color:#808080;"));
		m_dashSeqLabel->setText(QString::fromLocal8Bit("boot=- | 生效 seq=- | 待生效: -"));
		for (int i = 0; i < 5; ++i)
		{
			m_dashPpLabels[i]->setText(QString::fromLatin1("PP%1 -").arg(i));
			m_dashPpLabels[i]->setStyleSheet(QString::fromLatin1("color:#808080;padding:2px 6px;border:1px solid #DDD;border-radius:3px;"));
		}
		m_dashActionLabel->setText(QString::fromLocal8Bit("采集：- | 写回：- | 波形：- | TxFrame：-"));
		return;
	}

	const ts::InstanceSnapshot s = inst->snapshot();
	m_dashTitleLabel->setText(QString::fromLatin1("%1 (CPU%2) | %3:%4")
		.arg(inst->def().name).arg((int)s.cpuId)
		.arg(ts::TsInstance::defaultMulticastGroup()).arg((int)s.port));

	QString stText;
	QString stColor;
	describeInstanceState(s, stText, stColor);
	m_dashStateLabel->setText(QString::fromLatin1("[%1]").arg(stText));
	m_dashStateLabel->setStyleSheet(QString::fromLatin1("color:%1;font-weight:bold;").arg(stColor));

	const bool hasPending = (s.pendingSeq != 0u && s.pendingSeq != s.activeSeq);
	const QString slotStr = (s.cfgSlot != 0) ? QString(QChar(s.cfgSlot)) : QString::fromLatin1("-");
	const QString pendingStr = hasPending
		? QString::fromLocal8Bit("seq=%1(待上电)").arg(s.pendingSeq)
		: QString::fromLocal8Bit("无");
	m_dashSeqLabel->setText(QString::fromLocal8Bit("boot=%1 | 生效 seq=%2(槽%3) | 待生效: %4 | 拍=%5")
		.arg(s.bootSeq).arg(s.activeSeq).arg(slotStr).arg(pendingStr).arg(s.cyclesRun));

	for (int i = 0; i < 5; ++i)
	{
		const bool reg = (s.registeredMask & (1u << i)) != 0;
		const bool unreg = (s.unregMask & (1u << i)) != 0;
		const bool miss = (s.missMask & (1u << i)) != 0;
		const uint32_t hits = s.hitCount[i];
		QString lbl;
		QString css;
		if (miss)
		{
			lbl = QString::fromLocal8Bit("PP%1 ! %2(漏)").arg(i).arg(hits);
			css = QString::fromLatin1("color:#A4262C;background:#FDE7E9;border:1px solid #D13438;padding:2px 6px;border-radius:3px;font-weight:bold;");
		}
		else if (reg && hits > 0u)
		{
			lbl = QString::fromLatin1("PP%1 ").arg(i) + QString(QChar(0x2713)) + QString::fromLatin1(" %1").arg(hits);
			css = QString::fromLatin1("color:#107C10;background:#DFF6DD;border:1px solid #107C10;padding:2px 6px;border-radius:3px;font-weight:bold;");
		}
		else if (reg)
		{
			lbl = QString::fromLatin1("PP%1 ").arg(i) + QString(QChar(0x2022)) + QString::fromLatin1(" 0");
			css = QString::fromLatin1("color:#005A9E;background:#EFF6FC;border:1px solid #0078D4;padding:2px 6px;border-radius:3px;");
		}
		else if (unreg)
		{
			lbl = QString::fromLatin1("PP%1 ").arg(i) + QString(QChar(0x00D7)) + QString::fromLocal8Bit(" 未登记");
			css = QString::fromLatin1("color:#8A5300;background:#FFF4CE;border:1px solid #C87F00;padding:2px 6px;border-radius:3px;");
		}
		else
		{
			lbl = QString::fromLatin1("PP%1 ").arg(i) + QString(QChar(0x25CB)) + QString::fromLatin1(" 0");
			css = QString::fromLatin1("color:#777;background:#F5F5F5;border:1px solid #DDD;padding:2px 6px;border-radius:3px;");
		}
		m_dashPpLabels[i]->setText(lbl);
		m_dashPpLabels[i]->setStyleSheet(css);
	}

	m_dashActionLabel->setText(QString::fromLocal8Bit(
		"采集 %1条(%2次) | 写回 %3条(写%4次) | 波形 %5条(注入%6次) | TxFrame %7帧 | "
		"异常: pre_err=%8 hook_err=%9 drop=%10 hviol=%11")
		.arg(s.sampleEntries).arg(s.sampleRuns)
		.arg(s.writeEntries).arg(s.writeWrites)
		.arg(s.waveEntries).arg(s.waveApplied)
		.arg(s.txDataFrames)
		.arg(s.corePreErr).arg(s.coreHookErr).arg(s.txDrop + s.faultTxDropped).arg(s.coreHookViol));
}

void UMSim_Convert::updateSummary()
{
	int online = 0;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		if (m_instances.at(i)->snapshot().netOk)
		{
			++online;
		}
	}
	setStatusSummary(QString::fromLocal8Bit("%1/%2 在线").arg(online).arg(m_instances.size()));
}

QWidget *UMSim_Convert::createCpuCard(int cpuId)
{
	QGroupBox *card = new QGroupBox(this);
	card->setTitle(QString::fromLatin1("CPU%1").arg(cpuId));
	card->setProperty("cpuId", cpuId);
	card->setCursor(Qt::PointingHandCursor);
	card->installEventFilter(this);

	QGridLayout *grid = new QGridLayout(card);
	grid->setContentsMargins(8, 6, 8, 6);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(3);

	CpuCardUi c;
	c.box = card;
	c.nameLabel = new QLabel(QString::fromLatin1("FCC%1CPU%2")
		.arg(cpuId / 2 + 1)
		.arg(cpuId % 2 + 1), card);
	QFont nameFont = c.nameLabel->font();
	nameFont.setBold(true);
	c.nameLabel->setFont(nameFont);
	c.nameLabel->setProperty("cpuId", cpuId);
	c.nameLabel->installEventFilter(this);

	c.stateLabel = new QLabel(QString::fromLocal8Bit("未启动"), card);
	c.stateLabel->setStyleSheet(QString::fromLatin1("color:#808080;"));
	c.stateLabel->setProperty("cpuId", cpuId);
	c.stateLabel->installEventFilter(this);

	c.seqLabel = new QLabel(QString::fromLatin1("boot -   active -   pending -"), card);
	c.seqLabel->setProperty("cpuId", cpuId);
	c.seqLabel->installEventFilter(this);

	c.statLabel = new QLabel(QString::fromLocal8Bit("bp -/-   tx 0   drop 0"), card);
	c.statLabel->setProperty("cpuId", cpuId);
	c.statLabel->installEventFilter(this);

	c.powerButton = new QPushButton(QString::fromLocal8Bit("重新上电"), card);
	c.clearNvmButton = new QPushButton(QString::fromLocal8Bit("清配置"), card);
	c.stopRunButton = new QPushButton(QString::fromLocal8Bit("停机"), card);
	c.powerButton->setEnabled(true);
	c.clearNvmButton->setEnabled(true);
	c.stopRunButton->setEnabled(true);
	c.powerButton->setToolTip(QString::fromLocal8Bit(
		"重新上电：重读 nvm_a/b，boot.seq+1，重新登记断点"));
	c.clearNvmButton->setToolTip(QString::fromLocal8Bit(
		"清空 nvm/cpuN 配置槽（nvm_a.bin / nvm_b.bin / active.txt），不影响当前运行态"));
	c.stopRunButton->setToolTip(QString::fromLocal8Bit(
		"停机(STOP) <-> 运行(GO)：保持 UDP 在线；STOP 态允许严格 Q-06 下发 0x12"));
	connect(c.powerButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		selectCpu(cpuId);
		powerOnOnCard(cpuId);
	});
	connect(c.clearNvmButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		selectCpu(cpuId);
		clearNvmOnCard(cpuId);
	});
	connect(c.stopRunButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		selectCpu(cpuId);
		for (int i = 0; i < m_instances.size(); ++i)
		{
			ts::TsInstance *inst = m_instances.at(i);
			if ((int)inst->def().cpuId == cpuId)
			{
				const ts::InstanceSnapshot s = inst->snapshot();
				if (s.coreState == 4u || (s.rtLoaded && !s.goActive))
				{
					inst->resumeCore();
				}
				else
				{
					inst->stopCore();
				}
				return;
			}
		}
	});

	QHBoxLayout *btnLayout = new QHBoxLayout();
	btnLayout->setSpacing(4);
	btnLayout->addWidget(c.powerButton);
	btnLayout->addWidget(c.stopRunButton);
	btnLayout->addWidget(c.clearNvmButton);

	grid->addWidget(c.nameLabel, 0, 0);
	grid->addWidget(c.stateLabel, 0, 1, Qt::AlignRight);
	grid->addWidget(c.seqLabel, 1, 0, 1, 2);
	grid->addWidget(c.statLabel, 2, 0, 1, 2);
	grid->addLayout(btnLayout, 3, 0, 1, 2);

	m_cpuCards.append(c);
	return card;
}

bool UMSim_Convert::eventFilter(QObject *watched, QEvent *event)
{
	if (event->type() == QEvent::MouseButtonPress)
	{
		QMouseEvent *me = static_cast<QMouseEvent *>(event);
		if (me->button() == Qt::LeftButton)
		{
			const QVariant v = watched->property("cpuId");
			if (v.isValid())
			{
				selectCpu(v.toInt());
			}
		}
	}
	return QMainWindow::eventFilter(watched, event);
}

void UMSim_Convert::selectCpu(int cpuId)
{
	if (cpuId < 0 || cpuId >= 6)
	{
		return;
	}
	if (m_selectedCpu == cpuId)
	{
		return;
	}
	m_selectedCpu = cpuId;
	updateCardSelectionStyles();
	updateDashboard();
	reloadLogView();
	buildVarRows();
	updateVarTable();
	reloadPacketView();
	if (m_faultPanel != nullptr)
	{
		m_faultPanel->setSelectedCpu(cpuId);
	}
	if (m_diPanel != nullptr)
	{
		m_diPanel->highlightDevice(cpuId / 2);
	}
}

void UMSim_Convert::updateCardSelectionStyles()
{
	for (int i = 0; i < m_cpuCards.size(); ++i)
	{
		QGroupBox *box = m_cpuCards.at(i).box;
		if (box == nullptr)
		{
			continue;
		}
		if (i == m_selectedCpu)
		{
			box->setTitle(QString(QChar(0x25B6)) + QString::fromLocal8Bit(" CPU%1（当前）").arg(i));
			box->setStyleSheet(QString::fromLatin1(
				"QGroupBox { border: 2px solid #0078D4; border-radius: 4px; margin-top: 6px; background-color: #F3F9FF; }"
				"QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #005A9E; font-weight: bold; }"));
		}
		else
		{
			box->setTitle(QString::fromLatin1("CPU%1").arg(i));
			box->setStyleSheet(QString::fromLatin1(
				"QGroupBox { border: 1px solid #D0D0D0; border-radius: 4px; margin-top: 6px; }"
				"QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #444444; }"));
		}
	}
}

void UMSim_Convert::appendLog(const QString &text)
{
	const QString line = QString::fromLocal8Bit("[%1] [系统] %2")
		.arg(QDateTime::currentDateTime().toString(QString::fromLatin1("HH:mm:ss.zzz")))
		.arg(text);
	m_allLogs.append(line);
	if (m_allLogs.size() > 5000)
	{
		m_allLogs.removeFirst();
	}
	ui.logEdit->appendPlainText(line);
}

void UMSim_Convert::reloadLogView()
{
	const bool onlyCur = (m_logCurrentOnlyCheck == nullptr) || m_logCurrentOnlyCheck->isChecked();
	if (onlyCur && m_selectedCpu >= 0 && m_selectedCpu < 6)
	{
		ui.logEdit->setPlainText(m_cpuLogs[m_selectedCpu].join(QLatin1Char('\n')));
	}
	else
	{
		ui.logEdit->setPlainText(m_allLogs.join(QLatin1Char('\n')));
	}
	QScrollBar *bar = ui.logEdit->verticalScrollBar();
	if (bar != nullptr)
	{
		bar->setValue(bar->maximum());
	}
}

void UMSim_Convert::setStatusSummary(const QString &text)
{
	ui.statusSummaryLabel->setText(text);
}
