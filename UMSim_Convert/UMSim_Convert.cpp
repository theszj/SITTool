#include "UMSim_Convert.h"
#include "TargetSim/TsInstance.h"
#include "TargetSim/TsDiscrete.h"
#include "TsDiPanel.h"
#include "TsFaultPanel.h"
#include "../shared/proto/proto_def.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringList>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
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

} /* namespace */

UMSim_Convert::UMSim_Convert(QWidget *parent)
	: QMainWindow(parent)
	, m_diPanel(nullptr)
	, m_faultPanel(nullptr)
	, m_refreshTimer(nullptr)
	, m_configLoaded(false)
	, m_packetEnableCheck(nullptr)
	, m_packetDetailCheck(nullptr)
	, m_packetClearButton(nullptr)
	, m_packetCountLabel(nullptr)
	, m_packetDropped(0)
{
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

	ui.cycleSpin->setRange(1, 1000);
	ui.cycleSpin->setValue(10);
	ui.cycleSpin->setToolTip(QString::fromLocal8Bit(
		"改周期后点「重载配置」生效（会重建 6 个实例）"));

	const QString cfgPath = QDir::current().absoluteFilePath(QString::fromLatin1("configs/TargetSim.xml"));
	ui.configPathEdit->setText(cfgPath);
	ui.configPathEdit->setCursorPosition(0);

	ui.logEdit->setReadOnly(true);
	ui.logEdit->setMaximumBlockCount(10000);

	ui.varTable->setColumnCount(6);
	ui.varTable->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLatin1("CPU")
		<< QString::fromLocal8Bit("变量")
		<< QString::fromLocal8Bit("地址")
		<< QString::fromLocal8Bit("类型")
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

	/* TS17：报文日志开关与清空（默认只记命令帧，详细含周期帧） */
	QHBoxLayout *pktBar = new QHBoxLayout();
	pktBar->setSpacing(8);
	m_packetEnableCheck = new QCheckBox(QString::fromLocal8Bit("记录报文"), this);
	m_packetEnableCheck->setChecked(true);
	m_packetDetailCheck = new QCheckBox(QString::fromLocal8Bit("详细（含周期帧）"), this);
	m_packetDetailCheck->setChecked(false);
	m_packetDetailCheck->setToolTip(QString::fromLocal8Bit(
		"开启后 TxFrame/状态帧也进表；100 Hz × 6 台会明显变慢，排障时再开"));
	m_packetClearButton = new QPushButton(QString::fromLocal8Bit("清空"), this);
	m_packetCountLabel = new QLabel(QString::fromLocal8Bit("0 行"), this);
	pktBar->addWidget(m_packetEnableCheck);
	pktBar->addWidget(m_packetDetailCheck);
	pktBar->addWidget(m_packetClearButton);
	pktBar->addWidget(m_packetCountLabel);
	pktBar->addStretch(1);
	ui.packetLayout->insertLayout(0, pktBar);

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
	statusBar()->showMessage(QString::fromLocal8Bit("就绪（TS04 命令路由）"));
}

void UMSim_Convert::initConnects()
{
	connect(ui.startAllButton, &QPushButton::clicked, this, &UMSim_Convert::startAllInstances);
	connect(ui.stopAllButton, &QPushButton::clicked, this, &UMSim_Convert::stopAllInstances);
	connect(ui.reloadButton, &QPushButton::clicked, this, &UMSim_Convert::reloadConfig);

	/* TS17：报文日志开关与清空 */
	connect(m_packetEnableCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyPacketSettings();
	});
	connect(m_packetDetailCheck, &QCheckBox::toggled, this, [this](bool)
	{
		applyPacketSettings();
	});
	connect(m_packetClearButton, &QPushButton::clicked, this, [this]()
	{
		ui.packetTable->setRowCount(0);
		m_pendingPackets.clear();
		m_packetDropped = 0;
		m_packetCountLabel->setText(QString::fromLocal8Bit("0 行"));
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

	/* 新实例的故障开关都是默认值，面板跟着回默认 */
	if (m_faultPanel != nullptr)
	{
		m_faultPanel->resetToDefaults();
	}

	/* TS17：变量表按新实例重建；报文开关推给新实例 */
	buildVarRows();
	applyPacketSettings();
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

void UMSim_Convert::onInstanceLog(int cpuId, const QString &text)
{
	appendLog(QString::fromLatin1("[CPU%1] %2").arg(cpuId).arg(text));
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
	appendLog(QString::fromLocal8Bit("[故障] 全部 CPU 关闭故障（bpLimit=8）"));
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

	const QVector<ts::SimVarDef> &vars = m_simConfig.vars();
	for (int i = 0; i < m_instances.size(); ++i)
	{
		const ts::TsInstance *inst = m_instances.at(i);
		const int cpuId = (int)inst->def().cpuId;
		const QString cpuName = inst->def().name;

		for (int v = 0; v < vars.size(); ++v)
		{
			const ts::SimVarDef &def = vars.at(v);
			const int row = ui.varTable->rowCount();
			ui.varTable->insertRow(row);

			ui.varTable->setItem(row, 0, new QTableWidgetItem(cpuName));
			ui.varTable->setItem(row, 1, new QTableWidgetItem(def.name));
			ui.varTable->setItem(row, 2, new QTableWidgetItem(
				QString::fromLatin1("0x") + QString::fromLatin1("%1")
					.arg(def.addr, 8, 16, QLatin1Char('0')).toUpper()));
			ui.varTable->setItem(row, 3, new QTableWidgetItem(varTypeName(def.type)));
			ui.varTable->setItem(row, 4, new QTableWidgetItem(QString::fromLatin1("-")));
			ui.varTable->setItem(row, 5, new QTableWidgetItem(QString::fromLatin1("-")));

			m_varRows.push_back(VarRow(cpuId, v));
		}
	}

	ui.varTable->resizeColumnsToContents();
}

void UMSim_Convert::updateVarTable()
{
	if (m_varRows.isEmpty())
	{
		return;
	}

	QHash<int, int> cpuToInst;
	for (int i = 0; i < m_instances.size(); ++i)
	{
		cpuToInst.insert((int)m_instances.at(i)->def().cpuId, i);
	}

	QVector<QVector<ts::VarValueSnap> > values;
	values.resize(m_instances.size());
	for (int i = 0; i < m_instances.size(); ++i)
	{
		values[i] = m_instances.at(i)->varValues();
	}

	const QVector<ts::SimVarDef> &vars = m_simConfig.vars();
	const int rows = qMin(m_varRows.size(), ui.varTable->rowCount());
	for (int row = 0; row < rows; ++row)
	{
		const VarRow &vr = m_varRows.at(row);
		const int instIdx = cpuToInst.value(vr.cpuId, -1);

		QString val = QString::fromLatin1("-");
		QString age = QString::fromLatin1("-");
		if (instIdx >= 0 && vr.varIdx >= 0
			&& vr.varIdx < values.at(instIdx).size()
			&& vr.varIdx < vars.size())
		{
			const ts::VarValueSnap &v = values.at(instIdx).at(vr.varIdx);
			const ts::SimVarDef &def = vars.at(vr.varIdx);
			val = formatVarValue(v, def.type, def.width);
			age = ageText(v.ageMs);
		}

		QTableWidgetItem *item = ui.varTable->item(row, 4);
		if (item != nullptr)
		{
			item->setText(val);
		}
		item = ui.varTable->item(row, 5);
		if (item != nullptr)
		{
			item->setText(age);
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
	m_pendingPackets.push_back(row);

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
	if (ui.mainTabWidget->currentWidget() != ui.tabPackets)
	{
		return;		/* 不在报文页：先留在缓冲里（上限 5000） */
	}

	QScrollBar *bar = ui.packetTable->verticalScrollBar();
	const bool atBottom = (bar == nullptr) || (bar->value() >= bar->maximum() - 2);

	ui.packetTable->setUpdatesEnabled(false);
	for (int i = 0; i < m_pendingPackets.size(); ++i)
	{
		const QStringList &row = m_pendingPackets.at(i);
		const int r = ui.packetTable->rowCount();
		ui.packetTable->insertRow(r);
		for (int c = 0; c < row.size() && c < ui.packetTable->columnCount(); ++c)
		{
			ui.packetTable->setItem(r, c, new QTableWidgetItem(row.at(c)));
		}
	}
	m_pendingPackets.clear();

	if (ui.packetTable->rowCount() > 10000)
	{
		ui.packetTable->model()->removeRows(0, ui.packetTable->rowCount() - 10000);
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
		card.stateLabel->setText(text);
		card.stateLabel->setStyleSheet(QString::fromLatin1("color:%1;").arg(color));

		card.seqLabel->setText(QString::fromLatin1("boot %1   active %2(%3)   pending %4")
							   .arg(s.bootSeq).arg(s.activeSeq)
							   .arg(s.cfgSlot != 0 ? QString(QChar(s.cfgSlot)) : QString::fromLatin1("-"))
							   .arg(s.pendingSeq));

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

		card.pauseButton->setEnabled(s.threadRunning);
		card.pauseButton->setText(s.paused
								  ? QString::fromLocal8Bit("继续")
								  : QString::fromLocal8Bit("暂停"));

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
	refreshFaultStats();

	/* TS17：变量页可见才刷新；报文始终入缓冲、在这里批量写表 */
	if (ui.mainTabWidget->currentWidget() == ui.tabVars)
	{
		updateVarTable();
	}
	flushPackets();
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

	QGridLayout *grid = new QGridLayout(card);
	grid->setContentsMargins(8, 6, 8, 6);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(3);

	CpuCardUi c;
	c.nameLabel = new QLabel(QString::fromLatin1("FCC%1CPU%2")
		.arg(cpuId / 2 + 1)
		.arg(cpuId % 2 + 1), card);
	QFont nameFont = c.nameLabel->font();
	nameFont.setBold(true);
	c.nameLabel->setFont(nameFont);

	c.stateLabel = new QLabel(QString::fromLocal8Bit("未启动"), card);
	c.stateLabel->setStyleSheet(QString::fromLatin1("color:#808080;"));
	c.seqLabel = new QLabel(QString::fromLatin1("boot -   active -   pending -"), card);
	c.statLabel = new QLabel(QString::fromLocal8Bit("bp -/-   tx 0   drop 0"), card);

	c.powerButton = new QPushButton(QString::fromLocal8Bit("上电"), card);
	c.clearNvmButton = new QPushButton(QString::fromLocal8Bit("清 NVM"), card);
	c.pauseButton = new QPushButton(QString::fromLocal8Bit("暂停"), card);
	c.powerButton->setEnabled(true);
	c.clearNvmButton->setEnabled(true);
	c.pauseButton->setEnabled(true);
	c.powerButton->setToolTip(QString::fromLocal8Bit(
		"重新上电：重读 nvm_a/b，boot.seq+1，重新登记断点（不影响上位机已下发的文件）"));
	c.clearNvmButton->setToolTip(QString::fromLocal8Bit(
		"删除 nvm/cpuN 下的 nvm_a.bin / nvm_b.bin / active.txt（不影响当前运行态）"));
	c.pauseButton->setToolTip(QString::fromLocal8Bit(
		"冻结控制周期（不动 GO/runEnabled/状态）；再点继续"));
	connect(c.powerButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		powerOnOnCard(cpuId);
	});
	connect(c.clearNvmButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		clearNvmOnCard(cpuId);
	});
	connect(c.pauseButton, &QPushButton::clicked, this, [this, cpuId]()
	{
		for (int i = 0; i < m_instances.size(); ++i)
		{
			ts::TsInstance *inst = m_instances.at(i);
			if ((int)inst->def().cpuId == cpuId)
			{
				inst->setPaused(!inst->snapshot().paused);
				return;
			}
		}
	});

	QHBoxLayout *btnLayout = new QHBoxLayout();
	btnLayout->setSpacing(4);
	btnLayout->addWidget(c.powerButton);
	btnLayout->addWidget(c.clearNvmButton);
	btnLayout->addWidget(c.pauseButton);

	grid->addWidget(c.nameLabel, 0, 0);
	grid->addWidget(c.stateLabel, 0, 1, Qt::AlignRight);
	grid->addWidget(c.seqLabel, 1, 0, 1, 2);
	grid->addWidget(c.statLabel, 2, 0, 1, 2);
	grid->addLayout(btnLayout, 3, 0, 1, 2);

	m_cpuCards.append(c);
	return card;
}

void UMSim_Convert::appendLog(const QString &text)
{
	const QString line = QString::fromLatin1("[%1] %2")
		.arg(QDateTime::currentDateTime().toString(QString::fromLatin1("HH:mm:ss.zzz")))
		.arg(text);
	ui.logEdit->appendPlainText(line);
}

void UMSim_Convert::setStatusSummary(const QString &text)
{
	ui.statusSummaryLabel->setText(text);
}
