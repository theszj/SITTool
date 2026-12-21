#include <QElapsedTimer>
#include <QDateTime>	// S05：状态条时间显示 / 收包时刻判定
// S09：数据桥（读槽位值做记录）+ 存盘（目录、二进制文件、record.json）
#include "../data/debugconfig/DebugDataBus.h"
#include "../data/debugconfig/RunParams.h"	// A-5：回传中断阈值可配
#include "../data/PermissionGate.h"	// S13：四级角色能力矩阵
#include "../data/TxVarDataSource.h"		// S10：实时数据源（VarDataSource 实现）
#include "../data/ReplayVarDataSource.h"	// S10：回放数据源
#include "RecordSettingDialog.h"				// D3：记录设置（根目录/自动导出/历史列表）
#include "../DebugConfigUI/TimeAlignDialog.h"	// S11：离线对齐对话框
#include <QDir>
#include <QDesktopServices>				// D3：打开记录目录
#include <QFile>
#include <QFileDialog>						// S10：回放选文件
#include <QFileInfo>						// S10：从文件名推断 CPU
#include <QJsonParseError>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include <QStringListModel>
#include <QUrl>
#include <QMetaType>
#include <QTextStream>						// S04：上电记录 CSV 追加写
// 00c Step 5：配置下发的 CPU 选择框（纯代码构建，不建 .ui，避免 uic 依赖）
#include <QDialog>
#include <QCheckBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLayout>
#include <QLabel>
#include <algorithm>
#include "SynchroDebugManagerUI.h"
#include "../StyleTools.h"
#include "Data/DataManager.h"
#include "Elf/ElfFileChoiceUI.h"
#include "PlotUI/VariablePlotUI.h"
#include "Communication/UDPOperWorker.h"
#include "./TestRunControlUI/CreateInfoUI.h"
#include "SITTool.h"
#include "SITToolTools.h"
#include "./CPURunControlManager.h"
// S04：0x14 请求的 mode 常量（SIT_DBG_REQ_START 等）；proto_def.h 只进 .cpp，不进 Q_OBJECT 头
#include "../../shared/proto/proto_def.h"

// U15b: 离散量输出
#include "../CardControlUI/DiscreteMap.h"
#include "../CardControlUI/DiscreteOutputManager.h"

// 00c Step 2: 配置预览控件（替代原同步配置区）
#include "../DebugConfigUI/DcPreviewPanel.h"
// 00c Step 4: 预览数据来源（syncPreviewFrom 取 configStore / platformProfile）
#include "../DebugConfigUI/DebugConfigUI.h"
// 00c Step 6: 从采集参数选动态分析变量
#include "../DebugConfigUI/DcSamplePicker.h"
// 00c Step 7: 下发失败原因（TxFailReason）
#include "../data/debugconfig/ConfigTransmitter.h"
#include "../data/debugconfig/DebugConfigXmlIO.h"	// R1：配置快照 XML 读写
#include "../data/debugconfig/DebugConfigCodec.h"	// R6-3：CSV 按真实类型解码
#include "../data/debugconfig/DcPointDerive.h"

// U15b: FCC 名 → 离散量设备序号
static int fccNameToDiscIndex(const QString &name)
{
	if (name == "FCC1") return DISC_FCC1;
	if (name == "FCC2") return DISC_FCC2;
	if (name == "FCC3") return DISC_FCC3;
	if (name == "BFCC") return DISC_BFCC;
	return -1;
}

/* S08：离散量通道号 → "FCC2·DIF_ATT (ch 10)"，读回不一致时告诉人具体是哪一路 */
static QString discreteChannelText(int ch)
{
	static const char *kDevNames[DISC_DEV_COUNT] = { "FCC1", "FCC2", "FCC3", "BFCC" };
	static const char *kSigNames[SIG_COUNT] =
	{
		"GSE", "DIF_RESET", "DIF_ATT", "DIF_FAIL_RESET", "DIF_FLASH_WR_EN"
	};

	const int dev = ch / 8;
	const int sig = ch % 8;
	if (ch < 0 || dev >= DISC_DEV_COUNT || sig >= SIG_COUNT)
	{
		return QString::fromLocal8Bit("未知通道 %1").arg(ch);
	}

	return QString::fromLatin1("%1·%2 (ch %3)")
		.arg(QString::fromLatin1(kDevNames[dev]))
		.arg(QString::fromLatin1(kSigNames[sig]))
		.arg(ch);
}

/* S08：离散量通道号 → 所属 FCC 名（日志打到对应控制台） */
static QString fccNameOfDiscChannel(int ch)
{
	static const char *kDevNames[DISC_DEV_COUNT] = { "FCC1", "FCC2", "FCC3", "BFCC" };
	const int dev = ch / 8;
	if (ch < 0 || dev >= DISC_DEV_COUNT)
	{
		return QString();
	}
	return QString::fromLatin1(kDevNames[dev]);
}

// 00c Step 7: TxFailReason → 中文（控制台与状态条用）
static QString txFailReasonText(int reason)
{
	switch (reason)
	{
	case TX_FAIL_NONE: return QString::fromLocal8Bit("无");
	case TX_FAIL_FRAG_TIMEOUT: return QString::fromLocal8Bit("分片确认超时");
	case TX_FAIL_NAK: return QString::fromLocal8Bit("对端 NAK");
	case TX_FAIL_COMMIT_TIMEOUT: return QString::fromLocal8Bit("整包回执超时");
	case TX_FAIL_COMMIT_NVM: return QString::fromLocal8Bit("NVM 写入失败");
	case TX_FAIL_COMMIT_CRC: return QString::fromLocal8Bit("整包 CRC 错");
	case TX_FAIL_BUSY: return QString::fromLocal8Bit("设备处于运行/等待放行态（BUSY），请先停止再下发");
	default: return QString::fromLocal8Bit("原因码 %1").arg(reason);
	}
}
#include "./TestRunControlUI/Setting/ConnectConfigUI.h"
#include "SolidifyUI/SolidifyUI.h"
#include "LogUI/LogUI.h"

SynchroDebugManagerUI::SynchroDebugManagerUI(QWidget* parent)
	: QWidget(parent)
{
	qRegisterMetaType<CmdType>("CmdType");

	ui.setupUi(this);
	this->setWindowTitle(QString::fromLocal8Bit("同步调试"));

	initUI();
	
	initConnect();
}

SynchroDebugManagerUI::~SynchroDebugManagerUI()
{
	stopVariablePlot();

	if (mp_subSystemUDPComThread)
	{
		mp_subSystemUDPComThread->exit();
		mp_subSystemUDPComThread->wait();
		mp_subSystemUDPComThread = nullptr;
	}
}

void SynchroDebugManagerUI::installToolBar(RibbonPage *page)
{
	int groupIndex = 0;

	QString iconName;
	QKeySequence shortcut;
	QString statusTip;
	QString toolTip;

	// 通信配置
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("通信配置"));
		page->insertGroup(groupIndex++, group);

		mp_actionSetting = new QAction(QString::fromLocal8Bit("通信配置"));
		setMenuAction(mp_actionSetting, fa::gear);
		group->addAction(mp_actionSetting, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionSetting, group);
		mp_actionSetting->setChecked(false);
		connect(mp_actionSetting, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);
	}
	
	// 固化
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("映像固化"));
		page->insertGroup(groupIndex++, group);

		mp_actionSolidify = new QAction(QString::fromLocal8Bit("固化"));
		setMenuAction(mp_actionSolidify, fa::download);
		group->addAction(mp_actionSolidify, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionSolidify, group);
		mp_actionSolidify->setChecked(false);
		connect(mp_actionSolidify, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);
		// S13：固化是平台级维护动作，仅平台开发/测试开发可用
		mp_actionSolidify->setVisible(permHas(CapSolidify));
	}

	//构型管理
	{
		QVariantMap options;
		options.insert("color", IconDisableColor);
		options.insert("color-active", IconActionActiveColor);
		options.insert("color-disabled", IconActionDisableColor);
		options.insert("color-selected", IconDisableColor);

		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("构型管理"));
		page->insertGroup(groupIndex++, group);

		/*for (int i = 0; i < gp_dataManager->m_cpuNameList.size(); i++)
		{
			QAction *cpuAction = new QAction(gp_dataManager->m_cpuNameList.at(i));
			cpuAction->setIcon(gp_awesomeFont->icon(fa::chainbroken, options));
			group->addAction(cpuAction, Qt::ToolButtonTextUnderIcon);
			setActionControl(cpuAction, group);
			cpuAction->setChecked(false);
			connect(cpuAction, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);

			m_actionList.append(cpuAction);
		}*/

		options.insert("color", IconDefaultColor);
		mp_oneClickStructure = new QAction(QString::fromLocal8Bit("一键构型"));
		mp_oneClickStructure->setIcon(gp_awesomeFont->icon(fa::rocket, options));
		group->addAction(mp_oneClickStructure, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_oneClickStructure, group);
		mp_oneClickStructure->setChecked(false);
		connect(mp_oneClickStructure, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);

		mp_cancelStructure = new QAction(QString::fromLocal8Bit("取消构型"));
		mp_cancelStructure->setIcon(gp_awesomeFont->icon(fa::chainbroken, options));
		mp_cancelStructure->setToolTip(QString::fromLocal8Bit("取消全部可见 CPU 构型（下发 0x15 取消构型指令）"));
		group->addAction(mp_cancelStructure, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_cancelStructure, group);
		mp_cancelStructure->setChecked(false);
		connect(mp_cancelStructure, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);

		/* S15/S17 补的入口：ELF 解析 / 变量表。
		   原来 mp_actionElf 只在 slotToolBarActionClicked 里被比较，**从未被创建**——
		   那段 ElfFileChoiceUI 一直是死代码，界面上根本没有"解析 ELF / 重建变量表"的地方。
		   而 S15 的 parserversion 缓存重建正是靠打开这个对话框触发的，所以必须有入口。 */
		mp_actionElf = new QAction(QString::fromLocal8Bit("ELF 变量表"));
		setMenuAction(mp_actionElf, fa::table);
		mp_actionElf->setToolTip(QString::fromLocal8Bit(
			"选择 / 解析 ELF 并重建变量表；解析规则升级后（parserversion 变化）会自动重建缓存"));
		group->addAction(mp_actionElf, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionElf, group);
		mp_actionElf->setChecked(false);
		connect(mp_actionElf, &QAction::triggered, this, &SynchroDebugManagerUI::slotToolBarActionClicked);
	}

	
	//// 绘图布局
	//{
	//	RibbonGroup* group = page->addGroup(QString::fromLocal8Bit("绘图布局"));

	//	createPlotLayoutTable();
	//	OfficePopupMenu* popup = OfficePopupMenu::createPopupMenu();
	//	mp_plotLayoutGallery = new RibbonGallery();
	//	mp_plotLayoutGallery->setMinimumSize(QSize(193, 175));
	//	mp_plotLayoutGallery->setMaximumSize(QSize(193, 175));
	//	mp_plotLayoutGallery->setLabelsVisible(true);
	//	mp_plotLayoutGallery->setScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	//	mp_plotLayoutGallery->setGalleryGroup(mp_plotLayoutTable);
	//	popup->addWidget(mp_plotLayoutGallery);

	//	mp_actionPlotLayout = group->addAction(QIcon(":/Resources/plotLayout.png"), QStringLiteral("绘图布局"),
	//		Qt::ToolButtonTextUnderIcon, popup, QToolButton::InstantPopup);
	//	connect(mp_plotLayoutGallery, &RibbonGallery::itemPressed, mp_variablePlotUI, &VariablePlotUI::slotToolBarGalleryActionClicked);
	//	setActionControl(mp_actionPlotLayout, group);
	//}
}

void SynchroDebugManagerUI::slotToolBarActionClicked()
{
	QAction *action = (QAction*)sender();

	if (action == mp_actionSetting)
	{
		ConnectConfigUI configUI;
		configUI.exec();
	}
	else if (action == mp_actionElf)//S15/S17：ELF 变量表（构型管理组）
	{
		ElfFileChoiceUI elfFileChoiceUI;		
		elfFileChoiceUI.exec();

	}
	else if (action == mp_actionSolidify)//固化
	{
		if (!permAllow(CapSolidify, QString::fromLocal8Bit("软件固化")))
		{
			return;
		}
		/* S12：把离散量管理器传下去 —— 固化前要拉 DIF_FLASH_WR_EN。
		   mp_discreteOut 可能为 nullptr（无板卡），SolidifyBaseUI 会跳过并记告警。 */
		SolidifyUI solidifyUI(m_CPURunControlManagerMap, mp_discreteOut);
		solidifyUI.exec();
	}
	else if (action == mp_oneClickStructure)//一键构型
	{
		oneClickStructureAll();
	}
	else if (action == mp_cancelStructure)//取消构型（U53）
	{
		oneClickCancelStructureAll();
	}
	else if (action == mp_actionDo)
	{
		//mp_cardControlUI->show();
	}
}

void SynchroDebugManagerUI::slotChangeStructure(const QString &cpuName, const QColor &color)
{
	QAction *action = m_actionList[gp_dataManager->m_cpuNameList.indexOf(cpuName)];
	setMenuAction(action, fa::chain, color);
}
//
//void SynchroDebugManagerUI::slotDataReceive(int cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t adddress, QByteArray payload)
//{
//	if (m_runStatus == Running)
//	{
//		//当前执行id号与包中相对应
//		if (dataNumber == m_runID)
//		{
//			m_mutex.lock();
//			m_isWaitForReceive = false;
//			m_receiveContent = QString::fromUtf8(payload);
//			m_mutex.unlock();
//		}
//	}
//}

/* 已有变量 → 选择框的预勾选键集（U47）。
   「动态分析 → 选择变量」与「绘图界面 → 变量配置」两个入口都要用：
   前者按动态分析表现有变量预勾，后者按当前绘图变量预勾。 */
static QSet<QString> preselectedKeysFromGv(const QList<GVNameType> &varList)
{
	QSet<QString> keys;
	for (int i = 0; i < varList.size(); ++i)
	{
		const GVNameType &gv = varList.at(i);
		keys.insert(DcSamplePicker::preselectKey(gv.m_cpuFullName,
												 gv.m_elfVarProtocolInfo.m_address));
	}
	return keys;
}

void SynchroDebugManagerUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();
	if (button == ui.configDownloadBtn)
	{
		slotConfigDownloadClicked();
	}
	else if (button == ui.stopBtn)
	{
		// U15b: 停止改离散量 DIF_ATT（03 §3.3.2），不走网络命令
		// 00c Step 2: 原同步配置的勾选已删，改按 m_selectedCpuNames（默认全选）
		applyDiscreteToSelected(true, false, false, QString::fromLocal8Bit("停止：DIF_ATT 置位（离散量，不依赖网络）"));
		stopVariablePlot();
	}
	else if (button == ui.resetBtn)
	{
		// U15b: 复位改离散量 DIF_RESET（03 §3.3.2），不走网络命令
		applyDiscreteToSelected(false, true, false, QString::fromLocal8Bit("复位：DIF_RESET 置位（离散量，不依赖网络）"));
	}
	else if (button == ui.resetAndStopBtn)
	{
		// U15b: 复位-停止改离散量 DIF_RESET + DIF_ATT（03 §3.3.2）
		applyDiscreteToSelected(true, true, false, QString::fromLocal8Bit("复位-停止：DIF_RESET+DIF_ATT 置位（离散量，不依赖网络）"));
		stopVariablePlot();
	}
	else if (button == ui.resetFailBtn)
	{
		// S08: 补上 20 路里的第 4 类信号 —— 故障复位 DIF_FAIL_RESET（03 §3.3.2）
		applyDiscreteToSelected(false, false, true, QString::fromLocal8Bit("故障复位：DIF_FAIL_RESET 置位（离散量，不依赖网络）"));
	}
	else if (button == ui.choiceariableVBtn)
	{
		/* R1：回放期间从该次录制快照重选动态分析与绘图变量 */
		if (m_replaying)
		{
			openReplayVariablePicker();
			return;
		}

		// 00c Step 6：从「已配置的采集参数」里选。
		// 原实现弹 GVNameTypeSelectUI 从 ELF 全量符号树里随便选，但数据源已改成按采集槽位回填，
		// 任选一个没进采集清单的变量永远没有数据。
		// U47：弹窗里带「绘图配置」，勾了"同时绘图"就在这里一并出图。
		if (mp_debugConfigUI == nullptr)
		{
			QMessageBox::information(this, QString::fromLocal8Bit("选择变量"),
				QString::fromLocal8Bit("调试配置页尚未初始化，无法读取采集参数。"));
			return;
		}

		DcSamplePicker picker(mp_debugConfigUI->configStore(),
							  mp_debugConfigUI->cpuNames(),
							  true, this);

		/* U47：表里已有变量时，把它们预先勾上（与绘图界面「变量配置」同一口径），
		   用户是在原有基础上增删，而不是每次从空白重选。 */
		picker.setPreselectedKeys(preselectedKeysFromGv(m_currentReadDataGvInfoList));

		if (mp_variablePlotUI != nullptr)
		{
			// 弹窗默认值与绘图界面现状对齐（只在还没选过变量时才有区别）
			picker.setPlotState(mp_variablePlotUI->plotCompareMode(),
								mp_variablePlotUI->plotRowCount(),
								mp_variablePlotUI->plotColCount());
		}

		if (picker.exec() != QDialog::Accepted)
		{
			return;
		}
		if (picker.gotoConfigRequested())
		{
			// 空态点了「去调试配置页」
			emit signalGotoDebugConfigPage();
			return;
		}

		fillDynamicTableFromSamples(picker.selectedSamples());

		// 「同时绘图」：表填完立刻按选的模式/行列出图（不勾就只更新表）
		if (picker.plotImmediately() && mp_variablePlotUI != nullptr
			&& !m_currentReadDataGvInfoList.isEmpty())
		{
			mp_variablePlotUI->applyVariableSelection(m_currentReadDataGvInfoList,
													  picker.plotCompareMode(),
													  picker.plotRows(),
													  picker.plotCols());
		}
	}
}


void SynchroDebugManagerUI::slotRunStateFeedback(const CmdType &cmdType, const QString & cpuName, bool isSuccess)
{
	CPURunControlManager * cpuManager = (CPURunControlManager*)(sender());
	switch (cmdType)
	{
	case CmdStructure:
	{
		setStructureState(cpuName, isSuccess);
		break;
	}
	case CmdCancelStructure:
	{
		applyCancelStructureResult(cpuName, isSuccess);
		break;
	}
	default:
		break;
	}
}

void SynchroDebugManagerUI::slotSendLogInfo(const CmdType &cmdType, const QString & logInfo, int logState /*= 0*/)
{
	CPURunControlManager * CPURunControl = (CPURunControlManager*)(sender());
	DataManager * dataManager = DataManager::getInstance();

	QString cpuFullNmae = CPURunControl->getCpuFullName();
	MulticastPortInfo portInfo;
	bool ok = dataManager->getCpuInfo(cpuFullNmae, portInfo);
	if (ok)
	{
		LogUI * logUI = dataManager->mp_LogUIMap[portInfo.m_fccName];
		logUI->appendLogText(logInfo, portInfo.m_cpuName, logState);		
	}

}



void SynchroDebugManagerUI::initUI()
{
	//历史已解析的elf文件，进行对应XML文件的解析
	ElfDataManager *elfDataManager = ElfDataManager::getInstance();
	elfDataManager->initElfFileDataProcMapFromXml();

	initVariablePlotUI();
	initCPURunControlManagerMap();
	initDynamicAnalysisTableWidget();
	initReplayProgressBar();	// D5：回放进度提示条（默认隐藏）

	initConfigPreview();
	initSelectedCpuNames();
	initDownloadCpuNames();

	// S08：离散量输出（停止/复位/故障复位）—— 必须在按钮可用前建好
	initDiscreteOutput();

	initSubSystemUDPComWorker();

	// S05：状态条补充指标靠 1 s 轮询算，不依赖设备侧新命令（0x14 还没定）
	initLinkStatusTimer();
}

void SynchroDebugManagerUI::initConnect()
{
	//配置与运行（00c Step 2：原同步配置区已删）
	connect(ui.configDownloadBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);
	connect(ui.structureAllBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::oneClickStructureAll);
	connect(ui.previewGotoConfigBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotGotoDebugConfigPage);
	connect(ui.stopBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);
	connect(ui.resetBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);
	connect(ui.resetAndStopBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);	
	// S08: 故障复位（DIF_FAIL_RESET）
	connect(ui.resetFailBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);

	connect(ui.choiceariableVBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);

	/* U3：在「配置下发」下方代码插入「结束测试(清配置)」按钮（不改 .ui） */
	if (ui.verticalLayout_6 != nullptr)
	{
		mp_clearConfigBtn = new QPushButton(QString::fromLocal8Bit("结束测试(清配置)"), this);
		mp_clearConfigBtn->setMinimumSize(QSize(0, 40));
		mp_clearConfigBtn->setToolTip(QString::fromLocal8Bit(
			"通过 0x12 下发空配置（0 断点/0 动作）覆盖清除目标机 NVM，重新上电即恢复正常态（不清空当前配置页）"));
		const int dlIdx = ui.verticalLayout_6->indexOf(ui.configDownloadBtn);
		if (dlIdx >= 0)
		{
			ui.verticalLayout_6->insertWidget(dlIdx + 1, mp_clearConfigBtn);
		}
		else
		{
			ui.verticalLayout_6->addWidget(mp_clearConfigBtn);
		}
		connect(mp_clearConfigBtn, &QPushButton::clicked,
				this, &SynchroDebugManagerUI::slotClearConfigClicked);
	}
}

void SynchroDebugManagerUI::initFccNameUI(const QMap<QString, QList<MulticastPortInfo>> &fccMulticastPortInfoMap, const QList<QString> &fccNameList)
{
	m_fccConfigUIInfoList.clear();
	FccConfigUIInfo fcc1Info;
	fcc1Info.box = ui.FCC1GroupBox;
	fcc1Info.cpu1NameLabel = ui.FCC1CPU1StateName;
	fcc1Info.cpu1StateBtn = ui.FCC1CPU1State;
	fcc1Info.cpu2NameLabel = ui.FCC1CPU2StateName;
	fcc1Info.cpu2StateBtn = ui.FCC1CPU2State;

	FccConfigUIInfo fcc2Info;
	fcc2Info.box = ui.FCC2GroupBox;
	fcc2Info.cpu1NameLabel = ui.FCC2CPU1StateName;
	fcc2Info.cpu1StateBtn = ui.FCC2CPU1State;
	fcc2Info.cpu2NameLabel = ui.FCC2CPU2StateName;
	fcc2Info.cpu2StateBtn = ui.FCC2CPU2State;

	FccConfigUIInfo fcc3Info;
	fcc3Info.box = ui.FCC3GroupBox;
	fcc3Info.cpu1NameLabel = ui.FCC3CPU1StateName;
	fcc3Info.cpu1StateBtn = ui.FCC3CPU1State;
	fcc3Info.cpu2NameLabel = ui.FCC3CPU2StateName;
	fcc3Info.cpu2StateBtn = ui.FCC3CPU2State;

	FccConfigUIInfo fcc4Info;
	fcc4Info.box = ui.BFCCGroupBox;
	fcc4Info.cpu1NameLabel = ui.BFCCCPU1StateName;
	fcc4Info.cpu1StateBtn = ui.BFCCCPU1State;
	fcc4Info.cpu2NameLabel = ui.BFCCCPU2StateName;
	fcc4Info.cpu2StateBtn = ui.BFCCCPU2State;

	m_fccConfigUIInfoList << fcc1Info << fcc2Info << fcc3Info << fcc4Info;

	/* U52：隐藏态下过滤掉 BFCC，只映射可见 FCC 分组（FCC1/FCC2/FCC3 维持原网格）；
	   未配满的格子自然 hide()。 */
	const bool showBfcc = isBfccVisible();
	QList<QString> visibleFccNames;
	for (int i = 0; i < fccNameList.size(); ++i)
	{
		const QString &name = fccNameList.at(i);
		if (!showBfcc && isBfccName(name))
		{
			continue;
		}
		visibleFccNames << name;
	}

	//配置界面
	for (int i = 0; i < m_fccConfigUIInfoList.size(); i++)
	{
		FccConfigUIInfo fccUIInfo = m_fccConfigUIInfoList.at(i);

		if (i < visibleFccNames.size() && !visibleFccNames.at(i).isEmpty())
		{
			const QString &fccName = visibleFccNames.at(i);
			fccUIInfo.box->setTitle(fccName);
			fccUIInfo.box->show();

			if (fccMulticastPortInfoMap.contains(fccName))
			{
				QList<MulticastPortInfo> portList = fccMulticastPortInfoMap[fccName];

				//只配置一个CPU的情况
				if (portList.size() == 1)
				{
					MulticastPortInfo portInfo = portList[0];
					fccUIInfo.cpu1NameLabel->setText(portInfo.m_cpuName);
				}
				else if (portList.size() == 2)
				{
					MulticastPortInfo portInfo = portList[0];
					fccUIInfo.cpu1NameLabel->setText(portInfo.m_cpuName);

					portInfo = portList[1];
					fccUIInfo.cpu2NameLabel->setText(portInfo.m_cpuName);
				}
				else
				{
					fccUIInfo.box->hide();
				}
			}
		}
		else
		{
			fccUIInfo.box->hide();
		}
	}

	/* 构型状态按钮：建"按钮 → CPU 全名"映射并连 clicked。
	   三种状态都由 applyStructureState 统一刷（不再逐个数 8 个 ui 对象）。 */
	bindStructureButtons();

	// 00c Step 5：组播配置就绪后再算一次下发目标（排除 BFCC）
	// 构造期 initUI() 里算过一次，但那时 DataManager 可能还没加载完
	initDownloadCpuNames();
}

QList<GVNameType> SynchroDebugManagerUI::currentDynamicGvInfoList() const
{
	/* U47：动态分析表取消了"绘图选择"列 —— 表里列出来的就是用户选中的变量，
	   不再有"行在、但没勾"的中间态，所以直接回全量。 */
	return m_currentReadDataGvInfoList;
}

void SynchroDebugManagerUI::initCPURunControlManagerMap()
{
	m_CPURunControlManagerMap.clear();

	const ConfigInfo& info = gp_dataManager->m_configInfo;
	const MulticastConfigInfo& multicastInfo = info.m_multicastConfigInfo;

	for (int i = 0; i < multicastInfo.m_portInfoList.size(); i++)
	{
		const MulticastPortInfo& portInfo = multicastInfo.m_portInfoList[i];
		QString cpuFullName = QString("%1%2").arg(portInfo.m_fccName).arg(portInfo.m_cpuName);
		CPURunControlManager * testRunControlManager = new CPURunControlManager(cpuFullName);

		m_CPURunControlManagerMap.insert(cpuFullName, testRunControlManager);
		connect(testRunControlManager, &CPURunControlManager::siganlRunStateFeedback, this, &SynchroDebugManagerUI::slotRunStateFeedback);
		connect(testRunControlManager, &CPURunControlManager::signalSendLogInfo, this, &SynchroDebugManagerUI::slotSendLogInfo);
		// 00c Step 7：配置下发结果（成功→待重上电，失败→原因码）
		connect(testRunControlManager, &CPURunControlManager::signalConfigDownloadResult,
			this, &SynchroDebugManagerUI::slotConfigDownloadResult);
		// S06：配置下发进度（状态条显示"下发中 <cpu>（i/N 片）"）
		connect(testRunControlManager, &CPURunControlManager::signalConfigDownloadProgress,
			this, &SynchroDebugManagerUI::slotConfigDownloadProgress);
		// S04（A-2）：0x14 调试状态帧（判"已生效"、断点 k/m、上电记录）
		// 默认 AutoConnection：manager 与界面同线程，直连即可；将来若挪线程会自动转排队
		connect(testRunControlManager, &CPURunControlManager::signalDebugStatus,
			this, &SynchroDebugManagerUI::slotDebugStatus);

		// S02/S03：回传快照 → 绘图 + 动态分析表。
		// worker 在通信线程、这两个消费点在 UI 线程，必须 Queued；
		// 信号本身按 cpuId 区分，绘图自己按 cpuId 分表，不需要补 CPU 全名。
		if (testRunControlManager->threadWorker() != nullptr)
		{
			if (mp_variablePlotUI != nullptr)
			{
				connect(testRunControlManager->threadWorker(),
					&MulticastThreadWork::signalDataSnapshotPushed,
					mp_variablePlotUI, &VariablePlotUI::slotSnapshotPushed,
					Qt::QueuedConnection);
				connect(testRunControlManager->threadWorker(),
					&MulticastThreadWork::signalDataSnapshotPushed,
					this, &SynchroDebugManagerUI::slotRefreshDynamicTableValues,
					Qt::QueuedConnection);
				// S09：同一路快照驱动存盘（每拍取一次全量槽位）
				connect(testRunControlManager->threadWorker(),
					&MulticastThreadWork::signalDataSnapshotPushed,
					this, &SynchroDebugManagerUI::slotRecordSample,
					Qt::QueuedConnection);
			}
		}
		
	}
}

void SynchroDebugManagerUI::createPlotLayoutTable()
{
	mp_plotLayoutTable = RibbonGalleryGroup::createGalleryGroup();
	mp_plotLayoutTable->setClipItems(false);
	mp_plotLayoutTable->setSize(QSize(19, 19));
	mp_plotLayoutTable->appendItem(new GalleryItemTableLabel());
	for (int indexItem = 0; indexItem < 8 * 10; indexItem++)
	{
		mp_plotLayoutTable->appendItem(new GalleryItemTable());
	}
}

void SynchroDebugManagerUI::setActionControl(QAction * action, RibbonGroup* group)
{
	RibbonControl* control = group->controlByAction(action);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
}


void SynchroDebugManagerUI::initVariablePlotUI()
{
	mp_variablePlotUI = new VariablePlotUI(this);

	QHBoxLayout * laout = new QHBoxLayout;
	laout->addWidget(mp_variablePlotUI);

	ui.variablePlotWidget->setLayout(laout);

}

void SynchroDebugManagerUI::setStructureState(const QString & cpuName, bool isSuccess)
{
	MulticastPortInfo portInfo;
	if (!gp_dataManager->getCpuInfo(cpuName, portInfo))
	{
		return;
	}

	/* 0x08 回执：更新本机状态与图标，同时维护"已构型 CPU"清单
	   （脚本编辑页用它列可选 CPU；此前这张表从来没被写过，一直是空的）。 */
	m_cpuStructState.insert(cpuName, isSuccess ? CpuStructOk : CpuStructFailed);
	gp_dataManager->m_cpuStructureStatusMap[cpuName] = isSuccess;
	applyStructureState(cpuName);
}

/* ------------------------------------------------------------------
 * 构型状态按钮：灰 = 单独构型 / 绿 = 取消构型（0x15）/ 红 = 重新构型
 *
 * U53 新增 0x15 取消构型指令：点击绿色指示灯或工具栏「取消构型」按钮，
 * 均会先弹窗确认再向目标机发送 0x15（"ELFUnstructure"），仅在收到成功
 * 回执后才将绿灯与已构型状态复位为未构型（灰灯）。
 * ------------------------------------------------------------------ */

void SynchroDebugManagerUI::bindStructureButtons()
{
	m_structBtnCpu.clear();
	m_cpuStructState.clear();

	for (int i = 0; i < m_fccConfigUIInfoList.size(); ++i)
	{
		const FccConfigUIInfo &info = m_fccConfigUIInfoList.at(i);
		if (info.box == NULL || info.box->isHidden())
		{
			continue;
		}
		const QString fccName = info.box->title();

		QPushButton *btns[2] = { info.cpu1StateBtn, info.cpu2StateBtn };
		QLabel *labels[2] = { info.cpu1NameLabel, info.cpu2NameLabel };

		for (int k = 0; k < 2; ++k)
		{
			if (btns[k] == NULL || labels[k] == NULL)
			{
				continue;
			}

			const QString cpuName = labels[k]->text().trimmed();
			if (cpuName.isEmpty())
			{
				continue;		/* 该 FCC 只配了 1 台：第二个槽位的标签为空 */
			}

			const QString cpuFullName = fccName + cpuName;
			if (!gp_dataManager->m_cpuNameList.contains(cpuFullName))
			{
				/* .ui 里每个 FCC 都摆了 CPU1/CPU2 两个槽位；实际只配 1 台时
				   第二个标签仍留着默认文字。只给"真在配置里"的 CPU 绑点击。 */
				continue;
			}

			m_structBtnCpu.insert(btns[k], cpuFullName);
			m_cpuStructState.insert(cpuFullName, CpuStructNone);

			/* UniqueConnection：重载配置时 initFccNameUI 可能再次调用 */
			connect(btns[k], &QPushButton::clicked,
					this, &SynchroDebugManagerUI::slotStructureButtonClicked,
					Qt::UniqueConnection);
		}
	}

	for (QHash<QString, int>::const_iterator it = m_cpuStructState.constBegin();
		 it != m_cpuStructState.constEnd(); ++it)
	{
		applyStructureState(it.key());
	}
}

void SynchroDebugManagerUI::applyStructureState(const QString &cpuFullName)
{
	const int st = m_cpuStructState.value(cpuFullName, CpuStructNone);

	QString icon = QString::fromLatin1("grey");
	QString tip;
	if (st == CpuStructOk)
	{
		icon = QString::fromLatin1("ready");
		tip = QString::fromLocal8Bit("已构型：点击取消该 CPU 构型（发送 0x15 取消构型指令）");
	}
	else if (st == CpuStructFailed)
	{
		icon = QString::fromLatin1("red");
		tip = QString::fromLocal8Bit("构型失败：点击重新构型");
	}
	else
	{
		tip = QString::fromLocal8Bit("未构型：点击单独构型该 CPU");
	}

	for (QHash<QPushButton *, QString>::const_iterator it = m_structBtnCpu.constBegin();
		 it != m_structBtnCpu.constEnd(); ++it)
	{
		if (it.value() != cpuFullName)
		{
			continue;
		}

		it.key()->setStyleSheet(QString("border-image:url(:/UI/Resources/UI/%1.png)").arg(icon));
		it.key()->setToolTip(tip);
		it.key()->setCursor(Qt::PointingHandCursor);
	}
}

void SynchroDebugManagerUI::slotStructureButtonClicked()
{
	QPushButton *btn = qobject_cast<QPushButton *>(sender());
	if (btn == NULL)
	{
		return;
	}

	const QString cpuFullName = m_structBtnCpu.value(btn);
	if (cpuFullName.isEmpty())
	{
		return;
	}

	const int st = m_cpuStructState.value(cpuFullName, CpuStructNone);
	if (st == CpuStructOk)
	{
		cancelCpuStructure(cpuFullName);
		return;
	}

	/* 灰（未构型）与红（失败）都走"单独构型" */
	configureSingleCpu(cpuFullName);
}

void SynchroDebugManagerUI::oneClickStructureAll()
{
	if (gp_dataManager == nullptr)
	{
		return;
	}

	const bool showBfcc = isBfccVisible();
	int sentCount = 0;
	QStringList skippedList;

	for (int i = 0; i < gp_dataManager->m_cpuNameList.size(); ++i)
	{
		const QString &cpuName = gp_dataManager->m_cpuNameList.at(i);
		if (!showBfcc && isBfccName(cpuName))
		{
			continue;
		}

		CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuName, nullptr);
		if (mgr == nullptr || mgr->threadWorker() == nullptr)
		{
			continue;	/* 无以太网通道（如 ethernet="false"），跳过 */
		}

		const QString elfDir = gp_dataManager->m_elfDirMap.value(cpuName);
		if (elfDir.isEmpty())
		{
			skippedList << QString::fromLocal8Bit("%1(未选ELF目录)").arg(cpuName);
			continue;
		}

		QDirIterator it(elfDir, QStringList() << QString::fromLatin1("*.elf"), QDir::Files);
		if (!it.hasNext())
		{
			skippedList << QString::fromLocal8Bit("%1(目录无.elf)").arg(cpuName);
			continue;
		}

		configureSingleCpu(cpuName);
		++sentCount;
	}

	if (sentCount == 0)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("一键构型"),
			QString::fromLocal8Bit("未找到可构型的 ELF 文件，请先点击「ELF 变量表」配置各 CPU 的 ELF 路径。"));
		return;
	}

	QString msg = QString::fromLocal8Bit("[构型] 一键构型已下发至 %1 台 CPU").arg(sentCount);
	if (!skippedList.isEmpty())
	{
		msg += QString::fromLocal8Bit("；跳过：%1").arg(skippedList.join(QString::fromLocal8Bit("、")));
	}
	appendFccLog(QString(), msg, skippedList.isEmpty() ? 0 : 1, QString::fromLocal8Bit("构型"));
}

void SynchroDebugManagerUI::configureSingleCpu(const QString &cpuFullName)
{
	if (!m_CPURunControlManagerMap.contains(cpuFullName))
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("该 CPU 未接入命令通道，无法构型"), 2);
		return;
	}

	const QString elfDir = gp_dataManager->m_elfDirMap.value(cpuFullName);
	if (elfDir.isEmpty())
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("未指定 ELF 目录，无法构型"), 2);
		return;
	}

	QStringList elfNameList;
	QDirIterator it(elfDir, QStringList() << "*.elf", QDir::Files);
	while (it.hasNext())
	{
		it.next();
		elfNameList.append(it.fileName());
	}

	if (elfNameList.isEmpty())
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("ELF 目录里没有 .elf 文件：%1")
				   .arg(QDir::toNativeSeparators(elfDir)), 2);
		return;
	}

	const QString payload = QString::fromLatin1("ELFStructure:") + elfNameList.join(QString::fromLatin1(","));
	m_CPURunControlManagerMap[cpuFullName]->sendSystemCmd(CmdStructure, 0, 0, 0, payload);

	logCpuLine(cpuFullName, QString::fromLocal8Bit("已单独下发构型请求（%1 个 ELF：%2）")
			   .arg(elfNameList.size()).arg(elfNameList.join(QString::fromLatin1(","))), 0);
}

void SynchroDebugManagerUI::cancelCpuStructure(const QString &cpuFullName)
{
	CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuFullName, nullptr);
	if (mgr == nullptr || mgr->threadWorker() == nullptr)
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("该 CPU 未接入命令通道，无法下发 0x15 取消构型"), 2);
		return;
	}

	const QMessageBox::StandardButton ans = QMessageBox::question(
		this,
		QString::fromLocal8Bit("取消构型"),
		QString::fromLocal8Bit("确认向 %1 下发取消构型指令（0x15）并复位构型状态吗？").arg(cpuFullName),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No);
	if (ans != QMessageBox::Yes)
	{
		return;
	}

	mgr->sendSystemCmd(CmdCancelStructure, 0, 0, 0, QString::fromLatin1("ELFUnstructure"));
	logCpuLine(cpuFullName, QString::fromLocal8Bit("已单独下发 0x15 取消构型请求，等待目标机回执"), 0);
}

void SynchroDebugManagerUI::oneClickCancelStructureAll()
{
	if (gp_dataManager == nullptr)
	{
		return;
	}

	const bool showBfcc = isBfccVisible();
	QStringList targetCpus;
	for (int i = 0; i < gp_dataManager->m_cpuNameList.size(); ++i)
	{
		const QString &cpuName = gp_dataManager->m_cpuNameList.at(i);
		if (!showBfcc && isBfccName(cpuName))
		{
			continue;
		}

		CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuName, nullptr);
		if (mgr == nullptr || mgr->threadWorker() == nullptr)
		{
			continue;	/* 无以太网通道，跳过 */
		}
		targetCpus.append(cpuName);
	}

	if (targetCpus.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("取消构型"),
			QString::fromLocal8Bit("未找到已接入命令通道的可见 CPU。"));
		return;
	}

	const QMessageBox::StandardButton ans = QMessageBox::question(
		this,
		QString::fromLocal8Bit("取消构型"),
		QString::fromLocal8Bit("确认向全部 %1 台可见 CPU（%2）下发取消构型指令（0x15）吗？")
			.arg(targetCpus.size())
			.arg(targetCpus.join(QString::fromLocal8Bit("、"))),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No);
	if (ans != QMessageBox::Yes)
	{
		return;
	}

	const QString payload = QString::fromLatin1("ELFUnstructure");
	for (int i = 0; i < targetCpus.size(); ++i)
	{
		const QString &cpuName = targetCpus.at(i);
		CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuName, nullptr);
		if (mgr != nullptr)
		{
			mgr->sendSystemCmd(CmdCancelStructure, 0, 0, 0, payload);
		}
	}

	appendFccLog(QString(),
		QString::fromLocal8Bit("[构型] 一键取消构型（0x15）已下发至 %1 台 CPU").arg(targetCpus.size()),
		0,
		QString::fromLocal8Bit("构型"));
}

void SynchroDebugManagerUI::applyCancelStructureResult(const QString &cpuName, bool isSuccess)
{
	if (!isSuccess)
	{
		logCpuLine(cpuName, QString::fromLocal8Bit("0x15 取消构型失败或超时，保持当前构型状态"), 2);
		return;
	}

	m_cpuStructState.insert(cpuName, CpuStructNone);
	if (gp_dataManager != nullptr)
	{
		gp_dataManager->m_cpuStructureStatusMap[cpuName] = false;
	}
	applyStructureState(cpuName);

	logCpuLine(cpuName, QString::fromLocal8Bit("0x15 取消构型成功，已复位为未构型状态"), 0);
}



void SynchroDebugManagerUI::runStart()
{
	// Q3（00c 清单）：GO 放行改由配置的 goMode=auto 承担，界面不再逐台发 0x01。
	// 此处只负责启动绘图。
	if (!m_currentReadDataGvInfoList.isEmpty())
	{
		startVariablePlot();
	}
}

void SynchroDebugManagerUI::initDynamicAnalysisTableWidget()
{
	ui.dynamicAnalysisTableWidget->setContextMenuPolicy(Qt::CustomContextMenu);
	ui.dynamicAnalysisTableWidget->setSelectionBehavior(QTableWidget::SelectRows);	//设置选中一行


	////设置表格背景透明
	//ui.tableWidget->setStyleSheet("background-color: transparent;");
	//ui.tableWidget->setAttribute(Qt::WA_TranslucentBackground, true);
	//设置表头样式
	//ui.historyTaskTreeWidget->header()->setStyleSheet(QHeaderViewQss);


	QHeaderView *header = ui.dynamicAnalysisTableWidget->horizontalHeader();


	// 设置为自适应内容大小模式
	//header->setSectionResizeMode(QHeaderView::ResizeToContents);
	header->setStretchLastSection(true); // 最后一列拉伸

	 // 设置表头文字的对齐方式为居中
	header->setDefaultAlignment(Qt::AlignCenter);

	ui.dynamicAnalysisTableWidget->setColumnWidth(0, 100);
	ui.dynamicAnalysisTableWidget->setColumnWidth(1, 100);
	ui.dynamicAnalysisTableWidget->setColumnWidth(2, 100);
	ui.dynamicAnalysisTableWidget->setColumnWidth(3, 100);
	ui.dynamicAnalysisTableWidget->setColumnWidth(4, 100);

	//隐藏行表头
	ui.dynamicAnalysisTableWidget->verticalHeader()->setVisible(false);
}

void SynchroDebugManagerUI::updataDynamicAnalysisTableWidget(const QMap<QString, FccSyncConfigInfo> &fccSyncConfigInfoMap, bool isAppend)
{
	int row = ui.dynamicAnalysisTableWidget->rowCount();
	if (!isAppend)
	{
		ui.dynamicAnalysisTableWidget->setRowCount(0);//不能使用clear()方法，它只能清除内容但不能删除行
		row = 0;
		m_currentReadDataGvInfoList.clear();
	}
	
	for (auto fccItem = fccSyncConfigInfoMap.begin(); fccItem != fccSyncConfigInfoMap.end(); ++fccItem)
	{
		const FccSyncConfigInfo &fccSyncConfigInfo = fccItem.value();
		for (auto cpuItem = fccSyncConfigInfo.m_cpuSyncConfigInfoMap.begin(); cpuItem != fccSyncConfigInfo.m_cpuSyncConfigInfoMap.end(); ++cpuItem)
		{
			const CpuSyncConfigInfo &cpuSyncConfigInfo = cpuItem.value();

			//首先查看是否有变量下发
			for (GVNameType gvInfo : cpuSyncConfigInfo.m_gvInfoList)
			{
				m_currentReadDataGvInfoList.append(gvInfo);

				ui.dynamicAnalysisTableWidget->insertRow(row);
				int col = 0;

				/* U47：首列「绘图选择」已取消，本函数（历史路径，当前无调用点）
				   同步按 5 列口径填，免得将来被复用又填出 6 列 */
				QTableWidgetItem *cpuFullItem = new QTableWidgetItem(QString("%1").arg(cpuSyncConfigInfo.m_cpuFullName));
				ui.dynamicAnalysisTableWidget->setItem(row, col++, cpuFullItem);
				cpuFullItem->setFlags(cpuFullItem->flags() & (~Qt::ItemIsEditable)); //设置表格不可编辑

				QTableWidgetItem *varNameItem = new QTableWidgetItem(QString("%1").arg(gvInfo.m_varName));
				ui.dynamicAnalysisTableWidget->setItem(row, col++, varNameItem);
				varNameItem->setFlags(varNameItem->flags() & (~Qt::ItemIsEditable));

				QTableWidgetItem *varTypeItem = new QTableWidgetItem(QString("%1").arg(gvInfo.m_varType));
				ui.dynamicAnalysisTableWidget->setItem(row, col++, varTypeItem);
				varTypeItem->setFlags(varTypeItem->flags() & (~Qt::ItemIsEditable));

				QTableWidgetItem *addressItem = new QTableWidgetItem(QString::fromLocal8Bit("%1").arg(gvInfo.m_elfVarProtocolInfo.m_address));
				ui.dynamicAnalysisTableWidget->setItem(row, col++, addressItem);
				addressItem->setFlags(addressItem->flags() & (~Qt::ItemIsEditable));

				QTableWidgetItem *inputValueItem = new QTableWidgetItem(QString(""));
				ui.dynamicAnalysisTableWidget->setItem(row++, col++, inputValueItem);
			}
		}
	}
	
}


void SynchroDebugManagerUI::startVariablePlot()
{
	// 变量数据来源改为周期回传帧（U12 接入后由数据源提供），此处只负责启动绘图刷新
	if (mp_variablePlotUI)
	{
		mp_variablePlotUI->start();
	}
}

void SynchroDebugManagerUI::stopVariablePlot()
{
	if (mp_variablePlotUI)
	{
		mp_variablePlotUI->stop();
	}
}

void SynchroDebugManagerUI::initSubSystemUDPComWorker()
{
	mp_subSystemUDPComThread = new QThread(this);
	mp_subSystemUDPComWorker = new UDPOperWorker(MonitoringSoftware, SoftWare, nullptr);
	mp_subSystemUDPComWorker->moveToThread(mp_subSystemUDPComThread);
	connectSubSystemUDPComWorker(mp_subSystemUDPComThread, mp_subSystemUDPComWorker);
	mp_subSystemUDPComThread->start(QThread::HighPriority);

	emit signalStartUDPWorker();
}

void SynchroDebugManagerUI::connectSubSystemUDPComWorker(QThread * thread, UDPOperWorker * worker)
{
	connect(this, &SynchroDebugManagerUI::signalStartUDPWorker, worker, &UDPOperWorker::slotStartDeal);
	connect(this, &SynchroDebugManagerUI::signalStopUDPWorker, worker, &UDPOperWorker::slotStopDeal);	

	connect(thread, &QThread::finished, worker, &UDPOperWorker::deleteLater);
}

void SynchroDebugManagerUI::disconnectSubSystemUDPComWorker(QThread * thread, UDPOperWorker * worker)
{
}

/*
void SynchroDebugManagerUI::updateButtonStatus()
{
	if (m_runStatus == Running)
	{
		mp_oneClickStructure->setEnabled(false);
		ui.runBtn->setEnabled(false);
		ui.resetBtn->setEnabled(true);
		ui.stopBtn->setEnabled(true);
	}
	else if (m_runStatus == RunPause)
	{
		mp_oneClickStructure->setEnabled(true);
		ui.runBtn->setEnabled(false);
		ui.resetBtn->setEnabled(true);
		ui.stopBtn->setEnabled(true);
	}
	else if (m_runStatus == RunStop)
	{
		mp_oneClickStructure->setEnabled(true);
		ui.runBtn->setEnabled(true);
		ui.resetBtn->setEnabled(false);
		ui.stopBtn->setEnabled(false);
	}
}*/

// ==================== 00c Step 2：配置预览 / 配置下发 / 离散量按选中 CPU ====================

void SynchroDebugManagerUI::initConfigPreview()
{
	// 原同步配置区位置改放可复用的配置预览控件（跨 CPU，4 列）
	if (ui.configPreviewHost == nullptr || ui.configPreviewHostLayout == nullptr)
	{
		return;
	}

	mp_configPreview = new DcPreviewPanel(DcPreviewPanel::PreviewCross, ui.configPreviewHost);

	// 左右边距归零：本页要给"配置预览"这一块与上方的构型状态分组框、下方的配置与运行按钮
	// 用同一条左右边界（见 .ui 里 configPreviewOuterLayout / configPreviewHeaderLayout 的
	// leftMargin、rightMargin 都改成 0）。控件自身还留着 8px 边距的话，表格仍会比上下两块窄一圈。
	// 只改本实例，调试配置页底部那份单 CPU 预览保留原来的 8px。
	if (QLayout *previewLayout = mp_configPreview->layout())
	{
		previewLayout->setContentsMargins(0, 6, 0, 6);
	}

	ui.configPreviewHostLayout->addWidget(mp_configPreview);

	// 默认只看有采集/写回/注入的点（00c 清单第四节第 1 条）
	mp_configPreview->setOnlyFunctional(true);
}

void SynchroDebugManagerUI::initSelectedCpuNames()
{
	// 参与下发 / 停止 / 复位的 CPU：默认全部。
	// 替代原同步配置的 4 个 FCC 勾选（Q5 要删的入口）。
	m_selectedCpuNames.clear();
	QMap<QString, CPURunControlManager *>::const_iterator it;
	for (it = m_CPURunControlManagerMap.constBegin(); it != m_CPURunControlManagerMap.constEnd(); ++it)
	{
		m_selectedCpuNames.insert(it.key());
	}
}

void SynchroDebugManagerUI::setConfigPage(DebugConfigUI *debugConfigUI)
{
	mp_debugConfigUI = debugConfigUI;

	// 立即同步一次预览：不必等第一次 signalPreviewDataChanged
	if (debugConfigUI != nullptr)
	{
		syncPreviewFrom(debugConfigUI);
	}
}

void SynchroDebugManagerUI::slotGotoDebugConfigPage()
{
	emit signalGotoDebugConfigPage();
}

bool SynchroDebugManagerUI::selectTargetCpusDialog(const QString &title, const QString &hint,
													 const QString &okText, QStringList &targetsOut)
{
	targetsOut.clear();

	QStringList candidates;
	QMap<QString, CPURunControlManager *>::const_iterator it;
	for (it = m_CPURunControlManagerMap.constBegin(); it != m_CPURunControlManagerMap.constEnd(); ++it)
	{
		if (m_downloadCpuNames.contains(it.key()))
		{
			candidates << it.key();
		}
	}
	if (candidates.isEmpty())
	{
		QMessageBox::information(this, title,
			QString::fromLocal8Bit("没有可操作的 CPU（BFCC 不参与以太网）。"));
		return false;
	}
	std::sort(candidates.begin(), candidates.end());

	QDialog dlg(this);
	dlg.setWindowTitle(title);
	QVBoxLayout *dlgLayout = new QVBoxLayout(&dlg);
	dlgLayout->addWidget(new QLabel(hint, &dlg));

	QList<QCheckBox *> boxes;
	for (int i = 0; i < candidates.size(); ++i)
	{
		QCheckBox *box = new QCheckBox(candidates.at(i), &dlg);
		box->setChecked(true);
		dlgLayout->addWidget(box);
		boxes << box;
	}

	QHBoxLayout *btnLayout = new QHBoxLayout();
	QPushButton *btnAll = new QPushButton(QString::fromLocal8Bit("全选"), &dlg);
	QPushButton *btnNone = new QPushButton(QString::fromLocal8Bit("全不选"), &dlg);
	QPushButton *btnOk = new QPushButton(okText, &dlg);
	QPushButton *btnCancel = new QPushButton(QString::fromLocal8Bit("取消"), &dlg);
	btnOk->setDefault(true);
	btnLayout->addWidget(btnAll);
	btnLayout->addWidget(btnNone);
	btnLayout->addStretch();
	btnLayout->addWidget(btnOk);
	btnLayout->addWidget(btnCancel);
	dlgLayout->addLayout(btnLayout);

	connect(btnAll, &QPushButton::clicked, &dlg, [&boxes]() {
		for (int i = 0; i < boxes.size(); ++i)
		{
			boxes.at(i)->setChecked(true);
		}
	});
	connect(btnNone, &QPushButton::clicked, &dlg, [&boxes]() {
		for (int i = 0; i < boxes.size(); ++i)
		{
			boxes.at(i)->setChecked(false);
		}
	});
	connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
	connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);

	if (dlg.exec() != QDialog::Accepted)
	{
		return false;
	}

	for (int i = 0; i < boxes.size(); ++i)
	{
		if (boxes.at(i)->isChecked())
		{
			targetsOut << boxes.at(i)->text();
		}
	}
	if (targetsOut.isEmpty())
	{
		QMessageBox::information(this, title,
			QString::fromLocal8Bit("请至少选择一台 CPU。"));
		return false;
	}
	return true;
}

void SynchroDebugManagerUI::slotConfigDownloadClicked()
{
	// S13：下发属于测试配置动作，检验角色不可用
	if (!permAllow(CapConfigDownload, QString::fromLocal8Bit("配置下发")))
	{
		return;
	}

	/* R5：取消「未点校验就不让下发」的人工前置卡口，改为下发前自动校验全部 CPU。
	   校验通过则直接继续选择目标 CPU 并下发；不通过则拦截并弹窗列出错误摘要，
	   支持一键跳转到已自动定位标红的「调试配置」页。
	   注意：compileForCpu() 内部仍有重新推导 + 编译期校验作为双保险；
	   「结束测试(清配置)」（slotClearConfigClicked）下发固定 26 B 空配置，不走此校验。 */
	if (mp_debugConfigUI == nullptr)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("配置下发"),
			QString::fromLocal8Bit("调试配置页尚未初始化，无法下发。"));
		return;
	}
	QString errSummary;
	if (!mp_debugConfigUI->validateAll(&errSummary))
	{
		const QString logText = QString::fromLocal8Bit("[配置] 下发已拦截：自动校验未通过：\n%1").arg(errSummary);
		Log::warn(logText);
		appendFccLog(QString(), logText, 2, QString::fromLocal8Bit("配置"));
		QMessageBox box(QMessageBox::Warning, QString::fromLocal8Bit("配置下发"),
			QString::fromLocal8Bit("当前调试配置未通过校验，已阻止下发。\n已自动定位到出错 CPU 并标红单元格：\n\n%1")
				.arg(errSummary),
			QMessageBox::NoButton, this);
		QPushButton *gotoBtn = box.addButton(QString::fromLocal8Bit("前往调试配置页"), QMessageBox::AcceptRole);
		box.addButton(QString::fromLocal8Bit("关闭"), QMessageBox::RejectRole);
		box.exec();
		if (box.clickedButton() == gotoBtn)
		{
			emit signalGotoDebugConfigPage();
		}
		return;
	}

	QStringList targets;
	if (!selectTargetCpusDialog(QString::fromLocal8Bit("配置下发"),
								QString::fromLocal8Bit("选择要下发的 CPU（默认全选）："),
								QString::fromLocal8Bit("下发"), targets))
	{
		return;
	}

	// 00c Step 7：逐台编译 + 真下发。
	// 顺序必须是"先注入组表、再启动分片下发"——组表不进，回传解析会整帧丢弃。
	/* R4：新一轮配置下发前，若正在记录上一轮则先自动停录保存，并清除旧预约 */
	if (m_recording)
	{
		stopRecordingInternal();
		appendFccLog(QString(), QString::fromLocal8Bit("[记录] 新配置下发前已自动停止并保存上一轮记录"), 0,
			QString::fromLocal8Bit("数据记录"));
	}
	m_autoRecordArmed = false;
	m_autoRecordTargetSeqs.clear();
	m_autoRecordBaselineValidFrames.clear();

	QStringList failed;

	// S06：新一轮下发，进度文案去重缓存清零（否则首片文案与上轮末片相同时不刷新）
	m_lastDownloadProgressText.clear();

	/* S19（C-2）：建立本轮汇总表 —— 只统计用户勾选的台。 */
	m_downloadAgg.clear();
	m_downloadTargetCount = targets.size();
	for (int i = 0; i < targets.size(); ++i)
	{
		m_downloadAgg.insert(targets.at(i), DownloadAgg());
	}

	for (int i = 0; i < targets.size(); ++i)
	{
		const QString &cpuFullName = targets.at(i);

		MulticastPortInfo portInfo;
		if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("下发失败：未在组播配置里"));
			failed << cpuFullName;
			continue;
		}

		if (mp_debugConfigUI == nullptr)
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("下发失败：调试配置页未初始化"));
			failed << cpuFullName;
			continue;
		}

		CompiledConfig compiled;
		QString errText;
		if (!mp_debugConfigUI->compileForCpu(int(portInfo.m_id), compiled, errText))
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("编译失败：%1").arg(errText));
			/* 同时写文件日志：编译失败原因只在控制台滚动区里，事后翻不出来 */
			Log::warn(QString::fromLocal8Bit("[配置] %1 编译失败：%2").arg(cpuFullName).arg(errText));
			failed << cpuFullName;
			continue;
		}

		QMap<QString, CPURunControlManager *>::iterator mgrIt =
			m_CPURunControlManagerMap.find(cpuFullName);
		MulticastThreadWork *worker =
			(mgrIt == m_CPURunControlManagerMap.end()) ? nullptr : (*mgrIt)->threadWorker();

		if (worker == nullptr)
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("下发失败：通信线程未就绪"));
			failed << cpuFullName;
			continue;
		}

		// S01/S02：把"变量名 → 槽位"交给绘图与动态分析表。
		// 映射必须取自本次编译产物（slotOfSample 与 samples 按下标对齐），
		// 不能另算一遍——另算就是"显示的变量表是新的、数据里的槽位含义是旧的"。
		{
			const DebugConfig cfg = mp_debugConfigUI->configStore().value(int(portInfo.m_id));
			VariablePlotUI::SnapshotBinding binding;
			binding.cpuFullName = cpuFullName;
			// S10：用 VarDataSource 抽象替代直接持有 DebugDataBus* —— 回放时可换数据源
			binding.source = new TxVarDataSource((*mgrIt)->dataBus());

			const size_t n = std::min(cfg.samples.size(), compiled.plan.slotOfSample.size());
			QHash<quint16, QString> slotVarName;	// S09：slot → 变量名（record.json / CSV 用）
			for (size_t k = 0; k < n; ++k)
			{
				const SampleItem &sample = cfg.samples[k];
				if (sample.varName.empty())
				{
					continue;	// 手工指定的采集行没有变量名，绘图对不上，跳过
				}

				VariablePlotUI::VarSlot vs;
				vs.slot = compiled.plan.slotOfSample[k];
				vs.type = sample.type;
				vs.width = sample.width;
				const QString varName = QString::fromStdString(sample.varName);
				binding.vars.insert(varName, vs);
				slotVarName.insert(vs.slot, varName);
			}

			if (mp_variablePlotUI != nullptr)
			{
				mp_variablePlotUI->setSnapshotBinding(int(portInfo.m_id), binding);
			}
			m_cpuFullNameById.insert(int(portInfo.m_id), cpuFullName);	// S03：cpuId → 名字

			/* R1：下发时刻冻结当次实际编译下发的配置快照 + varDefs + 控制周期 */
			m_deployedConfigs.insert(int(portInfo.m_id), cfg);
			{
				QVector<DeployedVarDef> defs;
				const size_t defN = std::min(cfg.samples.size(), compiled.plan.slotOfSample.size());
				for (size_t k = 0; k < defN; ++k)
				{
					const SampleItem &sample = cfg.samples[k];
					if (sample.varName.empty())
					{
						continue;
					}
					DeployedVarDef def;
					def.slot = compiled.plan.slotOfSample[k];
					def.varName = sample.varName;
					def.type = sample.type;
					def.width = sample.width;
					def.addr = sample.addr;
					def.ppId = sample.ppId;
					defs.append(def);
				}
				m_deployedVarDefs.insert(int(portInfo.m_id), defs);
			}
			{
				const uint32_t profileCycle = (mp_debugConfigUI != nullptr)
					? mp_debugConfigUI->platformProfile().timing.cycleUs : 0u;
				m_deployedCycleUs = (profileCycle > 0u) ? profileCycle : 10000u;
			}

			/* S09：登记"要记录哪些槽位"。
			   取组表展开（firstSlot..firstSlot+count-1），而不是只取有变量名的槽 ——
			   空洞槽位也要按原样留存，回放时才能复现同一份组表布局。 */
			{
				QVector<quint16> recordSlots;
				for (size_t k = 0; k < compiled.plan.groups.size(); ++k)
				{
					const GroupRange &g = compiled.plan.groups[k];
					for (quint32 s = g.firstSlot; s < quint32(g.firstSlot) + g.count; ++s)
					{
						recordSlots.append(quint16(s));
					}
				}
				m_recordSlotsByCpu.insert(int(portInfo.m_id), recordSlots);
				m_slotVarNameByCpu.insert(int(portInfo.m_id), slotVarName);
				m_configSeqByCpu.insert(int(portInfo.m_id), compiled.seq);
				m_clearSeqByCpu.remove(int(portInfo.m_id));

				/* S04：本轮是新配置，之前那个"已生效"不再成立 —— 必须等这次重启后的
				   状态帧重新确认，否则界面会一直显示上一次的绿灯。 */
				m_dbgTrack[int(portInfo.m_id)].announcedActive = false;
				m_dbgTrack[int(portInfo.m_id)].announcedMismatchSeq = 0;
				m_dlState[int(portInfo.m_id)].onStart();
			}

			logCpuState(cpuFullName, QString::fromLocal8Bit("绘图映射 %1 条").arg(binding.vars.size()));
		}

		// 组表：每 6 字节一条（groupId / firstSlot / count，各 u16 大端）
		QByteArray planBlob;
		for (size_t k = 0; k < compiled.plan.groups.size(); ++k)
		{
			const GroupRange &g = compiled.plan.groups[k];
			planBlob.append(char((g.groupId >> 8) & 0xFF));
			planBlob.append(char(g.groupId & 0xFF));
			planBlob.append(char((g.firstSlot >> 8) & 0xFF));
			planBlob.append(char(g.firstSlot & 0xFF));
			planBlob.append(char((g.count >> 8) & 0xFF));
			planBlob.append(char(g.count & 0xFF));
		}

		const QByteArray blob(reinterpret_cast<const char *>(compiled.blob.data()),
							  int(compiled.blob.size()));

		QMetaObject::invokeMethod(worker, "slotApplyConfigPlan", Qt::QueuedConnection,
			Q_ARG(quint32, compiled.seq), Q_ARG(QByteArray, planBlob));
		QMetaObject::invokeMethod(worker, "slotStartConfigDownload", Qt::QueuedConnection,
			Q_ARG(QByteArray, blob), Q_ARG(quint32, compiled.seq));

		logCpuState(cpuFullName, QString::fromLocal8Bit("下发中：%1 字节 / %2 组 / seq=%3")
			.arg(int(compiled.blob.size()))
			.arg(int(compiled.plan.groups.size()))
			.arg(compiled.seq));
	}

	/* S19（C-2）：编译失败 / 线程未就绪的台不会有 result 回调，
	   必须在这里标成失败，否则汇总会永远显示“还差这几台”。 */
	for (int i = 0; i < failed.size(); ++i)
	{
		if (m_downloadAgg.contains(failed.at(i)))
		{
			m_downloadAgg[failed.at(i)].state = 3;
		}
	}

	/* 原来这里发两条（“下发中 N 台” / “下发失败 N 台”），后一条会把前一条盖掉；
	   现在统一由汇总算一条。 */
	refreshDownloadAggregateText();

	runStart();
}

void SynchroDebugManagerUI::slotClearConfigClicked()
{
	if (!permAllow(CapConfigDownload, QString::fromLocal8Bit("结束测试(清配置)")))
	{
		return;
	}

	QStringList targets;
	if (!selectTargetCpusDialog(
			QString::fromLocal8Bit("结束测试(清配置)"),
			QString::fromLocal8Bit("将向所选 CPU 下发 26 B 空配置（0 断点/0 动作）；\n"
								   "严格 Q-06 下请先点停止；下发成功后重新上电即恢复正常态（不清空当前配置页）："),
			QString::fromLocal8Bit("下发空配置"), targets))
	{
		return;
	}

	/* R4：结束测试(清配置)不预约自动记录，并立即清除之前的预约 */
	{
		const bool wasArmed = m_autoRecordArmed;
		m_autoRecordArmed = false;
		m_autoRecordTargetSeqs.clear();
		m_autoRecordBaselineValidFrames.clear();
		if (wasArmed)
		{
			appendFccLog(QString(), QString::fromLocal8Bit("[记录] 结束测试(清配置)：已取消自动记录预约"), 0,
				QString::fromLocal8Bit("数据记录"));
		}
	}

	/* D1：记录中执行「结束测试(清配置)」——先自动停止并落盘本次记录，
	   避免后续清掉 m_recordSlotsByCpu 导致正在记录的槽位丢数据。 */
	if (m_recording)
	{
		stopRecordingInternal();
		appendFccLog(QString(), QString::fromLocal8Bit("[记录] 结束测试(清配置)：已自动停止记录并落盘"), 0,
			QString::fromLocal8Bit("数据记录"));
	}

	QStringList failed;
	m_lastDownloadProgressText.clear();
	m_downloadAgg.clear();
	m_downloadTargetCount = targets.size();
	for (int i = 0; i < targets.size(); ++i)
	{
		m_downloadAgg.insert(targets.at(i), DownloadAgg());
	}

	for (int i = 0; i < targets.size(); ++i)
	{
		const QString &cpuFullName = targets.at(i);
		MulticastPortInfo portInfo;
		if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("清配置失败：未在组播配置里"));
			failed << cpuFullName;
			continue;
		}
		const int cpuId = int(portInfo.m_id);

		CompiledConfig compiled;
		QString errText;
		if (mp_debugConfigUI != nullptr)
		{
			if (!mp_debugConfigUI->compileEmptyForCpu(cpuId, compiled, errText))
			{
				logCpuState(cpuFullName, QString::fromLocal8Bit("编译空配置失败：%1").arg(errText));
				failed << cpuFullName;
				continue;
			}
		}
		else
		{
			DebugConfig emptyCfg;
			emptyCfg.cpuId = (uint8_t)cpuId;
			emptyCfg.goMode = (uint8_t)DC_GO_AUTO;
			emptyCfg.autoGoCycle = 0u;
			CompileOptions opts;
			opts.seq = uint32_t(QDateTime::currentMSecsSinceEpoch() / 1000);
			if (opts.seq <= m_configSeqByCpu.value(cpuId, 0u))
			{
				opts.seq = m_configSeqByCpu.value(cpuId, 0u) + 1u;
			}
			std::vector<DcError> errs;
			if (!compileDebugConfig(emptyCfg, compiled, errs, opts))
			{
				logCpuState(cpuFullName, QString::fromLocal8Bit("编译空配置失败"));
				failed << cpuFullName;
				continue;
			}
		}

		QMap<QString, CPURunControlManager *>::iterator mgrIt =
			m_CPURunControlManagerMap.find(cpuFullName);
		MulticastThreadWork *worker =
			(mgrIt == m_CPURunControlManagerMap.end()) ? nullptr : (*mgrIt)->threadWorker();
		if (worker == nullptr)
		{
			logCpuState(cpuFullName, QString::fromLocal8Bit("清配置失败：通信线程未就绪"));
			failed << cpuFullName;
			continue;
		}

		/* D5 修复：结束测试(清配置)只清记录槽位，**不得覆盖**绘图/动态分析表的变量绑定。
		   原实现用空 vars 的 SnapshotBinding 覆盖原绑定，导致之后离线回放时
		   record.json.vars 与「当前绑定变量数 0」判为槽位不一致，且 snapshotValue
		   找不到变量映射，绘图与动态表都无数据。数据源仍指向同一 dataBus，保留原绑定即可。 */
		m_cpuFullNameById.insert(cpuId, cpuFullName);
		m_recordSlotsByCpu.remove(cpuId);
		m_slotVarNameByCpu.remove(cpuId);
		m_configSeqByCpu.insert(cpuId, compiled.seq);
		m_clearSeqByCpu.insert(cpuId, compiled.seq);
		m_dbgTrack[cpuId].announcedActive = false;
		m_dbgTrack[cpuId].announcedMismatchSeq = 0;
		m_dlState[cpuId].onStart();

		const QByteArray emptyPlan;
		const QByteArray blob(reinterpret_cast<const char *>(compiled.blob.data()),
							  int(compiled.blob.size()));

		QMetaObject::invokeMethod(worker, "slotApplyConfigPlan", Qt::QueuedConnection,
			Q_ARG(quint32, compiled.seq), Q_ARG(QByteArray, emptyPlan));
		QMetaObject::invokeMethod(worker, "slotStartConfigDownload", Qt::QueuedConnection,
			Q_ARG(QByteArray, blob), Q_ARG(quint32, compiled.seq));

		logCpuState(cpuFullName, QString::fromLocal8Bit("下发空配置中（%1 B，seq=%2）")
			.arg(int(compiled.blob.size())).arg(compiled.seq));
	}

	for (int i = 0; i < failed.size(); ++i)
	{
		if (m_downloadAgg.contains(failed.at(i)))
		{
			m_downloadAgg[failed.at(i)].state = 3;
		}
	}
	refreshDownloadAggregateText();
	/* U51：结束测试(清配置)不再启动新一轮绘图；仅暂停仿真计时器，保留当前曲线供查看。 */
	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->pause();
	}
}

void SynchroDebugManagerUI::applyDiscreteToSelected(bool att, bool reset, bool failReset, const QString &actionText)
{
	// 00c Step 2：原同步配置的勾选删除后，按 m_selectedCpuNames 作用（默认全选）
	const bool daqReady = (mp_discreteOut != nullptr && mp_discreteOut->isInitialized());
	bool writeFailed = false;

	QMap<QString, CPURunControlManager *>::const_iterator it;
	for (it = m_CPURunControlManagerMap.constBegin(); it != m_CPURunControlManagerMap.constEnd(); ++it)
	{
		const QString &cpuFullName = it.key();
		if (!m_selectedCpuNames.contains(cpuFullName))
		{
			continue;
		}

		MulticastPortInfo portInfo;
		if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
		{
			continue;
		}

		const int devIdx = fccNameToDiscIndex(portInfo.m_fccName);
		if (devIdx < 0 || !daqReady)
		{
			continue;
		}

		// S08：三路信号；setChannel 内部是"读改写"，可以连续调用。
		// 写失败要单独记：applyMask 失败时**不更新** m_currentData，
		// 于是期望值还是旧的、读回也是旧的 → 读回校验会"通过"，把写失败掩盖掉。
		if (reset && !mp_discreteOut->setChannel(DISC_CH(devIdx, SIG_RESET), true))
		{
			writeFailed = true;
		}
		if (att && !mp_discreteOut->setChannel(DISC_CH(devIdx, SIG_ATT), true))
		{
			writeFailed = true;
		}
		if (failReset && !mp_discreteOut->setChannel(DISC_CH(devIdx, SIG_FAIL_RESET), true))
		{
			writeFailed = true;
		}

		Log::info(QString::fromLocal8Bit("%1（%2）").arg(actionText).arg(portInfo.m_fccName));
	}

	if (!daqReady)
	{
		// 板卡没起来时不能装作按下去了 —— 这是 03 §3.7「板卡异常」的第一种表现
		appendFccLog(QString(), QString::fromLocal8Bit(
			"[离散量] %1 失败：板卡未初始化（%2）")
			.arg(actionText)
			.arg(mp_discreteOut == nullptr ? QString::fromLocal8Bit("管理器未创建")
										   : QString::number(mp_discreteOut->lastError())), 2);
		return;
	}

	if (writeFailed)
	{
		// 写都没成功就不必读回：期望值没更新，读回必然"一致"，只会掩盖问题
		m_exceptionLog.onCardError(-1, 0, quint64(QDateTime::currentMSecsSinceEpoch()));
		appendFccLog(QString(), QString::fromLocal8Bit(
			"[离散量] 输出写失败（驱动错误 %1）：%2")
			.arg(mp_discreteOut->lastError())
			.arg(actionText), 2);
		return;
	}

	/* S08：延时读回校验。
	   输出建立需要时间，紧接着读回读到的多半还是旧电平 —— 会报一堆假的"读回不一致"。
	   期望值取 currentMask()（上位机侧状态），不能用 readMask()：那是实际值，
	   拿实际值校验实际值永远通过。 */
	m_pendingDiscreteMask = mp_discreteOut->currentMask();
	QTimer::singleShot(50, this, &SynchroDebugManagerUI::slotVerifyDiscreteOutput);
}

void SynchroDebugManagerUI::initDiscreteOutput()
{
	/* S08：补上 U15b 的缺口 —— 管理器与 DAQ 实现全工程都没 new 过。
	   不补这块，applyDiscreteToSelected 每台都在 nullptr 处 continue，
	   读回校验也无从谈起（这就是 00b 里"离散量 🟡 部分"的真实原因）。 */
	mp_daqOut = new ArtDaqOut();
	mp_discreteOut = new DiscreteOutputManager();
	mp_discreteOut->setDaq(mp_daqOut);

	// 极性：04 号文默认高有效（DISC_ACTIVE_HIGH_DEFAULT=1）。
	// 飞控方尚未确认（S00 第 4 项），真值定了只改这一处。
	mp_discreteOut->setActiveLevel(DISC_ACTIVE_HIGH_DEFAULT != 0);

	const int rc = mp_discreteOut->init();
	if (rc != 0)
	{
		// 开发机没装板卡/驱动是常态：不炸，只提示不可用
		Log::warn(QString::fromLocal8Bit(
			"离散量板卡初始化失败（错误码 %1）：停止/复位/故障复位将不可用").arg(rc));
	}
}

void SynchroDebugManagerUI::appendFccLog(const QString &fccName, const QString &text, int logState,
	const QString &channel)
{
	if (fccName.isEmpty())
	{
		/* 设备级消息（离散量异常 / 数据记录与回放）：所有 FCC 控制台各打一条。
		   channel 缺省为「离散量」（保持其它设备级日志不变）；
		   D2：[记录]/[回放] 日志传「数据记录」。 */
		const QString title = channel.isEmpty() ? QString::fromLocal8Bit("离散量") : channel;
		QMap<QString, LogUI *>::const_iterator it;
		for (it = gp_dataManager->mp_LogUIMap.constBegin();
			 it != gp_dataManager->mp_LogUIMap.constEnd(); ++it)
		{
			if (it.value() != nullptr)
			{
				it.value()->appendLogText(text, title, logState);
			}
		}
		return;
	}

	LogUI *logUI = gp_dataManager->mp_LogUIMap.value(fccName, nullptr);
	if (logUI != nullptr)
	{
		logUI->appendLogText(text, fccName, logState);
	}
}

void SynchroDebugManagerUI::slotVerifyDiscreteOutput()
{
	if (mp_discreteOut == nullptr || !mp_discreteOut->isInitialized())
	{
		return;
	}

	const int rc = mp_discreteOut->readback(m_pendingDiscreteMask);
	if (rc == 0)
	{
		return;		// 读回与期望一致
	}

	const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
	const quint32 expected = m_pendingDiscreteMask;

	if (rc < 0)
	{
		/* 读回本身失败：卡型/接线不支持同端口回读，或驱动报错。
		   **记"读回不可用"而不是"读回不一致"** —— 判成不一致会让人去查接线，白查一场。 */
		appendFccLog(QString(), QString::fromLocal8Bit(
			"[离散量] 读回校验不可用（驱动错误 %1），本次输出未做校验").arg(mp_discreteOut->lastError()), 1);
		return;
	}

	// rc = 第一个不一致通道号 + 1
	const int ch = rc - 1;
	m_exceptionLog.onCardError(-1, uint32_t(ch), quint64(nowMs));

	appendFccLog(fccNameOfDiscChannel(ch), QString::fromLocal8Bit(
		"[异常] %1 | %2 | 片/包 %3 | 读回不一致 · 期望掩码 0x%4 · 处置：停止动作 → 重新初始化 → 再读回校验")
		.arg(QDateTime::fromMSecsSinceEpoch(nowMs).toString(QString::fromLatin1("HH:mm:ss")))
		.arg(QString::fromLocal8Bit(m_exceptionLog.typeName(EX_CARD_ERROR).c_str()))
		.arg(discreteChannelText(ch))
		.arg(expected, 0, 16), 2);
}

void SynchroDebugManagerUI::syncPreviewFrom(DebugConfigUI *src)
{
	// 00c Step 4：主窗口在 DebugConfigUI::signalPreviewDataChanged 时调本函数，
	// 把调试配置页的配置数据喂给本页的跨 CPU 预览面板（4 列）。
	if (mp_configPreview == nullptr || src == nullptr)
	{
		return;
	}

	mp_configPreview->setProfile(src->platformProfile());
	mp_configPreview->setCpuNames(src->cpuNames());
	mp_configPreview->setData(src->configStore());
	mp_configPreview->setHighlightCpu(src->currentCpu());
}

void SynchroDebugManagerUI::initDownloadCpuNames()
{
	// 00c Step 5：配置下发目标只有 6 台（BFCC 无以太网，不下发、不期待回传）
	m_downloadCpuNames.clear();

	QMap<QString, CPURunControlManager *>::const_iterator it;
	for (it = m_CPURunControlManagerMap.constBegin(); it != m_CPURunControlManagerMap.constEnd(); ++it)
	{
		QString fccName;
		MulticastPortInfo portInfo;
		if (gp_dataManager->getCpuInfo(it.key(), portInfo))
		{
			fccName = portInfo.m_fccName;
		}
		else
		{
			// DataManager 还没加载完时退化为按名字前缀判断（FCC1CPU1 -> FCC1）
			fccName = it.key();
			if (fccName.size() > 4)
			{
				fccName.chop(4);
			}
		}

		if (fccName.compare(QString::fromLatin1("BFCC"), Qt::CaseInsensitive) == 0)
		{
			continue;
		}
		m_downloadCpuNames.insert(it.key());
	}
}

/* ==================== S05：顶部状态条的链路统计 ====================
 * 03 §3.6 要求状态条 5 项：待下电重上电 / 已生效 / 断点登记 k/m / 数据中断 / 丢包率。
 * 其中断点登记要有设备上报（0x14，S04 待飞控方定字段），其余三项都能从已有的回传统计算：
 *   · 在线数 = 最近 3 s 内收到回传帧的台数（以数据桥的 lastRxMs 为准，不靠 UI 计秒）
 *   · 丢包率 = 包序号跳变丢失数 / 应有包数（TxFrameReceiver 的 gapPackets 与 totalFrames）
 *   · 数据中断 = 曾经收到过、现在全部超时
 * 1 s 轮询一次：回传是 50 Hz，没必要跟着刷；状态条是给人看的。
 */

void SynchroDebugManagerUI::initLinkStatusTimer()
{
	mp_linkStatusTimer = new QTimer(this);
	mp_linkStatusTimer->setInterval(1000);
	connect(mp_linkStatusTimer, &QTimer::timeout,
		this, &SynchroDebugManagerUI::slotRefreshLinkStatus);
	mp_linkStatusTimer->start();
}

void SynchroDebugManagerUI::slotRefreshLinkStatus()
{
	/* 3 s 无回传判"中断"（10 ms 周期下约 300 拍）。
	   A-5：阈值改由 configs/RunParams.xml 提供（出厂 3000 ms），不再写死在判断处。
	   值在启动时读定，这里每拍取一次当前值即可。 */
	const qint64 kRxTimeoutMs = qint64(rpCurrent().rxTimeoutMs);

	// 只统计有以太网通道的 CPU：BFCC 无以太网（F-42），算进分母会永远缺 2 台
	QStringList cpuNames;
	if (!m_downloadCpuNames.isEmpty())
	{
		for (QSet<QString>::const_iterator it = m_downloadCpuNames.constBegin();
			 it != m_downloadCpuNames.constEnd(); ++it)
		{
			cpuNames << *it;
		}
		std::sort(cpuNames.begin(), cpuNames.end());
	}
	else
	{
		// 组播配置还没加载完：退化为全部（此时也不会有数据，只是别让分母为 0）
		cpuNames = m_CPURunControlManagerMap.keys();
	}

	const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

	int online = 0;
	quint32 totalFrames = 0;
	quint32 gapPackets = 0;
	qint64 lastOkMs = 0;

	for (int i = 0; i < cpuNames.size(); ++i)
	{
		CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuNames.at(i), nullptr);
		if (mgr == nullptr)
		{
			continue;
		}

		const quint64 rx = mgr->lastRxMs();
		const bool rxFresh = (rx > 0 && (nowMs - qint64(rx)) < kRxTimeoutMs);
		if (rxFresh)
		{
			++online;
		}
		if (qint64(rx) > lastOkMs)
		{
			lastOkMs = qint64(rx);
		}

		quint32 frames = 0;
		quint32 gaps = 0;
		if (mgr->txPacketStats(frames, gaps))
		{
			totalFrames += frames;
			gapPackets += gaps;
		}

		/* S07：回传中断 —— 只在"由通变断"那一刻记一条异常，恢复时记一条恢复。
		   每秒都记会把日志刷满，也失去"起止时刻"的意义（03 §3.7 要的是记录起止）。
		   S04：这里升级成三态 —— 数据帧断了之后再看状态帧：
		     · 状态帧还在   → 目标机活着，只是数据帧没来 = 回传中断
		     · 状态帧也断   → 两个通道都没了 = 目标机无响应（03 §3.7 第 2 类的定义）
		     · 从没收到过状态帧（飞控方未实现 0x14）→ 按老口径记回传中断，不制造误报 */
		const int cpuId = cpuIdOf(cpuNames.at(i));
		const DbgStatusTrack ds = m_dbgTrack.value(cpuId);
		const bool statusFresh = ds.seen && (nowMs - ds.lastStatusMs) < kRxTimeoutMs;

		/* S04：第一次看到这台有回传（链路已通）就请它开始周期上报状态帧 ——
		   目的是**尽早拿到 boot_seq 基线**：否则"下发前没报过、重启后才报第一帧"
		   会被当成首次观测，判不出这次重启。每台只请一次。 */
		if (rxFresh && !m_statusRequested.contains(cpuId))
		{
			m_statusRequested.insert(cpuId);
			mgr->requestDebugStatus(SIT_DBG_REQ_START);
			/* 也要留文件证据：不然"请求发没发"只能靠猜 */
			Log::info(QString::fromLocal8Bit("[状态] 已请求 %1 开始上报 0x14（mode=1）")
				.arg(cpuNames.at(i)));
		}

		LinkDownKind want = LINK_UP;
		if (m_everHadRx && rx > 0 && !rxFresh)
		{
			want = (ds.seen && !statusFresh) ? LINK_NO_RESPONSE : LINK_TX_INTERRUPTED;
		}

		const LinkDownKind prev = m_linkDownByCpu.value(cpuId, LINK_UP);
		if (want != prev)
		{
			m_linkDownByCpu.insert(cpuId, want);

			if (want == LINK_TX_INTERRUPTED)
			{
				m_exceptionLog.onTxInterrupted(cpuId, uint32_t(mgr->lastPktSeq()), quint64(nowMs));
				if (!m_exceptionLog.entries().empty())
				{
					writeExceptionLog(cpuNames.at(i), m_exceptionLog.entries().back());
				}
			}
			else if (want == LINK_NO_RESPONSE)
			{
				m_exceptionLog.onNoResponse(cpuId, quint64(nowMs));
				if (!m_exceptionLog.entries().empty())
				{
					writeExceptionLog(cpuNames.at(i), m_exceptionLog.entries().back());
				}
			}
			else
			{
				logCpuState(cpuNames.at(i), QString::fromLocal8Bit("回传恢复"));
			}
		}
	}

	if (online > 0)
	{
		m_everHadRx = true;
	}

	emit signalOnlineCountChanged(online, cpuNames.size());

	// 样本为 0 时给 -1：状态条显示"—"。显示 0% 会被误读成"回传正常且没丢包"
	const double lossPercent = (totalFrames + gapPackets) > 0
		? 100.0 * double(gapPackets) / double(totalFrames + gapPackets)
		: -1.0;

	// 从没来过数据 = 还没开始跑，不报中断（否则一进界面就是一串红字）
	const bool rxAlive = (online > 0) || !m_everHadRx;

	const QString lastOkText = (lastOkMs > 0)
		? QDateTime::fromMSecsSinceEpoch(lastOkMs).toString(QString::fromLatin1("HH:mm:ss"))
		: QString();

	emit signalLinkStatsChanged(lossPercent, rxAlive, lastOkText);
}

void SynchroDebugManagerUI::logCpuState(const QString &cpuFullName, const QString &state)
{
	// Q4（00c 清单）：同一状态只打一遍，状态变了才追加，避免控制台被重复行刷满
	if (m_lastCpuStateLog.value(cpuFullName) == state)
	{
		return;
	}
	m_lastCpuStateLog.insert(cpuFullName, state);

	MulticastPortInfo portInfo;
	if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
	{
		return;
	}

	LogUI *logUI = gp_dataManager->mp_LogUIMap[portInfo.m_fccName];
	if (logUI != nullptr)
	{
		logUI->appendLogText(QString::fromLocal8Bit("[配置] %1").arg(state),
			portInfo.m_cpuName, 0);
	}
}

/* S04：不去重、前缀自定的一行。
   为什么不用 logCpuState：那个函数前缀写死 "[配置]" 且按文本去重 ——
   状态帧的 state/flags 变化、上电记录都需要逐条留痕，前缀也应该是 "[状态]"。 */
void SynchroDebugManagerUI::logCpuLine(const QString &cpuFullName, const QString &text, int logState)
{
	MulticastPortInfo portInfo;
	if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
	{
		return;
	}

	LogUI *logUI = gp_dataManager->mp_LogUIMap[portInfo.m_fccName];
	if (logUI != nullptr)
	{
		logUI->appendLogText(text, portInfo.m_cpuName, logState);
	}
}

/* ==================== S07：异常日志出口 ==================== */

int SynchroDebugManagerUI::cpuIdOf(const QString &cpuFullName) const
{
	// 组播配置里的 id 才是协议 CPU 号（D1：协议号与列表下标分离）
	MulticastPortInfo portInfo;
	if (gp_dataManager->getCpuInfo(cpuFullName, portInfo))
	{
		return int(portInfo.m_id);
	}

	// 配置还没加载完：退回下发时登记的映射（S01 建的 cpuId → 名字）
	return m_cpuFullNameById.key(cpuFullName, -1);
}

void SynchroDebugManagerUI::writeExceptionLog(const QString &cpuFullName, const ExceptionEntry &entry)
{
	// 03 §3.7 五元组：时间 / CPU 号 / 类别 / 片号-包号 / 处置结果
	/* 类别与处置文本由 ExceptionLog（纯 C++）以 const char 指针 / std::string 给出，
	   内容是源码里的中文字面量 —— 本工程没有 /utf-8，MSVC 会把字面量落到执行字符集（GBK），
	   所以这里必须 fromLocal8Bit。原来用 fromStdString（= fromUtf8）会把 GBK 当 UTF-8 解，
	   控制台出现 "�����·���ʱ" 这种乱码（2026-11-10 现场反馈）。 */
	const QString text = QString::fromLocal8Bit("[异常] %1 | CPU %2 | %3 | 片/包 %4 | %5")
		.arg(QDateTime::fromMSecsSinceEpoch(qint64(entry.timestampMs)).toString(QString::fromLatin1("HH:mm:ss")))
		.arg(entry.cpuId)
		.arg(QString::fromLocal8Bit(m_exceptionLog.typeName(entry.type).c_str()))
		.arg(entry.packetOrFrag)
		.arg(QString::fromLocal8Bit(entry.action.c_str()));

	// 打到该 CPU 所属 FCC 的控制台（logState=2 → 错误色）。这就是 03 §3.7 说的"平台日志"
	MulticastPortInfo portInfo;
	if (!gp_dataManager->getCpuInfo(cpuFullName, portInfo))
	{
		return;
	}

	LogUI *logUI = gp_dataManager->mp_LogUIMap[portInfo.m_fccName];
	if (logUI != nullptr)
	{
		logUI->appendLogText(text, portInfo.m_cpuName, 2);
	}
}

/* DcPickedSample → GVNameType。
   动态分析表、绘图界面、变量配置预勾选三处都要这份映射，抽出来只写一遍
   （以前写在 fillDynamicTableFromSamples 里，复制一份就多一处对不齐的风险）。 */
static QList<GVNameType> gvListFromDcSamples(const QList<DcPickedSample> &samples)
{
	QList<GVNameType> list;
	for (int i = 0; i < samples.size(); ++i)
	{
		const DcPickedSample &s = samples.at(i);

		GVNameType gv;
		gv.m_varName = s.varName;
		gv.m_varType = dcSampleTypeText(s.type);
		gv.m_cpuFullName = s.cpuFullName;
		gv.m_cpuBaseName = s.cpuFullName.right(4);		// FCC1CPU1 -> CPU1
		gv.m_elfVarProtocolInfo.m_varName = s.varName;
		gv.m_elfVarProtocolInfo.m_varType = gv.m_varType;
		gv.m_elfVarProtocolInfo.m_typeInt = int(s.type);
		gv.m_elfVarProtocolInfo.m_typeSize = int(s.width);
		gv.m_elfVarProtocolInfo.m_address = s.addr;
		list.append(gv);
	}
	return list;
}

/* 按"允许的变量键集"裁剪配置：只留下 samples 里命中的条目，其它字段原样保留。
   U47 追加：绘图界面的「变量配置」只能从动态分析已选变量里挑 ——
   没进动态分析的变量不会画、也拿不到回传值，列出来只会让人选到空曲线。 */
static QMap<int, DebugConfig> filterStoreBySampleKeys(const QMap<int, DebugConfig> &store,
													 const QMap<int, QString> &cpuNames,
													 const QSet<QString> &keys)
{
	QMap<int, DebugConfig> filtered;

	for (QMap<int, DebugConfig>::const_iterator it = store.constBegin(); it != store.constEnd(); ++it)
	{
		const int cpuId = it.key();
		const DebugConfig &src = it.value();
		const QString cpuFullName = cpuNames.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId));

		DebugConfig cfg = src;		// 其它字段（goMode/points 等）不影响选择框，原样带着
		cfg.samples.clear();

		for (size_t k = 0; k < src.samples.size(); ++k)
		{
			const SampleItem &s = src.samples[k];
			if (keys.contains(DcSamplePicker::preselectKey(cpuFullName, s.addr)))
			{
				cfg.samples.push_back(s);
			}
		}

		if (!cfg.samples.empty())
		{
			filtered.insert(cpuId, cfg);
		}
	}

	return filtered;
}

bool SynchroDebugManagerUI::pickPlotVariables(const QList<GVNameType> &preselect, QList<GVNameType> &out)
{
	out.clear();

	/* R1：回放期间变量配置来自该次录制快照，不依赖在线调试配置页 */
	if (m_replaying)
	{
		if (m_replayConfigStore.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
				QString::fromLocal8Bit("当前回放没有可选择的变量配置。"));
			return false;
		}
		const QSet<QString> allowedReplay = preselectedKeysFromGv(m_currentReadDataGvInfoList);
		if (allowedReplay.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
				QString::fromLocal8Bit(
					"动态分析还没有选择变量。\n"
					"只有动态分析里选中的变量才有回放数据，请先在那里点「选择变量」再配置绘图。"));
			return false;
		}
		const QMap<int, DebugConfig> storeReplay =
			filterStoreBySampleKeys(m_replayConfigStore, m_replayCpuNames, allowedReplay);
		if (storeReplay.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
				QString::fromLocal8Bit(
					"动态分析里的变量不在当前回放配置中。\n"
					"请回动态分析页重新点「选择变量」。"));
			return false;
		}
		DcSamplePicker pickerReplay(storeReplay, m_replayCpuNames, false, this);
		pickerReplay.setDialogTitle(QString::fromLocal8Bit("离线回放 - 变量配置"));
		pickerReplay.setHideGotoConfig(true);
		pickerReplay.setPreselectedKeys(preselectedKeysFromGv(preselect));
		if (pickerReplay.exec() != QDialog::Accepted)
		{
			return false;
		}
		if (pickerReplay.gotoConfigRequested())
		{
			return false;
		}
		out = gvListFromDcSamples(pickerReplay.selectedSamples());
		return true;
	}

	if (mp_debugConfigUI == nullptr)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
			QString::fromLocal8Bit("调试配置页尚未初始化，无法读取采集参数。"));
		return false;
	}

	/* U47 追加：候选集必须收敛到"动态分析里已选的变量"。
	   只有这些变量在动态分析表里有行、也才有回传值可画；
	   从全量采集清单里挑出来的变量画不出曲线，属于假选择。 */
	const QSet<QString> allowed = preselectedKeysFromGv(m_currentReadDataGvInfoList);
	if (allowed.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
			QString::fromLocal8Bit(
				"动态分析还没有选择变量。\n"
				"只有动态分析里选中的变量才有回传数据，请先在那里点「选择变量」再配置绘图。"));
		return false;
	}

	const QMap<int, QString> cpuNames = mp_debugConfigUI->cpuNames();
	const QMap<int, DebugConfig> store =
		filterStoreBySampleKeys(mp_debugConfigUI->configStore(), cpuNames, allowed);
	if (store.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("变量配置"),
			QString::fromLocal8Bit(
				"动态分析里的变量已不在采集配置中（配置被改过？）。\n"
				"请回动态分析页重新点「选择变量」。"));
		return false;
	}

	/* showPlotConfig=false：变量配置入口不画"绘图配置"区，
	   行列/模式用绘图界面当前值，确定后只改绘图，不碰动态分析表 */
	DcSamplePicker picker(store, cpuNames, false, this);

	picker.setPreselectedKeys(preselectedKeysFromGv(preselect));

	if (picker.exec() != QDialog::Accepted)
	{
		return false;
	}
	if (picker.gotoConfigRequested())
	{
		emit signalGotoDebugConfigPage();
		return false;
	}

	out = gvListFromDcSamples(picker.selectedSamples());
	return true;
}

void SynchroDebugManagerUI::fillDynamicTableFromSamples(const QList<DcPickedSample> &samples)
{
	// 00c Step 6：把采集清单里选中的变量填进动态分析表，并重建绘图用的 GVNameType 列表。
	// U47：表头去掉了「绘图选择」列，现在是 FCC-CPU / 变量名 / 类型 / 地址 / 值（5 列）。
	ui.dynamicAnalysisTableWidget->setRowCount(0);
	m_currentReadDataGvInfoList = gvListFromDcSamples(samples);

	for (int i = 0; i < samples.size(); ++i)
	{
		const DcPickedSample &s = samples.at(i);
		const GVNameType &gv = m_currentReadDataGvInfoList.at(i);

		const int row = ui.dynamicAnalysisTableWidget->rowCount();
		ui.dynamicAnalysisTableWidget->insertRow(row);
		int col = 0;

		QTableWidgetItem *cpuItem = new QTableWidgetItem(s.cpuFullName);
		cpuItem->setFlags(cpuItem->flags() & (~Qt::ItemIsEditable));
		ui.dynamicAnalysisTableWidget->setItem(row, col++, cpuItem);

		QTableWidgetItem *nameItem = new QTableWidgetItem(s.varName);
		nameItem->setFlags(nameItem->flags() & (~Qt::ItemIsEditable));
		ui.dynamicAnalysisTableWidget->setItem(row, col++, nameItem);

		QTableWidgetItem *typeItem = new QTableWidgetItem(gv.m_varType);
		typeItem->setFlags(typeItem->flags() & (~Qt::ItemIsEditable));
		ui.dynamicAnalysisTableWidget->setItem(row, col++, typeItem);

		QTableWidgetItem *addrItem = new QTableWidgetItem(
			QString::fromLatin1("0x%1").arg(s.addr, 8, 16, QChar('0')));
		addrItem->setFlags(addrItem->flags() & (~Qt::ItemIsEditable));
		ui.dynamicAnalysisTableWidget->setItem(row, col++, addrItem);

		QTableWidgetItem *valueItem = new QTableWidgetItem(QString());
		ui.dynamicAnalysisTableWidget->setItem(row, col++, valueItem);
	}
}

/* D3/D4/R6-3：从记录目录（record.json + 各台 <cpu>.bin）导出 CSV 到 outDir。
   R6-3：优先依据 record.json.varDefs（及 config_snapshot）按真实变量类型解码工程值：
     表头 varName,pktSeq,type,value,rawHex
     f32/f64 输出浮点（f64 合并相邻两槽），有符号/无符号/布尔按类型输出十进制，rawHex 保留原始位模式；
     无类型信息的 v1 旧录盘按 u32 输出并保留 rawHex。 */
static QString csvDoubleText(double v, quint8 type)
{
	if (type == (quint8)SIT_TYPE_F64)
	{
		return QString::number(v, 'g', 15);
	}
	if (type == (quint8)SIT_TYPE_F32)
	{
		return QString::number(v, 'g', 9);
	}
	if (type == (quint8)SIT_TYPE_U8 || type == (quint8)SIT_TYPE_U16 || type == (quint8)SIT_TYPE_U32)
	{
		return QString::number((qulonglong)v);
	}
	if (type == (quint8)SIT_TYPE_I8 || type == (quint8)SIT_TYPE_I16 || type == (quint8)SIT_TYPE_I32)
	{
		return QString::number((qlonglong)v);
	}
	if (type == (quint8)SIT_TYPE_BOOL)
	{
		return (v != 0.0) ? QString::fromLatin1("1") : QString::fromLatin1("0");
	}
	return QString::number(v, 'g', 15);
}

static bool exportRecordingCsvFromDir(const QString &recordDir, const QString &outDir,
	int &written, int &totalEntries, int &overwritten, QStringList &failed)
{
	written = 0;
	totalEntries = 0;
	overwritten = 0;
	failed.clear();

	if (recordDir.isEmpty() || outDir.isEmpty())
	{
		failed << QString::fromLocal8Bit("参数为空（记录目录或输出目录）");
		return false;
	}
	if (!QDir().mkpath(outDir))
	{
		failed << QString::fromLocal8Bit("输出目录创建失败：%1").arg(outDir);
		return false;
	}

	QFile jf(QString::fromLatin1("%1/record.json").arg(recordDir));
	if (!jf.open(QIODevice::ReadOnly))
	{
		failed << QString::fromLocal8Bit("record.json（缺失或无法读取）");
		return false;
	}
	const QByteArray jsonRaw = jf.readAll();
	jf.close();

	QJsonParseError perr;
	const QJsonDocument doc = QJsonDocument::fromJson(jsonRaw, &perr);
	if (perr.error != QJsonParseError::NoError || !doc.isObject())
	{
		failed << QString::fromLocal8Bit("record.json（解析失败）");
		return false;
	}
	const QJsonArray cpus = doc.object().value(QString::fromLatin1("cpus")).toArray();
	if (cpus.isEmpty())
	{
		failed << QString::fromLocal8Bit("record.json（未列出 CPU）");
		return false;
	}

	for (int i = 0; i < cpus.size(); ++i)
	{
		const QJsonObject co = cpus.at(i).toObject();
		const QString cpuName = co.value(QString::fromLatin1("cpu")).toString();
		if (cpuName.isEmpty())
		{
			failed << QString::fromLocal8Bit("record.json 中存在缺少 cpu 名称的条目");
			continue;
		}
		QString binName = co.value(QString::fromLatin1("bin")).toString();
		if (binName.isEmpty())
		{
			binName = QString::fromLatin1("%1.bin").arg(cpuName);
		}

		QFile bf(QString::fromLatin1("%1/%2").arg(recordDir, binName));
		if (!bf.open(QIODevice::ReadOnly))
		{
			failed << QString::fromLocal8Bit("%1（bin 文件缺失或无法读取）").arg(cpuName);
			continue;
		}
		const QByteArray raw = bf.readAll();
		bf.close();

		DebugRecorder rec;
		if (!rec.fromBinary(reinterpret_cast<const uint8_t *>(raw.constData()), size_t(raw.size())))
		{
			failed << QString::fromLocal8Bit("%1（bin 格式错误或文件损坏）").arg(cpuName);
			continue;
		}

		/* 变量名映射（兼容旧 v1） */
		QMap<quint16, QString> varsBySlot;
		const QJsonObject varsObj = co.value(QString::fromLatin1("vars")).toObject();
		for (QJsonObject::const_iterator it = varsObj.constBegin(); it != varsObj.constEnd(); ++it)
		{
			bool ok = false;
			const uint slot = it.key().toUInt(&ok);
			if (ok && slot <= 0xFFFFu)
			{
				varsBySlot.insert(quint16(slot), it.value().toString());
			}
		}

		/* 类型定义：record.json.varDefs 优先 */
		QMap<quint16, DeployedVarDef> defBySlot;
		const QJsonArray defsArr = co.value(QString::fromLatin1("varDefs")).toArray();
		for (int d = 0; d < defsArr.size(); ++d)
		{
			const QJsonObject o = defsArr.at(d).toObject();
			DeployedVarDef def;
			def.slot = quint16(o.value(QString::fromLatin1("slot")).toInt(0));
			def.varName = o.value(QString::fromLatin1("varName")).toString().toStdString();
			def.type = quint8(o.value(QString::fromLatin1("type")).toInt((int)SIT_TYPE_U32));
			def.width = quint8(o.value(QString::fromLatin1("width")).toInt(4));
			if (def.width == 0)
			{
				def.width = (def.type == (quint8)SIT_TYPE_F64) ? 8 : 4;
			}
			defBySlot.insert(def.slot, def);
		}

		/* 无 varDefs：尝试 config_snapshot XML 补全类型，再退化为 vars + u32/4B */
		if (defBySlot.isEmpty())
		{
			QMap<QString, DeployedVarDef> snapDefs;
			QString cfgRel = co.value(QString::fromLatin1("configFile")).toString();
			if (cfgRel.isEmpty())
			{
				const int cpuId = co.contains(QString::fromLatin1("cpuId"))
					? co.value(QString::fromLatin1("cpuId")).toInt(-1) : -1;
				if (cpuId >= 0)
				{
					cfgRel = QString::fromLatin1("config_snapshot/DebugConfig-%1.xml").arg(cpuId);
				}
			}
			QFile cf(QDir(recordDir).filePath(cfgRel));
			if (!cfgRel.isEmpty() && cf.open(QIODevice::ReadOnly))
			{
				DebugConfigDocument sdoc;
				std::vector<DcError> errs;
				if (debugConfigFromXml(QString::fromUtf8(cf.readAll()).toStdString(), sdoc, errs))
				{
					/* varName → slot 反查（vars 里已有真实槽位） */
					QMap<QString, quint16> slotByName;
					for (QMap<quint16, QString>::const_iterator vit = varsBySlot.constBegin();
						 vit != varsBySlot.constEnd(); ++vit)
					{
						slotByName.insert(vit.value(), vit.key());
					}
					for (size_t k = 0; k < sdoc.cfg.samples.size(); ++k)
					{
						const SampleItem &sample = sdoc.cfg.samples[k];
						const QString name = QString::fromUtf8(sample.varName.c_str());
						if (name.isEmpty())
						{
							continue;
						}
						DeployedVarDef def;
						def.slot = slotByName.contains(name) ? slotByName.value(name) : sample.slot;
						def.varName = sample.varName;
						def.type = sample.type;
						def.width = sample.width;
						def.addr = sample.addr;
						def.ppId = sample.ppId;
						if (def.width == 0)
						{
							def.width = (def.type == (uint8_t)SIT_TYPE_F64) ? 8 : 4;
						}
						snapDefs.insert(name, def);
					}
				}
				cf.close();
			}
			for (QMap<quint16, QString>::const_iterator vit = varsBySlot.constBegin();
				 vit != varsBySlot.constEnd(); ++vit)
			{
				DeployedVarDef def;
				if (snapDefs.contains(vit.value()))
				{
					def = snapDefs.value(vit.value());
					def.slot = vit.key();
				}
				else
				{
					def.slot = vit.key();
					def.varName = vit.value().toStdString();
					def.type = (quint8)SIT_TYPE_U32;
					def.width = 4;
					def.addr = quint32(vit.key());
					def.ppId = 0;
				}
				defBySlot.insert(def.slot, def);
			}
		}

		/* 生成 CSV：按相邻 pktSeq 变化成帧（保留原始顺序，支持 16 位回绕） */
		QString csv = QString::fromLatin1("varName,pktSeq,type,value,rawHex\n");
		const std::vector<RecordEntry> &entries = rec.entries();
		size_t idx = 0;
		while (idx < entries.size())
		{
			const uint16_t pktSeq = entries[idx].pktSeq;
			QMap<quint16, uint32_t> slotMap;
			while (idx < entries.size() && entries[idx].pktSeq == pktSeq)
			{
				slotMap.insert(entries[idx].slot, entries[idx].value);
				++idx;
			}

			if (defBySlot.isEmpty())
			{
				/* 无任何变量定义：逐槽按 u32 输出 */
				for (QMap<quint16, uint32_t>::const_iterator sit = slotMap.constBegin();
					 sit != slotMap.constEnd(); ++sit)
				{
					const QString varName = varsBySlot.value(sit.key(), QString::fromLatin1("?"));
					csv += QString::fromLatin1("%1,%2,%3,%4,0x%5\n")
						.arg(varName)
						.arg(int(pktSeq))
						.arg(QString::fromLatin1("u32"))
						.arg(QString::number((qulonglong)sit.value()))
						.arg(sit.value(), 8, 16, QChar('0'));
				}
				continue;
			}

			for (QMap<quint16, DeployedVarDef>::const_iterator dit = defBySlot.constBegin();
				 dit != defBySlot.constEnd(); ++dit)
			{
				const DeployedVarDef &def = dit.value();
				if (!slotMap.contains(def.slot))
				{
					continue;
				}
				const int need = (def.type == (quint8)SIT_TYPE_F64 || def.width >= 8) ? 2 : 1;
				uint32_t words[2] = { slotMap.value(def.slot, 0), 0 };
				if (need == 2)
				{
					if (!slotMap.contains(quint16(def.slot + 1)))
					{
						continue;	// f64 缺低半槽：跳过该行，避免输出半截值
					}
					words[1] = slotMap.value(quint16(def.slot + 1), 0);
				}
				double value = 0.0;
				const bool decoded = DebugConfigCodec::multiSlotValueToDouble(words, need, def.type, value);
				QString typeName = dcSampleTypeText(def.type);
				QString valueText;
				QString rawHex;
				if (decoded)
				{
					valueText = csvDoubleText(value, def.type);
				}
				else
				{
					/* 数组/结构体或未支持类型：保留 rawHex 可读形式，type 原样标注 */
					valueText = QString::fromLatin1("0x%1").arg(words[0], 8, 16, QChar('0'));
				}
				if (need == 2)
				{
					const quint64 bits64 = (quint64(words[0]) << 32) | quint64(words[1]);
					rawHex = QString::fromLatin1("0x%1").arg(bits64, 16, 16, QChar('0'));
				}
				else
				{
					rawHex = QString::fromLatin1("0x%1").arg(words[0], 8, 16, QChar('0'));
				}
				QString varName = QString::fromStdString(def.varName);
				if (varName.isEmpty())
				{
					varName = varsBySlot.value(def.slot, QString::fromLatin1("?"));
				}
				csv += QString::fromLatin1("%1,%2,%3,%4,%5\n")
					.arg(varName).arg(int(pktSeq)).arg(typeName).arg(valueText).arg(rawHex);
			}
		}

		const QString outPath = QString::fromLatin1("%1/%2.csv").arg(outDir, cpuName);
		const bool existed = QFile::exists(outPath);
		QFile out(outPath);
		if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			failed << QString::fromLocal8Bit("%1（CSV 写入失败）").arg(cpuName);
			continue;
		}
		QByteArray bytes = csv.toUtf8();
		out.write(bytes.constData(), bytes.size());
		out.close();

		++written;
		totalEntries += int(rec.count());
		if (existed)
		{
			++overwritten;
		}
	}
	return failed.isEmpty();
}

/* D1：记录状态（未记录 / ● 记录中 / 已停止）—— 状态仅用于按钮联动（主窗口按状态启用/禁用开始/停止）。
   这里只维护状态并发出信号，保证按钮联动与记录流程同源。 */
void SynchroDebugManagerUI::setRecordState(RecordState state)
{
	if (m_recordState == state)
	{
		return;
	}
	m_recordState = state;
	emit signalRecordStateChanged(int(m_recordState));
}

/* ==================== S09：数据记录（存盘） ====================
 * 03 §3.5：主格式二进制（pktSeq + slot + 原始 4 字节）、交换格式 CSV、元数据 .meta.json。
 *
 * 为什么一台一份文件：DebugRecorder::RecordEntry 只有 (pktSeq, slot, value)，**没有 cpuId**。
 * 六台混进一个文件，slot 号会重复，回放时无法区分是哪台。所以落盘成
 *   <configs>/record/<yyyyMMdd-HHmmss>/
 *       FCC1CPU1.bin  FCC2CPU1.bin  ...   （每台 8 B/条，无精度损失）
 *       FCC1CPU1.csv  ...                 （导出时才生成）
 *       record.json                        （集合级：时间/版本/每台的 seq、条目数、变量表）
 * 不改既有 8 B 格式，U19 的 fromBinary / equals 原样可用。
 */

CPURunControlManager *SynchroDebugManagerUI::cpuManagerById(int cpuId) const
{
	const QString name = m_cpuFullNameById.value(cpuId);
	if (name.isEmpty())
	{
		return nullptr;
	}
	return m_CPURunControlManagerMap.value(name, nullptr);
}

void SynchroDebugManagerUI::slotRecordSample(int cpuId, quint32 dirtyCount)
{
	Q_UNUSED(dirtyCount);

	/* R4 兜底路径：仅对从未收到过 0x14 状态帧的旧设备，才用有效匹配帧增量触发。
	   已支持 0x14 的设备完全由 32 位 configSeq + bootSeq 判定；
	   TxFrame 配置序号仅校验 LSB 1 bit，连续两次下发 seq 同奇偶时重启前必然撞车抢跑。 */
	if (m_autoRecordArmed && m_autoRecordTargetSeqs.contains(cpuId) && !m_dbgTrack.value(cpuId).seen)
	{
		CPURunControlManager *mgr = cpuManagerById(cpuId);
		if (mgr != nullptr)
		{
			quint32 tf = 0, gp = 0;
			if (mgr->txPacketStats(tf, gp))
			{
				const quint32 mis = mgr->txConfigMismatchCount();
				const quint32 valid = (tf >= mis) ? (tf - mis) : 0;
				if (valid > m_autoRecordBaselineValidFrames.value(cpuId, 0))
				{
					tryFireAutoRecord(m_cpuFullNameById.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId)));
				}
			}
		}
	}

	if (!m_recording)
	{
		return;
	}

	const QMap<int, QVector<quint16>>::const_iterator sit = m_recordSlotsByCpu.constFind(cpuId);
	if (sit == m_recordSlotsByCpu.constEnd())
	{
		return;
	}

	CPURunControlManager *mgr = cpuManagerById(cpuId);
	if (mgr == nullptr)
	{
		return;
	}

	const DebugDataBus *bus = mgr->dataBus();
	if (bus == nullptr || !bus->hasData((uint8_t)cpuId))
	{
		return;
	}

	DebugRecorder &rec = m_recorders[cpuId];
	const quint16 pktSeq = mgr->lastPktSeq();
	const QVector<quint16> &slotList = sit.value();

	for (int i = 0; i < slotList.size(); ++i)
	{
		const quint16 slot = slotList.at(i);
		/* 缺口不插值（03 §3.4.2 硬规则 3）：本拍没收到就整条不记，
		   回放时表现为"该拍少一条"，而不是伪造一个 0。 */
		if (!bus->isSlotValid((uint8_t)cpuId, slot))
		{
			continue;
		}
		rec.append(pktSeq, slot, bus->readSlot((uint8_t)cpuId, slot));
	}
}

void SynchroDebugManagerUI::startRecording(bool silent)
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("开始记录")))
	{
		return;
	}

	if (m_recording)
	{
		if (!silent)
		{
			QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
				QString::fromLocal8Bit("已在记录中，请先停止记录。"));
		}
		return;
	}

	if (m_replaying)
	{
		if (silent)
		{
			Log::warn(QString::fromLocal8Bit("[记录] 开始记录被拦截：正在回放"));
			appendFccLog(QString(), QString::fromLocal8Bit("[记录] 开始记录已跳过：当前正在回放"), 1,
				QString::fromLocal8Bit("数据记录"));
		}
		else
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
				QString::fromLocal8Bit("正在回放，请先停止回放再开始记录。"));
		}
		return;
	}

	if (m_recordSlotsByCpu.isEmpty())
	{
		if (silent)
		{
			Log::warn(QString::fromLocal8Bit("[记录] 开始记录被拦截：尚未下发过配置，无可记录槽位"));
		}
		else
		{
			QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
				QString::fromLocal8Bit(
					"还没有下发过配置，不知道要记录哪些槽位。\n\n"
					"请先「配置下发」，设备下电重上电后再开始记录。"));
		}
		return;
	}

	/* 03 §3.4.2 硬规则 4：设备还在跑旧配置时禁止存盘。
	   修复：原实现看累计 txConfigMismatchCount() > 0，该计数从进程启动起只增不减
	   （重新下发/设备重启生效后都不清零），一旦收到过旧配置帧就会永久拦截记录。
	   现在：① 收到过 0x14 的 CPU，以 0x14 上报的当前生效 configSeq == 本次下发 seq 为准；
	        ② 未收到 0x14 的 CPU，退回"最近一帧合法回传的序号 LSB 是否匹配"（非粘滞）；
	        ③ 未收到任何回传帧时按原口径不拦截。 */
	QStringList stale;
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		const int checkCpuId = it.key();
		const quint32 wantSeq = m_configSeqByCpu.value(checkCpuId, 0u);
		const DbgStatusTrack track = m_dbgTrack.value(checkCpuId);
		bool effective = false;
		if (track.seen)
		{
			/* 0x14 已上报过：设备当前生效配置序号必须等于本次下发 seq */
			effective = (wantSeq != 0u && track.configSeq == wantSeq);
		}
		else
		{
			CPURunControlManager *mgr = cpuManagerById(checkCpuId);
			quint32 totalFrames = 0;
			quint32 gapPackets = 0;
			const bool hasFrames = (mgr != nullptr && mgr->txPacketStats(totalFrames, gapPackets)
				&& totalFrames > 0u);
			effective = !hasFrames || (mgr != nullptr && mgr->txLastFrameConfigMatched());
		}
		if (!effective)
		{
			stale << m_cpuFullNameById.value(checkCpuId, QString::number(checkCpuId));
		}
	}
	if (!stale.isEmpty())
	{
		const QString warnMsg = QString::fromLocal8Bit(
			"设备配置未生效（配置序号不一致）：%1\n\n"
			"此时回传数据里的槽位含义还是旧配置，记录下来的数据不可用。\n"
			"请先下电重新上电，待目标机配置生效后再记录。").arg(stale.join(QString::fromLatin1(",")));
		if (silent)
		{
			Log::warn(QString::fromLocal8Bit("[记录] 自动开始记录跳过：配置尚未全部生效（%1）")
				.arg(stale.join(QString::fromLatin1(","))));
			appendFccLog(QString(),
				QString::fromLocal8Bit("[记录] 自动记录未触发：设备配置尚未全部生效（%1）")
					.arg(stale.join(QString::fromLatin1(","))),
				1, QString::fromLocal8Bit("数据记录"));
		}
		else
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"), warnMsg);
		}
		return;
	}

	const QString base = recordSettingRootDir();	// D3：记录根目录取自设置（默认 <configs>/record）
	const QString stamp = QDateTime::currentDateTime().toString(QString::fromLatin1("yyyyMMdd-HHmmss"));
	const QString dir = QString::fromLatin1("%1/%2").arg(base, stamp);

	if (!QDir().mkpath(dir))
	{
		if (silent)
		{
			Log::warn(QString::fromLocal8Bit("[记录] 创建记录目录失败：%1").arg(dir));
			appendFccLog(QString(), QString::fromLocal8Bit("[记录] 创建记录目录失败：%1").arg(dir),
				2, QString::fromLocal8Bit("数据记录"));
		}
		else
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
				QString::fromLocal8Bit("创建记录目录失败：\n%1\n\n请检查记录根目录是否存在、是否有写权限或磁盘空间是否充足。").arg(dir));
		}
		return;
	}

	/* D2：写权限探测 —— 只读目录 mkpath 可能成功但实际写不进去 */
	{
		const QString probePath = QString::fromLatin1("%1/.write_test").arg(dir);
		QFile probe(probePath);
		if (!probe.open(QIODevice::WriteOnly))
		{
			QDir().rmdir(dir);
			if (silent)
			{
				Log::warn(QString::fromLocal8Bit("[记录] 记录目录不可写：%1").arg(dir));
				appendFccLog(QString(), QString::fromLocal8Bit("[记录] 记录目录不可写：%1").arg(dir),
					2, QString::fromLocal8Bit("数据记录"));
			}
			else
			{
				QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
					QString::fromLocal8Bit("记录目录不可写（写权限不足）：\n%1\n\n请检查目录权限或更换记录根目录。").arg(dir));
			}
			return;
		}
		probe.close();
		QFile::remove(probePath);
	}

	m_recorders.clear();
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		m_recorders.insert(it.key(), DebugRecorder());
	}

	m_recordDir = dir;
	m_recordTimeText = QDateTime::currentDateTime().toString(Qt::ISODate);
	m_recordStartTimeText = QDateTime::currentDateTime().toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
	m_recording = true;
	m_autoRecordArmed = false;	// R4：手工/自动开始均清除预约，防止重复触发
	m_autoRecordTargetSeqs.clear();
	m_autoRecordBaselineValidFrames.clear();
	setRecordState(RecordActive);	// D1：开始成功 → ● 记录中

	appendFccLog(QString(), silent
		? QString::fromLocal8Bit("[记录] 目标机配置已生效，已自动开始记录 → %1").arg(dir)
		: QString::fromLocal8Bit("[记录] 开始记录 → %1").arg(dir), 0,
		QString::fromLocal8Bit("数据记录"));

	/* D2/R4：自动记录触发时静默开始（不弹成功模态框） */
	if (!silent)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("开始记录成功。\n\n输出目录：\n%1").arg(dir));
	}
}

void SynchroDebugManagerUI::stopRecording()
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("停止记录")))
	{
		return;
	}

	if (!m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("当前未在记录。"));
		return;
	}

	stopRecordingInternal();
}

void SynchroDebugManagerUI::tryFireAutoRecord(const QString &cpuFullName)
{
	if (!m_autoRecordArmed)
	{
		return;
	}

	/* 等待本轮所有目标 CPU 完成下发应答（0=待发 / 1=分片中 未结束前不提前清预约） */
	for (QMap<QString, DownloadAgg>::const_iterator ait = m_downloadAgg.constBegin();
		 ait != m_downloadAgg.constEnd(); ++ait)
	{
		if (ait.value().state < 2)
		{
			return;
		}
	}

	/* 与 startRecording() 同一生效判据：全部待记录 CPU 都已生效才触发；
	   多台 0x14 状态帧相差几毫秒陆续到达时，未齐前保持 m_autoRecordArmed=true 继续等待。 */
	if (m_recordSlotsByCpu.isEmpty())
	{
		return;
	}
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		const int checkCpuId = it.key();
		const quint32 wantSeq = m_configSeqByCpu.value(checkCpuId, 0u);
		const DbgStatusTrack track = m_dbgTrack.value(checkCpuId);
		bool effective = false;
		if (track.seen)
		{
			effective = (wantSeq != 0u && track.configSeq == wantSeq);
		}
		else
		{
			CPURunControlManager *mgr = cpuManagerById(checkCpuId);
			quint32 totalFrames = 0;
			quint32 gapPackets = 0;
			const bool hasFrames = (mgr != nullptr && mgr->txPacketStats(totalFrames, gapPackets)
				&& totalFrames > 0u);
			effective = !hasFrames || (mgr != nullptr && mgr->txLastFrameConfigMatched());
		}
		if (!effective)
		{
			return;	// 仍有台尚未重上电生效：保留预约，等其余台状态到达
		}
	}

	m_autoRecordArmed = false;
	m_autoRecordTargetSeqs.clear();
	m_autoRecordBaselineValidFrames.clear();

	if (m_replaying)
	{
		const QString warnText = QString::fromLocal8Bit("[记录] 自动记录已放弃：当前正在回放（触发 CPU：%1）").arg(cpuFullName);
		Log::warn(warnText);
		appendFccLog(QString(), warnText, 1, QString::fromLocal8Bit("数据记录"));
		return;
	}
	if (m_recording)
	{
		return;
	}
	startRecording(true);
}

void SynchroDebugManagerUI::stopRecordingInternal()
{
	m_recording = false;

	if (m_recordDir.isEmpty())
	{
		setRecordState(RecordStopped);	// D1：停止完成（即使无目录可写）
		QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("停止记录完成，但记录目录为空，本次未写入任何文件。"));
		return;
	}

	QJsonArray cpuArray;
	int totalEntries = 0;
	QStringList verifyFailed;
	QStringList perCpuCounts;

	/* R1：本次记录的配置快照目录 */
	const QString snapshotRelDir = QString::fromLatin1("config_snapshot");
	const QString snapshotDir = QDir(m_recordDir).filePath(snapshotRelDir);
	QDir().mkpath(snapshotDir);

	for (QMap<int, DebugRecorder>::const_iterator it = m_recorders.constBegin();
		 it != m_recorders.constEnd(); ++it)
	{
		const int cpuId = it.key();
		const DebugRecorder &rec = it.value();
		const QString cpuName = m_cpuFullNameById.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId));
		const QString binPath = QString::fromLatin1("%1/%2.bin").arg(m_recordDir, cpuName);

		/* D2：汇总口径 —— 每台条数 / 总条数（即使写文件失败也如实统计已记录条数） */
		const int recCount = int(rec.count());
		perCpuCounts << QString::fromLocal8Bit("%1：%2 条").arg(cpuName).arg(recCount);
		totalEntries += recCount;

		// 1) 二进制主格式
		const std::vector<uint8_t> blob = rec.toBinary();
		QFile binFile(binPath);
		if (!binFile.open(QIODevice::WriteOnly))
		{
			verifyFailed << QString::fromLocal8Bit("%1（写文件失败）").arg(cpuName);
			continue;
		}
		if (!blob.empty())
		{
			binFile.write(reinterpret_cast<const char *>(blob.data()), qint64(blob.size()));
		}
		binFile.close();

		// 2) 自检：写出去再读回来逐点比较（03 §3.5 的判据就是这条）
		if (rec.count() > 0)
		{
			QFile reloadFile(binPath);
			if (!reloadFile.open(QIODevice::ReadOnly))
			{
				verifyFailed << QString::fromLocal8Bit("%1（读回失败）").arg(cpuName);
			}
			else
			{
				const QByteArray raw = reloadFile.readAll();
				reloadFile.close();

				DebugRecorder reloaded;
				const bool ok = reloaded.fromBinary(reinterpret_cast<const uint8_t *>(raw.constData()),
													size_t(raw.size()))
					&& reloaded.equals(rec);
				if (!ok)
				{
					verifyFailed << QString::fromLocal8Bit("%1（逐点比较不一致）").arg(cpuName);
				}
			}
		}

		// 3) record.json 里的一台
		QJsonObject c;
		c.insert(QString::fromLatin1("cpu"), cpuName);
		c.insert(QString::fromLatin1("cpuId"), cpuId);
		c.insert(QString::fromLatin1("configSeq"), double(m_configSeqByCpu.value(cpuId, 0)));
		c.insert(QString::fromLatin1("bin"), QString::fromLatin1("%1.bin").arg(cpuName));
		c.insert(QString::fromLatin1("entries"), double(rec.count()));

		QJsonObject vars;
		const QHash<quint16, QString> slotVar = m_slotVarNameByCpu.value(cpuId);
		for (QHash<quint16, QString>::const_iterator vit = slotVar.constBegin();
			 vit != slotVar.constEnd(); ++vit)
		{
			vars.insert(QString::number(uint(vit.key())), vit.value());
		}
		c.insert(QString::fromLatin1("vars"), vars);

		/* R1：配置快照 XML + varDefs（槽位/变量名/类型/位宽/地址/程序点） */
		if (m_deployedConfigs.contains(cpuId))
		{
			DebugConfigDocument snapDoc;
			snapDoc.cfg = m_deployedConfigs.value(cpuId);
			snapDoc.cfg.cpuId = uint8_t(cpuId);
			if (mp_debugConfigUI != nullptr)
			{
				std::vector<DcError> deriveErrs;
				dcApplyDerivedPoints(snapDoc.cfg, mp_debugConfigUI->platformProfile(), deriveErrs);
			}
			const QString cfgRel = QString::fromLatin1("%1/DebugConfig-%2.xml").arg(snapshotRelDir).arg(cpuId);
			QFile cfgFile(QDir(m_recordDir).filePath(cfgRel));
			if (cfgFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
			{
				const std::string xml = debugConfigToXml(snapDoc);
				cfgFile.write(xml.data(), qint64(xml.size()));
				cfgFile.close();
				c.insert(QString::fromLatin1("configFile"), cfgRel);
			}
		}

		QJsonArray varDefsArr;
		const QVector<DeployedVarDef> defs = m_deployedVarDefs.value(cpuId);
		for (int d = 0; d < defs.size(); ++d)
		{
			const DeployedVarDef &def = defs.at(d);
			QJsonObject dobj;
			dobj.insert(QString::fromLatin1("slot"), int(def.slot));
			dobj.insert(QString::fromLatin1("varName"), QString::fromStdString(def.varName));
			dobj.insert(QString::fromLatin1("type"), int(def.type));
			dobj.insert(QString::fromLatin1("typeName"), dcSampleTypeText(def.type));
			dobj.insert(QString::fromLatin1("width"), int(def.width));
			dobj.insert(QString::fromLatin1("addr"), QString::fromLatin1("0x%1").arg(def.addr, 8, 16, QChar('0')));
			dobj.insert(QString::fromLatin1("ppId"), int(def.ppId));
			varDefsArr.append(dobj);
		}
		c.insert(QString::fromLatin1("varDefs"), varDefsArr);

		cpuArray.append(c);
	}

	const QString stopTimeText = QDateTime::currentDateTime().toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
	const QString startTimeText = m_recordStartTimeText.isEmpty() ? m_recordTimeText : m_recordStartTimeText;
	QJsonObject root;
	root.insert(QString::fromLatin1("formatVersion"), 2);
	root.insert(QString::fromLatin1("recordTime"), stopTimeText);
	root.insert(QString::fromLatin1("recordStartTime"), startTimeText);
	root.insert(QString::fromLatin1("recordStopTime"), stopTimeText);
	root.insert(QString::fromLatin1("cycleUs"), double(m_deployedCycleUs > 0u ? m_deployedCycleUs : 10000u));
	root.insert(QString::fromLatin1("configSnapshotDir"), snapshotRelDir);
	root.insert(QString::fromLatin1("software"), QString::fromLocal8Bit("综合监控设备软件V1.0"));
	root.insert(QString::fromLatin1("totalEntries"), totalEntries);
	root.insert(QString::fromLatin1("cpus"), cpuArray);

	QFile jsonFile(QString::fromLatin1("%1/record.json").arg(m_recordDir));
	if (jsonFile.open(QIODevice::WriteOnly))
	{
		jsonFile.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
		jsonFile.close();
	}

	/* D3：停止后自动导出 CSV（设置项，默认关闭；在当前记录目录生成各台 <CPU>.csv） */
	QString autoExportText;
	if (recordSettingAutoExportCsv())
	{
		int csvWritten = 0;
		int csvTotal = 0;
		int csvOverwritten = 0;
		QStringList csvFailed;
		exportRecordingCsvFromDir(m_recordDir, m_recordDir,
			csvWritten, csvTotal, csvOverwritten, csvFailed);
		autoExportText = QString::fromLocal8Bit("已按设置自动导出 CSV：%1 个文件（共 %2 条）")
			.arg(csvWritten).arg(csvTotal);
		if (!csvFailed.isEmpty())
		{
			autoExportText += QString::fromLocal8Bit("；失败：%1")
				.arg(csvFailed.join(QString::fromLocal8Bit("、")));
		}
		appendFccLog(QString(), QString::fromLocal8Bit("[记录] 自动导出 CSV %1 个 → %2")
			.arg(csvWritten).arg(m_recordDir), csvFailed.isEmpty() ? 0 : 2,
			QString::fromLocal8Bit("数据记录"));
	}

	QString msg = QString::fromLocal8Bit("[记录] 结束：共 %1 条，目录 %2")
		.arg(totalEntries).arg(m_recordDir);
	if (!verifyFailed.isEmpty())
	{
		msg += QString::fromLocal8Bit("；自检未通过：%1").arg(verifyFailed.join(QString::fromLatin1(",")));
	}
	appendFccLog(QString(), msg, verifyFailed.isEmpty() ? 0 : 2,
		QString::fromLocal8Bit("数据记录"));

	/* D1：停止完成（含写文件/自检失败）→ 已停止 */
	setRecordState(RecordStopped);

	/* D2：停止汇总弹窗 —— 目录、各台条数/总条数、自检结果与失败台原因 */
	QString summary = QString::fromLocal8Bit("停止记录完成。\n\n输出目录：\n%1\n\n各台条数：\n%2\n\n总条数：%3\n\n自检结果：%4")
		.arg(m_recordDir)
		.arg(perCpuCounts.join(QString::fromLatin1("\n")))
		.arg(totalEntries)
		.arg(verifyFailed.isEmpty() ? QString::fromLocal8Bit("通过")
									: QString::fromLocal8Bit("未通过"));
	if (!autoExportText.isEmpty())
	{
		summary += QString::fromLocal8Bit("\n\n%1").arg(autoExportText);
	}
	if (!verifyFailed.isEmpty())
	{
		summary += QString::fromLocal8Bit("\n\n失败台与原因：\n%1")
			.arg(verifyFailed.join(QString::fromLatin1("\n")));
		QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"), summary);
	}
	else
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"), summary);
	}

	// 注意：这里**不清 m_recordDir** —— 导出 CSV 还要用它；下一次 startRecording 会覆盖。
}

void SynchroDebugManagerUI::exportRecordingCsv()
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("导出 CSV")))
	{
		return;
	}

	if (m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("请先停止记录，再导出 CSV。"));
		return;
	}
	if (m_recorders.isEmpty() || m_recordDir.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("还没有可导出的记录。"));
		return;
	}
	if (!QDir(m_recordDir).exists())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("导出 CSV"),
			QString::fromLocal8Bit("记录目录不存在：\n%1").arg(QDir::toNativeSeparators(m_recordDir)));
		return;
	}

	/* D4：先选择输出目录（默认定位到当前记录目录）；确认后执行 */
	const QString chosen = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择 CSV 输出目录"), m_recordDir);
	if (chosen.isEmpty())
	{
		return;	// 用户取消
	}
	const QString outDir = QDir::fromNativeSeparators(chosen);

	/* D4：从记录目录的 record.json + 各台 .bin 解码导出（与历史记录同一套逻辑，
	   不依赖进程内存；列格式仍为 varName,pktSeq,value） */
	int written = 0;
	int totalEntries = 0;
	int overwritten = 0;
	QStringList failed;
	exportRecordingCsvFromDir(m_recordDir, outDir, written, totalEntries, overwritten, failed);

	appendFccLog(QString(), QString::fromLocal8Bit("[记录] 导出 CSV：%1 个文件，共 %2 条 → %3（源 %4）")
		.arg(written).arg(totalEntries).arg(outDir).arg(m_recordDir),
		failed.isEmpty() ? 0 : 2, QString::fromLocal8Bit("数据记录"));

	showCsvExportResult(outDir, written, totalEntries, overwritten, failed);
}

void SynchroDebugManagerUI::showCsvExportResult(const QString &outDir, int written,
	int totalEntries, int overwritten, const QStringList &failed)
{
	QString text = QString::fromLocal8Bit("导出 CSV 完成。\n\n输出目录：\n%1\n文件数：%2\n总条数：%3")
		.arg(QDir::toNativeSeparators(outDir)).arg(written).arg(totalEntries);
	if (overwritten > 0)
	{
		text += QString::fromLocal8Bit("\n覆盖同名文件：%1 个").arg(overwritten);
	}
	if (!failed.isEmpty())
	{
		text += QString::fromLocal8Bit("\n\n失败台与原因：\n%1")
			.arg(failed.join(QString::fromLocal8Bit("\n")));
	}

	QMessageBox box(failed.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
		QString::fromLocal8Bit("导出 CSV"), text, QMessageBox::NoButton, this);
	QPushButton *openBtn = box.addButton(QString::fromLocal8Bit("打开目录"), QMessageBox::ActionRole);
	box.addButton(QMessageBox::Ok);
	box.exec();
	if (box.clickedButton() == openBtn && QDir(outDir).exists())
	{
		QDesktopServices::openUrl(QUrl::fromLocalFile(outDir));
	}
}

/* ==================== D3：记录设置（根目录 / 自动导出 / 历史记录） ==================== */

QString SynchroDebugManagerUI::recordScopeSummary() const
{
	if (m_recordSlotsByCpu.isEmpty())
	{
		return QString::fromLocal8Bit("尚未下发配置，暂无可记录的槽位。");
	}

	int cpuCount = 0;
	int varCount = 0;
	int slotCount = 0;
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		++cpuCount;
		slotCount += it.value().size();
		varCount += m_slotVarNameByCpu.value(it.key()).size();
	}

	return QString::fromLocal8Bit("已下发配置：CPU %1 台，变量 %2 个，槽位 %3 个。\n记录内容：按下发时编译出的槽位组逐拍记录原始槽位值。")
		.arg(cpuCount).arg(varCount).arg(slotCount);
}

void SynchroDebugManagerUI::openRecordSettingDialog()
{
	if (!permHas(CapDataRecord) && !permHas(CapDataView))
	{
		Log::warn(QString::fromLocal8Bit("[权限] 拒绝：当前角色无数据记录/数据查看权限，动作=记录设置"));
		QMessageBox::warning(this, QString::fromLocal8Bit("权限不足"),
			QString::fromLocal8Bit("当前角色没有「数据记录」或「数据查看」权限，无法打开记录设置。"));
		return;
	}

	RecordSettingDialog dlg(this, this);
	dlg.exec();
}

void SynchroDebugManagerUI::exportHistoryRecordingCsv(const QString &recordDir)
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("导出 CSV")))
	{
		return;
	}

	const QString srcDir = QDir::fromNativeSeparators(recordDir);
	if (srcDir.isEmpty() || !QDir(srcDir).exists())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("导出 CSV"),
			QString::fromLocal8Bit("记录目录不存在：\n%1").arg(QDir::toNativeSeparators(srcDir)));
		return;
	}

	/* D4 口径：先选输出目录（默认定位到所选记录目录） */
	const QString chosen = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择 CSV 输出目录"), srcDir);
	if (chosen.isEmpty())
	{
		return;	// 用户取消
	}
	const QString outDir = QDir::fromNativeSeparators(chosen);

	int written = 0;
	int totalEntries = 0;
	int overwritten = 0;
	QStringList failed;
	exportRecordingCsvFromDir(srcDir, outDir, written, totalEntries, overwritten, failed);

	appendFccLog(QString(), QString::fromLocal8Bit("[记录] 历史记录导出 CSV：%1 个，共 %2 条 → %3（源 %4）")
		.arg(written).arg(totalEntries).arg(outDir).arg(srcDir), failed.isEmpty() ? 0 : 2,
		QString::fromLocal8Bit("数据记录"));

	showCsvExportResult(outDir, written, totalEntries, overwritten, failed);
}

void SynchroDebugManagerUI::loadReplayFromRecordDir(const QString &recordDir)
{
	if (!permAllow(CapDataView, QString::fromLocal8Bit("加载回放")))
	{
		return;
	}
	loadReplayPath(QDir::fromNativeSeparators(recordDir));
}

/* ==================== S10：回放（R1 配置快照 / R2 冷启动免下发 / R3 对齐偏置 / R6 体验修复） ==================== */

/* record.json 中一台 CPU 的记录描述（兼容 v1/v2） */
struct ReplayJsonCpuEntry
{
	QString cpu;
	int cpuId = -1;
	QString binFile;
	bool hasVars = false;
	QMap<quint16, QString> slotVarNames;		// slot → varName
	QVector<DeployedVarDef> varDefs;			// v2 varDefs
	QString configFile;							// v2 config_snapshot 相对路径
};

struct ReplayRecordMeta
{
	int formatVersion = 1;
	quint32 cycleUs = 0;
	QString configSnapshotDir;
	QMap<int, int> shiftByCpuId;
	QMap<QString, int> shiftByCpuName;
};

static bool parseReplayRecordJson(const QString &jsonPath, QList<ReplayJsonCpuEntry> &entries,
	ReplayRecordMeta *metaOut, QString &errorText)
{
	entries.clear();
	if (metaOut != nullptr)
	{
		*metaOut = ReplayRecordMeta();
	}
	QFile jf(jsonPath);
	if (!jf.open(QIODevice::ReadOnly))
	{
		errorText = QString::fromLocal8Bit("无法读取 record.json：\n%1").arg(QDir::toNativeSeparators(jsonPath));
		return false;
	}
	const QByteArray raw = jf.readAll();
	jf.close();

	QJsonParseError perr;
	const QJsonDocument doc = QJsonDocument::fromJson(raw, &perr);
	if (perr.error != QJsonParseError::NoError || !doc.isObject())
	{
		errorText = QString::fromLocal8Bit("record.json 格式不正确：\n%1").arg(QDir::toNativeSeparators(jsonPath));
		return false;
	}
	const QJsonObject root = doc.object();

	if (metaOut != nullptr)
	{
		metaOut->formatVersion = root.value(QString::fromLatin1("formatVersion")).toInt(1);
		metaOut->cycleUs = quint32(root.value(QString::fromLatin1("cycleUs")).toDouble(0));
		metaOut->configSnapshotDir = root.value(QString::fromLatin1("configSnapshotDir")).toString();
		const QJsonObject align = root.value(QString::fromLatin1("alignment")).toObject();
		const QJsonArray offsets = align.value(QString::fromLatin1("offsets")).toArray();
		for (int i = 0; i < offsets.size(); ++i)
		{
			const QJsonObject o = offsets.at(i).toObject();
			const int shiftK = o.value(QString::fromLatin1("shiftK")).toInt(0);
			const QString cpu = o.value(QString::fromLatin1("cpu")).toString();
			if (o.contains(QString::fromLatin1("cpuId")))
			{
				metaOut->shiftByCpuId.insert(o.value(QString::fromLatin1("cpuId")).toInt(-1), shiftK);
			}
			if (!cpu.isEmpty())
			{
				metaOut->shiftByCpuName.insert(cpu, shiftK);
			}
		}
		const QJsonArray oldArr = align.value(QString::fromLatin1("alignments")).toArray();
		for (int i = 0; i < oldArr.size(); ++i)
		{
			const QJsonObject o = oldArr.at(i).toObject();
			const QString cpu = o.value(QString::fromLatin1("cpu")).toString();
			if (!cpu.isEmpty() && !metaOut->shiftByCpuName.contains(cpu))
			{
				metaOut->shiftByCpuName.insert(cpu, o.value(QString::fromLatin1("shiftK")).toInt(0));
			}
		}
	}

	const QJsonArray cpus = root.value(QString::fromLatin1("cpus")).toArray();
	if (cpus.isEmpty())
	{
		errorText = QString::fromLocal8Bit("record.json 中未列出任何 CPU 记录：\n%1").arg(QDir::toNativeSeparators(jsonPath));
		return false;
	}
	for (int i = 0; i < cpus.size(); ++i)
	{
		const QJsonObject obj = cpus.at(i).toObject();
		ReplayJsonCpuEntry e;
		e.cpu = obj.value(QString::fromLatin1("cpu")).toString().trimmed();
		e.cpuId = obj.contains(QString::fromLatin1("cpuId")) ? obj.value(QString::fromLatin1("cpuId")).toInt(-1) : -1;
		e.binFile = obj.value(QString::fromLatin1("bin")).toString().trimmed();
		if (e.binFile.isEmpty() && !e.cpu.isEmpty())
		{
			e.binFile = QString::fromLatin1("%1.bin").arg(e.cpu);
		}
		e.configFile = obj.value(QString::fromLatin1("configFile")).toString().trimmed();

		const QJsonValue varsVal = obj.value(QString::fromLatin1("vars"));
		if (varsVal.isObject())
		{
			e.hasVars = true;
			const QJsonObject varsObj = varsVal.toObject();
			for (QJsonObject::const_iterator vit = varsObj.constBegin(); vit != varsObj.constEnd(); ++vit)
			{
				bool ok = false;
				const uint slot = vit.key().toUInt(&ok);
				if (ok && slot <= 0xFFFFu)
				{
					e.slotVarNames.insert(quint16(slot), vit.value().toString());
				}
			}
		}

		const QJsonArray defsArr = obj.value(QString::fromLatin1("varDefs")).toArray();
		for (int d = 0; d < defsArr.size(); ++d)
		{
			const QJsonObject o = defsArr.at(d).toObject();
			DeployedVarDef def;
			def.slot = quint16(o.value(QString::fromLatin1("slot")).toInt(0));
			def.varName = o.value(QString::fromLatin1("varName")).toString().toStdString();
			def.type = quint8(o.value(QString::fromLatin1("type")).toInt((int)SIT_TYPE_U32));
			def.width = quint8(o.value(QString::fromLatin1("width")).toInt(4));
			if (def.width == 0)
			{
				def.width = (def.type == (quint8)SIT_TYPE_F64) ? 8 : 4;
			}
			const QJsonValue av = o.value(QString::fromLatin1("addr"));
			if (av.isString())
			{
				def.addr = av.toString().toUInt(nullptr, 16);
			}
			else
			{
				def.addr = quint32(av.toDouble(0));
			}
			def.ppId = quint8(o.value(QString::fromLatin1("ppId")).toInt(0));
			e.varDefs.append(def);
		}
		entries.append(e);
	}
	if (entries.isEmpty())
	{
		errorText = QString::fromLocal8Bit("record.json 中没有有效的 CPU 记录：\n%1").arg(QDir::toNativeSeparators(jsonPath));
		return false;
	}
	return true;
}

QString SynchroDebugManagerUI::replayCpuNameById(int cpuId) const
{
	if (cpuId < 0)
	{
		return QString();
	}
	if (m_cpuFullNameById.contains(cpuId))
	{
		const QString n = m_cpuFullNameById.value(cpuId);
		if (!n.isEmpty())
		{
			return n;
		}
	}
	const MulticastConfigInfo &mi = gp_dataManager->m_configInfo.m_multicastConfigInfo;
	for (int i = 0; i < mi.m_portInfoList.size(); ++i)
	{
		const MulticastPortInfo &p = mi.m_portInfoList.at(i);
		if (int(p.m_id) == cpuId)
		{
			return QString("%1%2").arg(p.m_fccName).arg(p.m_cpuName);
		}
	}
	return QString();
}

int SynchroDebugManagerUI::replayCpuIdByName(const QString &cpuFullName) const
{
	if (cpuFullName.isEmpty())
	{
		return -1;
	}
	for (QMap<int, QString>::const_iterator it = m_cpuFullNameById.constBegin(); it != m_cpuFullNameById.constEnd(); ++it)
	{
		if (it.value().compare(cpuFullName, Qt::CaseInsensitive) == 0)
		{
			return it.key();
		}
	}
	const MulticastConfigInfo &mi = gp_dataManager->m_configInfo.m_multicastConfigInfo;
	for (int i = 0; i < mi.m_portInfoList.size(); ++i)
	{
		const MulticastPortInfo &p = mi.m_portInfoList.at(i);
		const QString n = QString("%1%2").arg(p.m_fccName).arg(p.m_cpuName);
		if (n.compare(cpuFullName, Qt::CaseInsensitive) == 0)
		{
			return int(p.m_id);
		}
	}
	return -1;
}

QStringList SynchroDebugManagerUI::replayKnownCpuNames() const
{
	QStringList names;
	for (QMap<int, QString>::const_iterator it = m_cpuFullNameById.constBegin(); it != m_cpuFullNameById.constEnd(); ++it)
	{
		if (!it.value().isEmpty() && !names.contains(it.value()))
		{
			names << it.value();
		}
	}
	const MulticastConfigInfo &mi = gp_dataManager->m_configInfo.m_multicastConfigInfo;
	for (int i = 0; i < mi.m_portInfoList.size(); ++i)
	{
		const MulticastPortInfo &p = mi.m_portInfoList.at(i);
		const QString n = QString("%1%2").arg(p.m_fccName).arg(p.m_cpuName);
		if (!n.isEmpty() && !names.contains(n))
		{
			names << n;
		}
	}
	return names;
}

void SynchroDebugManagerUI::clearReplayStreams()
{
	for (QMap<int, ReplayCpuStream>::iterator it = m_replayStreams.begin(); it != m_replayStreams.end(); ++it)
	{
		delete it.value().source;
		it.value().source = nullptr;
	}
	m_replayStreams.clear();
}

void SynchroDebugManagerUI::clearDynamicTableValues()
{
	const int kValueColumn = 4;
	const int rows = ui.dynamicAnalysisTableWidget->rowCount();
	for (int row = 0; row < rows; ++row)
	{
		QTableWidgetItem *item = ui.dynamicAnalysisTableWidget->item(row, kValueColumn);
		if (item != nullptr)
		{
			item->setText(QString());
		}
	}
}

void SynchroDebugManagerUI::setDynamicTablePlaceholder(int cpuId, const QString &text)
{
	QString cpuFullName;
	const QMap<int, ReplayCpuStream>::const_iterator sit = m_replayStreams.constFind(cpuId);
	if (sit != m_replayStreams.constEnd())
	{
		cpuFullName = sit.value().cpuFullName;
	}
	if (cpuFullName.isEmpty() && mp_variablePlotUI != nullptr)
	{
		cpuFullName = mp_variablePlotUI->snapshotCpuFullName(cpuId);
	}
	if (cpuFullName.isEmpty())
	{
		return;
	}
	const int kValueColumn = 4;
	const int rows = qMin(m_currentReadDataGvInfoList.size(), ui.dynamicAnalysisTableWidget->rowCount());
	for (int row = 0; row < rows; ++row)
	{
		if (m_currentReadDataGvInfoList.at(row).m_cpuFullName != cpuFullName)
		{
			continue;
		}
		QTableWidgetItem *item = ui.dynamicAnalysisTableWidget->item(row, kValueColumn);
		if (item != nullptr && item->text() != text)
		{
			item->setText(text);
		}
	}
}

void SynchroDebugManagerUI::initReplayProgressBar()
{
	mp_replayProgressLabel = new QLabel(this);
	QFont f = mp_replayProgressLabel->font();
	f.setPointSize(12);
	mp_replayProgressLabel->setFont(f);
	mp_replayProgressLabel->setStyleSheet(QString::fromLatin1("color:#1565C0;font-weight:bold;"));
	mp_replayProgressLabel->setVisible(false);
	if (ui.gridLayout_3 != nullptr)
	{
		ui.gridLayout_3->addWidget(mp_replayProgressLabel, 3, 0, 1, 2);
	}
}

void SynchroDebugManagerUI::updateReplayProgressLabel(const QString &suffix)
{
	if (mp_replayProgressLabel == nullptr)
	{
		return;
	}
	if (!m_replaying)
	{
		mp_replayProgressLabel->setVisible(false);
		mp_replayProgressLabel->clear();
		return;
	}
	mp_replayProgressLabel->setVisible(true);
	const int shown = (m_replayCurrentStep < 0) ? 0 : (m_replayCurrentStep + 1);
	mp_replayProgressLabel->setText(QString::fromLocal8Bit("回放进度：%1/%2 步（%3 台 CPU）%4")
		.arg(shown).arg(m_replayTotalSteps).arg(m_replayStreams.size()).arg(suffix));
}

void SynchroDebugManagerUI::saveOnlineContextBeforeReplay()
{
	m_savedOnline = SavedOnlineContext();
	if (mp_variablePlotUI != nullptr)
	{
		m_savedOnline.bindings = mp_variablePlotUI->takeSnapshotBindings();
		m_savedOnline.plotVars = mp_variablePlotUI->currentPlotVarList();
		m_savedOnline.plotCompare = mp_variablePlotUI->plotCompareMode();
		m_savedOnline.plotRows = mp_variablePlotUI->plotRowCount();
		m_savedOnline.plotCols = mp_variablePlotUI->plotColCount();
	}
	m_savedOnline.dynamicGvList = m_currentReadDataGvInfoList;

	const int rows = ui.dynamicAnalysisTableWidget->rowCount();
	const int cols = ui.dynamicAnalysisTableWidget->columnCount();
	for (int r = 0; r < rows; ++r)
	{
		QStringList cells;
		for (int c = 0; c < cols; ++c)
		{
			QTableWidgetItem *item = ui.dynamicAnalysisTableWidget->item(r, c);
			cells << (item != nullptr ? item->text() : QString());
		}
		m_savedOnline.tableRows.append(cells);
	}
	m_savedOnline.hasContext = !m_savedOnline.bindings.isEmpty()
		|| !m_savedOnline.dynamicGvList.isEmpty()
		|| !m_savedOnline.plotVars.isEmpty()
		|| !m_savedOnline.tableRows.isEmpty();
}

void SynchroDebugManagerUI::restoreOnlineContextAfterReplay(bool showFeedback)
{
	const SavedOnlineContext saved = m_savedOnline;
	m_savedOnline = SavedOnlineContext();

	bool anyRealtimeData = false;
	if (saved.hasContext)
	{
		if (mp_variablePlotUI != nullptr)
		{
			mp_variablePlotUI->clearSnapshotBindings();
			mp_variablePlotUI->restoreSnapshotBindings(saved.bindings);
			mp_variablePlotUI->setReplayMode(false);
			mp_variablePlotUI->clearPlotData();
		}

		/* 恢复动态分析表行与 GV 列表 */
		m_currentReadDataGvInfoList = saved.dynamicGvList;
		ui.dynamicAnalysisTableWidget->setRowCount(0);
		for (int r = 0; r < saved.tableRows.size(); ++r)
		{
			const QStringList &cells = saved.tableRows.at(r);
			ui.dynamicAnalysisTableWidget->insertRow(r);
			for (int c = 0; c < cells.size(); ++c)
			{
				QTableWidgetItem *item = new QTableWidgetItem(cells.at(c));
				item->setFlags(item->flags() & (~Qt::ItemIsEditable));
				ui.dynamicAnalysisTableWidget->setItem(r, c, item);
			}
		}

		if (mp_variablePlotUI != nullptr && !saved.plotVars.isEmpty())
		{
			mp_variablePlotUI->applyVariableSelection(saved.plotVars, saved.plotCompare,
				saved.plotRows, saved.plotCols);
			mp_variablePlotUI->clearPlotData();
		}
		else if (mp_variablePlotUI != nullptr)
		{
			mp_variablePlotUI->clearVariablePlot();
		}

		/* 恢复实时数据源并刷新一次实时值 */
		if (mp_variablePlotUI != nullptr)
		{
			for (QMap<int, VariablePlotUI::SnapshotBinding>::const_iterator it = saved.bindings.constBegin();
				 it != saved.bindings.constEnd(); ++it)
			{
				const int cpuId = it.key();
				if (mp_variablePlotUI->snapshotHasData(cpuId))
				{
					anyRealtimeData = true;
				}
				mp_variablePlotUI->slotSnapshotPushed(cpuId, 1);
				slotRefreshDynamicTableValues(cpuId, 1);
			}
		}
	}
	else
	{
		/* 冷启动直接回放：干净回到空闲等待状态 */
		if (mp_variablePlotUI != nullptr)
		{
			mp_variablePlotUI->clearSnapshotBindings();
			mp_variablePlotUI->setReplayMode(false);
			mp_variablePlotUI->clearVariablePlot();
		}
		m_currentReadDataGvInfoList.clear();
		ui.dynamicAnalysisTableWidget->setRowCount(0);
	}

	if (showFeedback)
	{
		if (saved.hasContext)
		{
			if (!anyRealtimeData)
			{
				QMessageBox::information(this, QString::fromLocal8Bit("回放"),
					QString::fromLocal8Bit("已停止回放，已恢复实时数据源；当前没有实时数据，界面未显示实时曲线。"));
			}
			else
			{
				QMessageBox::information(this, QString::fromLocal8Bit("回放"),
					QString::fromLocal8Bit("已停止回放，已恢复实时数据源。"));
			}
		}
		else
		{
			QMessageBox::information(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("已停止回放。"));
		}
	}
}

int SynchroDebugManagerUI::replayStepsPerTick() const
{
	const quint32 cycleUs = (m_replayCycleUs > 0u) ? m_replayCycleUs : 10000u;
	const double stepMs = double(cycleUs) / 1000.0 / double(qMax(1, m_replaySpeed));
	int n = int(20.0 / qMax(0.1, stepMs) + 0.5);
	if (n < 1)
	{
		n = 1;
	}
	if (n > 2000)
	{
		n = 2000;
	}
	return n;
}

bool SynchroDebugManagerUI::stepReplayOneFrame()
{
	if (!m_replaying || m_replayStreams.isEmpty() || m_replayTotalSteps <= 0)
	{
		return false;
	}
	if (m_replayCurrentStep + 1 >= m_replayTotalSteps)
	{
		return false;
	}
	m_replayCurrentStep += 1;
	const quint32 cycleUs = (m_replayCycleUs > 0u) ? m_replayCycleUs : 10000u;
	const double stepSec = double(cycleUs) / 1000000.0;
	m_replayTimeSec = double(m_replayCurrentStep) * stepSec;
	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->setReplayTime(m_replayTimeSec);
	}

	m_replayStepPushing = true;
	for (QMap<int, ReplayCpuStream>::iterator it = m_replayStreams.begin(); it != m_replayStreams.end(); ++it)
	{
		ReplayCpuStream &st = it.value();
		const int local = m_replayCurrentStep + st.shiftK;
		if (local < 0)
		{
			setDynamicTablePlaceholder(st.cpuId, QString::fromLocal8Bit("—"));
			continue;
		}
		if (local >= st.totalSteps)
		{
			/* 该台数据已结束：不追加作图点，动态表保持末值 */
			slotRefreshDynamicTableValues(st.cpuId, 1);
			continue;
		}
		if (st.source != nullptr)
		{
			if (st.source->currentStep() + 1 == local)
			{
				st.source->stepForward();
			}
			else
			{
				st.source->seekTo(size_t(local));
			}
			st.currentStep = local;
		}
		if (mp_variablePlotUI != nullptr)
		{
			mp_variablePlotUI->slotSnapshotPushed(st.cpuId, 1);
		}
		slotRefreshDynamicTableValues(st.cpuId, 1);
	}
	m_replayStepPushing = false;
	return true;
}

void SynchroDebugManagerUI::refreshReplayCurrentView()
{
	if (!m_replaying || m_replayCurrentStep < 0)
	{
		return;
	}
	const quint32 cycleUs = (m_replayCycleUs > 0u) ? m_replayCycleUs : 10000u;
	const double stepSec = double(cycleUs) / 1000000.0;
	m_replayTimeSec = double(m_replayCurrentStep) * stepSec;
	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->setReplayTime(m_replayTimeSec);
	}
	m_replayStepPushing = true;
	for (QMap<int, ReplayCpuStream>::const_iterator it = m_replayStreams.constBegin();
		 it != m_replayStreams.constEnd(); ++it)
	{
		const ReplayCpuStream &st = it.value();
		const int local = m_replayCurrentStep + st.shiftK;
		if (local < 0)
		{
			setDynamicTablePlaceholder(st.cpuId, QString::fromLocal8Bit("—"));
			continue;
		}
		if (local >= st.totalSteps)
		{
			slotRefreshDynamicTableValues(st.cpuId, 1);
			continue;
		}
		if (mp_variablePlotUI != nullptr)
		{
			mp_variablePlotUI->slotSnapshotPushed(st.cpuId, 1);
		}
		slotRefreshDynamicTableValues(st.cpuId, 1);
	}
	m_replayStepPushing = false;
}

void SynchroDebugManagerUI::advanceReplayStep()
{
	if (!m_replaying || !m_replayPlaying)
	{
		return;
	}
	if (m_replayStreams.isEmpty() || m_replayTotalSteps <= 0)
	{
		m_replayPlaying = false;
		if (mp_replayTimer != nullptr)
		{
			mp_replayTimer->stop();
		}
		return;
	}

	const int steps = replayStepsPerTick();
	for (int i = 0; i < steps; ++i)
	{
		if (!m_replaying || !m_replayPlaying)
		{
			return;
		}
		if (!stepReplayOneFrame())
		{
			m_replayPlaying = false;
			if (mp_replayTimer != nullptr)
			{
				mp_replayTimer->stop();
			}
			updateReplayProgressLabel(QString::fromLocal8Bit("（到达末尾）"));
			appendFccLog(QString(), QString::fromLocal8Bit("[回放] 到达末尾，已暂停"), 0,
				QString::fromLocal8Bit("数据记录"));
			QMessageBox::information(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("回放到达末尾，已暂停。"));
			return;
		}
	}
	updateReplayProgressLabel();
}

void SynchroDebugManagerUI::refreshReplayVariableView()
{
	if (!m_replaying)
	{
		return;
	}
	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->clearPlotData();
		mp_variablePlotUI->setReplayTime(m_replayTimeSec);
	}
	if (m_replayCurrentStep < 0)
	{
		if (m_replayTotalSteps > 0)
		{
			stepReplayOneFrame();
		}
	}
	else
	{
		refreshReplayCurrentView();
	}
	updateReplayProgressLabel(m_replayPlaying ? QString() : QString::fromLocal8Bit("（已暂停）"));
}

bool SynchroDebugManagerUI::openReplayVariablePicker()
{
	if (m_replayConfigStore.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("离线回放"),
			QString::fromLocal8Bit("当前回放没有可选择的变量配置。"));
		return false;
	}
	DcSamplePicker picker(m_replayConfigStore, m_replayCpuNames, true, this);
	picker.setDialogTitle(QString::fromLocal8Bit("离线回放 - 选择分析与绘图变量"));
	picker.setHideGotoConfig(true);
	picker.setPreselectedKeys(preselectedKeysFromGv(m_currentReadDataGvInfoList));
	if (mp_variablePlotUI != nullptr)
	{
		picker.setPlotState(mp_variablePlotUI->plotCompareMode(),
			mp_variablePlotUI->plotRowCount(),
			mp_variablePlotUI->plotColCount());
	}
	if (picker.exec() != QDialog::Accepted)
	{
		return false;
	}
	if (picker.gotoConfigRequested())
	{
		return false;
	}
	fillDynamicTableFromSamples(picker.selectedSamples());
	if (picker.plotImmediately() && mp_variablePlotUI != nullptr
		&& !m_currentReadDataGvInfoList.isEmpty())
	{
		mp_variablePlotUI->applyVariableSelection(m_currentReadDataGvInfoList,
			picker.plotCompareMode(), picker.plotRows(), picker.plotCols());
	}
	refreshReplayVariableView();
	return true;
}

void SynchroDebugManagerUI::applyReplayAlignmentInternal(const QMap<int, int> &shifts)
{
	if (!m_replaying)
	{
		return;
	}
	const bool wasPlaying = m_replayPlaying;
	if (mp_replayTimer != nullptr)
	{
		mp_replayTimer->stop();
	}
	m_replayShiftByCpu = shifts;
	int maxSteps = 0;
	for (QMap<int, ReplayCpuStream>::iterator it = m_replayStreams.begin(); it != m_replayStreams.end(); ++it)
	{
		ReplayCpuStream &st = it.value();
		st.shiftK = shifts.value(st.cpuId, 0);
		st.currentStep = -1;
		if (st.source != nullptr)
		{
			st.source->rewind();
		}
		const int eff = st.totalSteps - st.shiftK;
		if (eff > maxSteps)
		{
			maxSteps = eff;
		}
	}
	m_replayTotalSteps = qMax(0, maxSteps);
	m_replayCurrentStep = -1;
	m_replayTimeSec = 0.0;
	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->clearPlotData();
		mp_variablePlotUI->setReplayTime(0.0);
	}
	clearDynamicTableValues();
	if (m_replayTotalSteps > 0)
	{
		stepReplayOneFrame();
	}
	m_replayPlaying = wasPlaying;
	if (wasPlaying && mp_replayTimer != nullptr)
	{
		mp_replayTimer->start(20);
	}
	updateReplayProgressLabel(wasPlaying ? QString() : QString::fromLocal8Bit("（已暂停）"));
	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 已应用离线对齐偏移并回到第 0 步（最大步数 %1）")
		.arg(m_replayTotalSteps), 0, QString::fromLocal8Bit("数据记录"));
}

void SynchroDebugManagerUI::applyReplayAlignmentToActive(const QString &recordDir, const QMap<int, int> &shifts)
{
	if (!m_replaying)
	{
		return;
	}
	if (QDir::cleanPath(QDir::fromNativeSeparators(recordDir))
			.compare(QDir::cleanPath(m_replayRecordDir), Qt::CaseInsensitive) != 0)
	{
		return;
	}
	applyReplayAlignmentInternal(shifts);
}

void SynchroDebugManagerUI::loadReplay()
{
	const QString base = m_replayBrowseDir.isEmpty() ? recordSettingRootDir() : m_replayBrowseDir;
	m_replayBrowseDir.clear();

	if (!permAllow(CapDataView, QString::fromLocal8Bit("加载回放")))
	{
		return;
	}

	if (m_replaying)
	{
		stopReplayInternal(false);
	}
	if (m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("正在记录数据，请先停止记录再回放。"));
		return;
	}

	/* R2.2：直接弹出目录选择对话框（不再二级询问目录/文件） */
	const QString dir = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择录制目录"), base);
	if (dir.isEmpty())
	{
		return;
	}
	loadReplayPath(dir);
}

void SynchroDebugManagerUI::loadReplayPath(const QString &pathIn)
{
	if (m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("正在记录数据，请先停止记录再回放。"));
		return;
	}
	if (m_replaying)
	{
		stopReplayInternal(false);
	}

	const QString path = QDir::fromNativeSeparators(pathIn);
	const QFileInfo fi(path);
	if (!fi.exists())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("录制路径不存在：\n%1").arg(QDir::toNativeSeparators(path)));
		return;
	}
	if (mp_variablePlotUI == nullptr)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("绘图界面尚未初始化，无法加载回放。"));
		return;
	}

	QList<ReplayJsonCpuEntry> entries;
	ReplayRecordMeta meta;
	QString baseDir;
	QString errText;
	if (fi.isDir())
	{
		baseDir = fi.absoluteFilePath();
		const QString jsonPath = QDir(baseDir).filePath(QString::fromLatin1("record.json"));
		if (QFile::exists(jsonPath))
		{
			if (!parseReplayRecordJson(jsonPath, entries, &meta, errText))
			{
				QMessageBox::warning(this, QString::fromLocal8Bit("回放"), errText);
				return;
			}
		}
		else
		{
			/* 缺 record.json：按目录内 .bin 文件名匹配 CPU 尝试兼容加载 */
			const QStringList bins = QDir(baseDir).entryList(QStringList() << QString::fromLatin1("*.bin"),
				QDir::Files, QDir::Name);
			if (bins.isEmpty())
			{
				QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
					QString::fromLocal8Bit("该目录既没有 record.json 也没有 .bin 文件，无法加载回放：\n%1")
						.arg(QDir::toNativeSeparators(baseDir)));
				return;
			}
			for (int i = 0; i < bins.size(); ++i)
			{
				ReplayJsonCpuEntry e;
				e.binFile = bins.at(i);
				e.cpu = QFileInfo(bins.at(i)).completeBaseName();
				e.cpuId = -1;
				entries.append(e);
			}
		}
	}
	else
	{
		baseDir = fi.absolutePath();
		const QString fileName = fi.fileName();
		const QString suffix = fi.suffix().toLower();
		if (fileName.compare(QString::fromLatin1("record.json"), Qt::CaseInsensitive) == 0 || suffix == QString::fromLatin1("json"))
		{
			if (!parseReplayRecordJson(fi.absoluteFilePath(), entries, &meta, errText))
			{
				QMessageBox::warning(this, QString::fromLocal8Bit("回放"), errText);
				return;
			}
		}
		else if (suffix == QString::fromLatin1("bin"))
		{
			bool matched = false;
			const QString sameJson = QDir(baseDir).filePath(QString::fromLatin1("record.json"));
			if (QFile::exists(sameJson))
			{
				QList<ReplayJsonCpuEntry> tmp;
				QString ignored;
				if (parseReplayRecordJson(sameJson, tmp, &meta, ignored))
				{
					for (int i = 0; i < tmp.size(); ++i)
					{
						if (tmp.at(i).binFile.compare(fileName, Qt::CaseInsensitive) == 0
							|| (!tmp.at(i).cpu.isEmpty()
								&& QString("%1.bin").arg(tmp.at(i).cpu).compare(fileName, Qt::CaseInsensitive) == 0))
						{
							entries.append(tmp.at(i));
							matched = true;
							break;
						}
					}
				}
			}
			if (!matched)
			{
				ReplayJsonCpuEntry e;
				e.cpu = fi.completeBaseName();
				e.cpuId = -1;
				e.binFile = fileName;
				entries.append(e);
			}
			else
			{
				entries[0].binFile = fileName;
			}
		}
		else
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("不支持的录制文件类型（请选择记录目录）：\n%1")
					.arg(QDir::toNativeSeparators(path)));
			return;
		}
	}

	/* 在线绑定仅供 v1 旧录盘补全 type/width 参考，不再作为回放前置依赖 */
	const QMap<int, VariablePlotUI::SnapshotBinding> onlineBindings =
		mp_variablePlotUI->copySnapshotBindings();
	auto findOnlineVarSlot = [&onlineBindings](int cpuId, const QString &varName,
		quint16 &slot, quint8 &type, quint8 &width) -> bool
	{
		const QMap<int, VariablePlotUI::SnapshotBinding>::const_iterator bit = onlineBindings.constFind(cpuId);
		if (bit == onlineBindings.constEnd())
		{
			return false;
		}
		const QHash<QString, VariablePlotUI::VarSlot>::const_iterator vit = bit->vars.constFind(varName);
		if (vit == bit->vars.constEnd())
		{
			return false;
		}
		slot = vit.value().slot;
		type = vit.value().type;
		width = vit.value().width;
		return true;
	};

	QMap<int, ReplayCpuStream> streams;
	QMap<int, DebugConfig> loadStore;
	QMap<int, QString> loadNames;
	QMap<int, QVector<DeployedVarDef>> loadVarDefs;
	QStringList loadedNames;
	int totalEntriesSum = 0;
	bool loadHasSnapshot = false;
	bool usedLegacyFallback = false;

	auto cleanupStreams = [&streams]() {
		for (QMap<int, ReplayCpuStream>::iterator it = streams.begin(); it != streams.end(); ++it)
		{
			delete it.value().source;
			it.value().source = nullptr;
		}
		streams.clear();
	};

	for (int idx = 0; idx < entries.size(); ++idx)
	{
		const ReplayJsonCpuEntry &e = entries.at(idx);
		const QString binPath = QDir(baseDir).filePath(e.binFile);
		const QString binName = QFileInfo(e.binFile).fileName();

		/* CPU 映射：record.json 的 cpu/cpuId 优先，其次 .bin 文件名；匹配不上明确选择/取消 */
		int resolvedId = -1;
		QString resolvedName = e.cpu;
		if (!resolvedName.isEmpty())
		{
			resolvedId = replayCpuIdByName(resolvedName);
			if (resolvedId >= 0)
			{
				resolvedName = replayCpuNameById(resolvedId);
			}
		}
		if (resolvedId < 0 && e.cpuId >= 0)
		{
			const QString byId = replayCpuNameById(e.cpuId);
			if (!byId.isEmpty())
			{
				resolvedId = e.cpuId;
				resolvedName = byId;
			}
		}
		if (resolvedId < 0 && resolvedName.isEmpty())
		{
			const QString baseName = QFileInfo(e.binFile).completeBaseName();
			resolvedId = replayCpuIdByName(baseName);
			if (resolvedId >= 0)
			{
				resolvedName = replayCpuNameById(resolvedId);
			}
		}
		if (resolvedId < 0)
		{
			const QStringList choices = replayKnownCpuNames();
			if (choices.isEmpty())
			{
				cleanupStreams();
				QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
					QString::fromLocal8Bit("无法确定该记录属于哪台 CPU：\n%1\n\n当前没有可用的 CPU 映射。")
						.arg(QDir::toNativeSeparators(binPath)));
				return;
			}
			bool ok = false;
			const QString picked = QInputDialog::getItem(this, QString::fromLocal8Bit("无法确定 CPU"),
				QString::fromLocal8Bit("无法确定该记录属于哪台 CPU：\n%1\n\n请选择对应的 CPU，或取消不加载。").arg(binName),
				choices, 0, false, &ok);
			if (!ok || picked.isEmpty())
			{
				cleanupStreams();
				return;
			}
			resolvedId = replayCpuIdByName(picked);
			if (resolvedId < 0)
			{
				cleanupStreams();
				return;
			}
			resolvedName = replayCpuNameById(resolvedId);
		}
		if (resolvedName.isEmpty())
		{
			resolvedName = QString("CPU%1").arg(resolvedId);
		}
		if (streams.contains(resolvedId))
		{
			cleanupStreams();
			QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("同一 CPU 在记录中重复出现：%1，已中止加载。").arg(resolvedName));
			return;
		}

		/* 读 .bin 并校验 DRB1 */
		QFile bf(binPath);
		if (!bf.open(QIODevice::ReadOnly))
		{
			cleanupStreams();
			QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("加载录制文件失败（格式不正确或文件损坏）：\n%1").arg(QDir::toNativeSeparators(binPath)));
			return;
		}
		const QByteArray raw = bf.readAll();
		bf.close();

		ReplayVarDataSource *src = new ReplayVarDataSource();
		if (!src->loadFromBinary(reinterpret_cast<const uint8_t *>(raw.constData()), size_t(raw.size())))
		{
			delete src;
			cleanupStreams();
			QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("加载录制文件失败（格式不正确或文件损坏）：\n%1").arg(QDir::toNativeSeparators(binPath)));
			return;
		}
		if (src->totalEntries() == 0 || src->totalSteps() == 0)
		{
			delete src;
			cleanupStreams();
			QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
				QString::fromLocal8Bit("该录制文件没有记录到任何数据（0 条），无法回放：\n%1").arg(QDir::toNativeSeparators(binPath)));
			return;
		}

		/* 配置快照 XML（v2） */
		DebugConfig snapCfg;
		bool hasSnap = false;
		QString cfgRel = e.configFile;
		if (cfgRel.isEmpty() && resolvedId >= 0)
		{
			cfgRel = QString::fromLatin1("config_snapshot/DebugConfig-%1.xml").arg(resolvedId);
		}
		if (!cfgRel.isEmpty())
		{
			QFile cf(QDir(baseDir).filePath(cfgRel));
			if (cf.open(QIODevice::ReadOnly))
			{
				DebugConfigDocument sdoc;
				std::vector<DcError> errs;
				if (debugConfigFromXml(QString::fromUtf8(cf.readAll()).toStdString(), sdoc, errs))
				{
					snapCfg = sdoc.cfg;
					snapCfg.cpuId = uint8_t(resolvedId);
					hasSnap = true;
				}
				cf.close();
			}
		}

		/* 变量定义：varDefs（v2）> config_snapshot samples > 在线同名绑定 > u32/4B（v1） */
		QVector<DeployedVarDef> defs;
		if (!e.varDefs.isEmpty())
		{
			defs = e.varDefs;
		}
		else
		{
			QMap<quint16, QString> slotVar = e.slotVarNames;
			if (slotVar.isEmpty() && hasSnap)
			{
				int autoSlot = 1;
				for (size_t k = 0; k < snapCfg.samples.size(); ++k)
				{
					const SampleItem &sm = snapCfg.samples[k];
					const QString nm = QString::fromUtf8(sm.varName.c_str());
					if (nm.isEmpty())
					{
						continue;
					}
					quint16 sl = sm.slot;
					if (sl == 0)
					{
						sl = quint16(autoSlot++);
					}
					slotVar.insert(sl, nm);
				}
			}
			QMap<QString, DeployedVarDef> snapByName;
			if (hasSnap)
			{
				for (size_t k = 0; k < snapCfg.samples.size(); ++k)
				{
					const SampleItem &sm = snapCfg.samples[k];
					const QString nm = QString::fromUtf8(sm.varName.c_str());
					if (nm.isEmpty())
					{
						continue;
					}
					DeployedVarDef d;
					d.varName = sm.varName;
					d.type = sm.type;
					d.width = (sm.width == 0) ? ((sm.type == (uint8_t)SIT_TYPE_F64) ? 8 : 4) : sm.width;
					d.addr = sm.addr;
					d.ppId = sm.ppId;
					snapByName.insert(nm, d);
				}
			}
			for (QMap<quint16, QString>::const_iterator vit = slotVar.constBegin(); vit != slotVar.constEnd(); ++vit)
			{
				DeployedVarDef d;
				d.slot = vit.key();
				d.varName = vit.value().toStdString();
				if (snapByName.contains(vit.value()))
				{
					const DeployedVarDef sd = snapByName.value(vit.value());
					d.type = sd.type;
					d.width = sd.width;
					d.addr = sd.addr;
					d.ppId = sd.ppId;
				}
				else
				{
					quint16 os = 0;
					quint8 ot = (quint8)SIT_TYPE_U32;
					quint8 ow = 4;
					if (findOnlineVarSlot(resolvedId, vit.value(), os, ot, ow))
					{
						d.type = ot;
						d.width = (ow == 0) ? 4 : ow;
					}
					else
					{
						d.type = (quint8)SIT_TYPE_U32;
						d.width = 4;
						usedLegacyFallback = true;
					}
					d.addr = quint32(d.slot);
					d.ppId = 0;
				}
				defs.append(d);
			}
		}

		/* 构建回放用 DebugConfig（配置快照优先；v1 由 vars/varDefs 合成 samples） */
		DebugConfig replayCfg;
		if (hasSnap)
		{
			replayCfg = snapCfg;
			replayCfg.cpuId = uint8_t(resolvedId);
		}
		else
		{
			replayCfg.cpuId = uint8_t(resolvedId);
			replayCfg.goMode = DC_GO_AUTO;
			for (int d = 0; d < defs.size(); ++d)
			{
				const DeployedVarDef &def = defs.at(d);
				SampleItem sm;
				sm.varName = def.varName;
				sm.addr = def.addr;
				sm.type = def.type;
				sm.width = def.width;
				sm.ppId = def.ppId;
				sm.slot = def.slot;
				replayCfg.samples.push_back(sm);
			}
		}

		int shiftK = meta.shiftByCpuId.value(resolvedId, 0);
		if (!meta.shiftByCpuId.contains(resolvedId) && !resolvedName.isEmpty())
		{
			shiftK = meta.shiftByCpuName.value(resolvedName, 0);
		}

		ReplayCpuStream st;
		st.cpuId = resolvedId;
		st.cpuFullName = resolvedName;
		st.source = src;
		st.totalEntries = int(src->totalEntries());
		st.totalSteps = src->totalSteps();
		st.currentStep = -1;
		st.shiftK = shiftK;
		st.varDefs = defs;
		streams.insert(resolvedId, st);

		loadStore.insert(resolvedId, replayCfg);
		loadNames.insert(resolvedId, resolvedName);
		loadVarDefs.insert(resolvedId, defs);
		loadedNames << resolvedName;
		totalEntriesSum += st.totalEntries;
		if (hasSnap)
		{
			loadHasSnapshot = true;
		}
	}

	if (streams.isEmpty())
	{
		cleanupStreams();
		QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("没有可回放的 CPU 记录。"));
		return;
	}

	/* 全局总步数 = max_i max(0, N_i - shiftK_i) */
	int maxSteps = 0;
	for (QMap<int, ReplayCpuStream>::const_iterator it = streams.constBegin(); it != streams.constEnd(); ++it)
	{
		const int eff = it.value().totalSteps - it.value().shiftK;
		if (eff > maxSteps)
		{
			maxSteps = eff;
		}
	}

	/* R2：保存在线上下文并清空在线绑定；清空动态表/绘图变量以迎接回放选变量 */
	saveOnlineContextBeforeReplay();
	m_currentReadDataGvInfoList.clear();
	ui.dynamicAnalysisTableWidget->setRowCount(0);
	mp_variablePlotUI->clearVariablePlot();

	QMap<int, VariablePlotUI::SnapshotBinding> replayBindings;
	for (QMap<int, ReplayCpuStream>::const_iterator it = streams.constBegin(); it != streams.constEnd(); ++it)
	{
		const ReplayCpuStream &st = it.value();
		VariablePlotUI::SnapshotBinding rb;
		rb.cpuFullName = st.cpuFullName;
		rb.source = st.source;
		for (int d = 0; d < st.varDefs.size(); ++d)
		{
			const DeployedVarDef &def = st.varDefs.at(d);
			VariablePlotUI::VarSlot vs;
			vs.slot = def.slot;
			vs.type = def.type;
			vs.width = def.width;
			const QString varName = QString::fromUtf8(def.varName.c_str());
			if (!varName.isEmpty())
			{
				rb.vars.insert(varName, vs);
			}
		}
		replayBindings.insert(st.cpuId, rb);
	}
	mp_variablePlotUI->restoreSnapshotBindings(replayBindings);
	mp_variablePlotUI->setReplayMode(true);
	mp_variablePlotUI->clearPlotData();
	mp_variablePlotUI->setReplayTime(0.0);
	clearDynamicTableValues();

	clearReplayStreams();
	m_replayStreams = streams;
	streams.clear();	// 所有权已转移，不清理

	quint32 cycleUs = meta.cycleUs;
	if (cycleUs == 0u)
	{
		const uint32_t pc = (mp_debugConfigUI != nullptr)
			? mp_debugConfigUI->platformProfile().timing.cycleUs : 0u;
		cycleUs = (pc > 0u) ? pc : 10000u;
	}
	m_replayConfigStore = loadStore;
	m_replayCpuNames = loadNames;
	m_replayVarDefs = loadVarDefs;
	m_replayCycleUs = cycleUs;
	m_replayRecordDir = baseDir;
	m_replayHasSnapshot = loadHasSnapshot;
	m_replayShiftByCpu.clear();
	for (QMap<int, ReplayCpuStream>::const_iterator it = m_replayStreams.constBegin();
		 it != m_replayStreams.constEnd(); ++it)
	{
		m_replayShiftByCpu.insert(it.key(), it.value().shiftK);
	}

	m_replayTotalSteps = qMax(0, maxSteps);
	m_replayCurrentStep = -1;
	m_replayTimeSec = 0.0;
	m_replaySpeed = 1;
	m_replaying = true;
	m_replayPlaying = false;
	m_replayStepPushing = false;

	if (mp_replayTimer == nullptr)
	{
		mp_replayTimer = new QTimer(this);
		connect(mp_replayTimer, &QTimer::timeout, this, &SynchroDebugManagerUI::advanceReplayStep);
	}

	int sampleCnt = 0;
	int writeCnt = 0;
	int waveCnt = 0;
	for (QMap<int, DebugConfig>::const_iterator it = m_replayConfigStore.constBegin();
		 it != m_replayConfigStore.constEnd(); ++it)
	{
		sampleCnt += int(it.value().samples.size());
		writeCnt += int(it.value().writes.size());
		waveCnt += int(it.value().waves.size());
	}
	const QString sourceName = QDir::toNativeSeparators(fi.absoluteFilePath());
	appendFccLog(QString(), QString::fromLocal8Bit(
		"[回放] 加载 %1：%2 台 CPU（%3），共 %4 条，总步数 %5，周期 %6 us，配置快照：%7（采集 %8 / 写回 %9 / 波形 %10）")
		.arg(sourceName).arg(loadedNames.size()).arg(loadedNames.join(QString::fromLatin1(",")))
		.arg(totalEntriesSum).arg(m_replayTotalSteps).arg(cycleUs)
		.arg(m_replayHasSnapshot ? QString::fromLocal8Bit("有") : QString::fromLocal8Bit("无"))
		.arg(sampleCnt).arg(writeCnt).arg(waveCnt), 0, QString::fromLocal8Bit("数据记录"));
	{
		QStringList perCpu;
		for (QMap<int, DebugConfig>::const_iterator it = m_replayConfigStore.constBegin();
			 it != m_replayConfigStore.constEnd(); ++it)
		{
			perCpu << QString::fromLocal8Bit("%1(采集%2/写回%3/波形%4)")
				.arg(m_replayCpuNames.value(it.key(), QString::fromLatin1("CPU%1").arg(it.key())))
				.arg(int(it.value().samples.size())).arg(int(it.value().writes.size())).arg(int(it.value().waves.size()));
		}
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 配置摘要：%1").arg(perCpu.join(QString::fromLocal8Bit("；"))),
			0, QString::fromLocal8Bit("数据记录"));
	}
	if (usedLegacyFallback)
	{
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 历史 v1 录盘缺类型定义，部分变量按 u32 兼容显示"), 1,
			QString::fromLocal8Bit("数据记录"));
	}

	if (mp_replayProgressLabel != nullptr)
	{
		mp_replayProgressLabel->setVisible(true);
		mp_replayProgressLabel->setText(QString::fromLocal8Bit("回放已加载：0/%1 步（%2 台 CPU，请选择变量）")
			.arg(m_replayTotalSteps).arg(m_replayStreams.size()));
	}

	/* R1.3：加载成功后自动弹出选变量窗口 */
	const bool picked = openReplayVariablePicker();
	if (picked)
	{
		if (!m_currentReadDataGvInfoList.isEmpty())
		{
			m_replayPlaying = true;
			if (mp_replayTimer != nullptr)
			{
				mp_replayTimer->start(20);
			}
			updateReplayProgressLabel();
		}
		else
		{
			m_replayPlaying = false;
			updateReplayProgressLabel(QString::fromLocal8Bit("（未选择变量）"));
		}
	}
	else
	{
		m_replayPlaying = false;
		if (mp_replayProgressLabel != nullptr)
		{
			mp_replayProgressLabel->setVisible(true);
			mp_replayProgressLabel->setText(QString::fromLocal8Bit(
				"回放已加载：0/%1 步（未选择变量，可通过动态分析「选择变量」或绘图「变量配置」随时选择）")
				.arg(m_replayTotalSteps));
		}
		appendFccLog(QString(), QString::fromLocal8Bit(
			"[回放] 已保留加载的回放目录；可通过动态分析「选择变量」或绘图「变量配置」随时选择回放变量"),
			0, QString::fromLocal8Bit("数据记录"));
	}
}

void SynchroDebugManagerUI::toggleReplayPlay()
{
	if (!m_replaying)
	{
		loadReplay();
		return;
	}

	m_replayPlaying = !m_replayPlaying;
	if (m_replayPlaying)
	{
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 继续播放"), 0,
			QString::fromLocal8Bit("数据记录"));
		if (mp_replayTimer != nullptr)
		{
			mp_replayTimer->start(20);
		}
		updateReplayProgressLabel();
	}
	else
	{
		if (mp_replayTimer != nullptr)
		{
			mp_replayTimer->stop();
		}
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 暂停"), 0,
			QString::fromLocal8Bit("数据记录"));
		updateReplayProgressLabel(QString::fromLocal8Bit("（已暂停）"));
	}
}

void SynchroDebugManagerUI::stopReplay()
{
	if (!permAllow(CapDataView, QString::fromLocal8Bit("停止回放")))
	{
		return;
	}

	if (!m_replaying)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("当前没有正在回放。"));
		return;
	}

	stopReplayInternal(true);
}

void SynchroDebugManagerUI::stopReplayInternal(bool showFeedback)
{
	if (mp_replayTimer != nullptr)
	{
		mp_replayTimer->stop();
	}
	m_replayStepPushing = false;

	m_replaying = false;
	m_replayPlaying = false;
	m_replayTimeSec = 0.0;
	m_replayCurrentStep = -1;
	m_replayTotalSteps = 0;
	m_replayConfigStore.clear();
	m_replayCpuNames.clear();
	m_replayVarDefs.clear();
	m_replayRecordDir.clear();
	m_replayHasSnapshot = false;
	m_replayShiftByCpu.clear();
	updateReplayProgressLabel();

	restoreOnlineContextAfterReplay(showFeedback);
	clearReplayStreams();

	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 停止，恢复实时数据源"), 0,
		QString::fromLocal8Bit("数据记录"));
}

void SynchroDebugManagerUI::setReplaySpeed(int speed)
{
	if (speed < 1) speed = 1;
	if (speed > 8) speed = 8;
	m_replaySpeed = speed;

	if (m_replaying && m_replayPlaying && mp_replayTimer != nullptr)
	{
		mp_replayTimer->start(20);
	}
	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 倍速 %1×").arg(speed), 0,
		QString::fromLocal8Bit("数据记录"));
}

/* ==================== S11：离线对齐 ==================== */

void SynchroDebugManagerUI::openTimeAlignDialog()
{
	if (!permAllow(CapDataView, QString::fromLocal8Bit("离线对齐")))
	{
		return;
	}

	if (m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("正在记录数据，请先停止记录。"));
		return;
	}

	/* R3：不停止当前回放 —— 已加载回放时默认直连当前录盘，保存后立即应用到回放 */
	TimeAlignDialog dlg(this);
	dlg.setOnAlignmentApplied([this](const QString &dir, const QMap<int, int> &shifts) {
		applyReplayAlignmentToActive(dir, shifts);
	});
	if (m_replaying && !m_replayRecordDir.isEmpty())
	{
		/* 已加载回放：默认直连当前录盘 */
		if (!dlg.loadRecordDir(m_replayRecordDir))
		{
			return;
		}
	}
	else
	{
		/* 未加载回放：提示选择录制目录 */
		const QString dir = QFileDialog::getExistingDirectory(this,
			QString::fromLocal8Bit("选择录制目录"), recordSettingRootDir());
		if (dir.isEmpty())
		{
			return;
		}
		if (!dlg.loadRecordDir(dir))
		{
			return;
		}
	}
	dlg.exec();
}

void SynchroDebugManagerUI::slotRefreshDynamicTableValues(int cpuId, quint32 dirtyCount)
{
	Q_UNUSED(dirtyCount);

	/* D5：回放期间屏蔽实时快照刷新，仅接受回放步进驱动（m_replayStepPushing）的刷新 */
	if (m_replaying && !m_replayStepPushing)
	{
		return;
	}

	if (mp_variablePlotUI == nullptr)
	{
		return;
	}

	// cpuId → CPU 全名：回放时取回放流/绑定里的名字（冷启动 m_cpuFullNameById 可能为空）
	QString cpuFullName = m_cpuFullNameById.value(cpuId);
	if (m_replaying)
	{
		const QMap<int, ReplayCpuStream>::const_iterator rit = m_replayStreams.constFind(cpuId);
		if (rit != m_replayStreams.constEnd() && !rit.value().cpuFullName.isEmpty())
		{
			cpuFullName = rit.value().cpuFullName;
		}
	}
	if (cpuFullName.isEmpty() && mp_variablePlotUI != nullptr)
	{
		cpuFullName = mp_variablePlotUI->snapshotCpuFullName(cpuId);
	}
	if (cpuFullName.isEmpty())
	{
		return;
	}

	const int kValueColumn = 4;	// FCC-CPU / 变量名 / 类型 / 地址 / 值（U47 去掉勾选列后见 fillDynamicTableFromSamples）
	const int rows = qMin(m_currentReadDataGvInfoList.size(),
						  ui.dynamicAnalysisTableWidget->rowCount());

	for (int row = 0; row < rows; ++row)
	{
		const GVNameType &gv = m_currentReadDataGvInfoList.at(row);
		if (gv.m_cpuFullName != cpuFullName)
		{
			continue;
		}

		// 走绘图那份绑定取值，保证"表里的数"与"曲线上的点"是同一个源
		double value = 0.0;
		bool isGap = false;
		if (!mp_variablePlotUI->snapshotValue(cpuId, gv.m_varName, value, isGap))
		{
			continue;	// 未映射，或类型不支持（array / struct 占多槽且配置里没有元素类型）
		}

		// 整型原样显示；f32/f64 用有效数字（转 long long 会把小数抹掉）；
		// 缺口只做标记、不改数值 —— 03 §3.4.2 硬规则 3「缺口只记录不推测」
		const int vt = gv.m_elfVarProtocolInfo.m_typeInt;
		QString text = (vt == (int)SIT_TYPE_F32) ? QString::number(value, 'g', 7)
					 : (vt == (int)SIT_TYPE_F64) ? QString::number(value, 'g', 15)
					 : QString::number((qlonglong)value);
		if (isGap)
		{
			text += QString::fromLocal8Bit("（缺口）");
		}

		QTableWidgetItem *item = ui.dynamicAnalysisTableWidget->item(row, kValueColumn);
		if (item != nullptr && item->text() != text)
		{
			item->setText(text);
		}
	}
}

void SynchroDebugManagerUI::slotConfigDownloadResult(const QString &cpuFullName, bool success, int failReason, int lastFragNo)
{
	// 00c Step 7：结果回来时只报"落盘成功/失败"，"已生效"要等设备重新上电后的状态帧，
	// 不能由上位机推断（03 §3.2.4 判据）。
	if (success)
	{
		logCpuState(cpuFullName, QString::fromLocal8Bit("已落盘 · 待下电重上电"));

		/* S04：状态机进入"待下电重上电"。不喂这一口，后面 boot_seq 变化时
		   onBootSeqChanged() 什么也不做（它只从 AWAITING_REBOOT 转 ACTIVE）。 */
		m_dlState[cpuIdOf(cpuFullName)].onCommitResult(true);

		/* S04：让目标机开始周期上报 0x14 状态（U40 §五，mode=1）。
		   为什么下发成功才发：这个时刻起才需要"到底生效没有"的答案；
		   提前发对未实现 0x14 的目标机只是多一帧无效负载。 */
		if (CPURunControlManager *mgr = m_CPURunControlManagerMap.value(cpuFullName, nullptr))
		{
			mgr->requestDebugStatus(SIT_DBG_REQ_START);
			Log::info(QString::fromLocal8Bit("[状态] 下发成功，已请求 %1 上报 0x14").arg(cpuFullName));
		}
		/* S19（C-2）：本轮汇总里有这台就记“已落盘”并重算汇总；
		   不在汇总里（非本轮勾选的台）保持原来的单台文案。 */
		if (m_downloadAgg.contains(cpuFullName))
		{
			m_downloadAgg[cpuFullName].state = 2;
			refreshDownloadAggregateText();
		}
		else
		{
			emit signalConfigStatusChanged(QString::fromLocal8Bit("已落盘，待下电重上电"), 1);
		}

		/* R4（时机 4A）：常规配置下发成功（非清配置）且设置开启 → 预约自动记录 */
		const int doneCpuId = cpuIdOf(cpuFullName);
		const quint32 doneSeq = m_configSeqByCpu.value(doneCpuId, 0);
		const bool doneClear = (m_clearSeqByCpu.value(doneCpuId, 0) != 0
			&& m_clearSeqByCpu.value(doneCpuId, 0) == doneSeq);
		if (!doneClear && doneSeq != 0 && recordSettingAutoStartAfterDownload() && permHas(CapDataRecord))
		{
			if (!m_autoRecordArmed)
			{
				m_autoRecordArmed = true;
				appendFccLog(QString(), QString::fromLocal8Bit("[记录] 已开启自动记录，等待目标机重启配置生效后自动开始…"), 0,
					QString::fromLocal8Bit("数据记录"));
			}
			m_autoRecordTargetSeqs.insert(doneCpuId, doneSeq);
			quint32 baseValid = 0;
			if (CPURunControlManager *armMgr = cpuManagerById(doneCpuId))
			{
				quint32 tf = 0, gp = 0;
				if (armMgr->txPacketStats(tf, gp))
				{
					const quint32 mis = armMgr->txConfigMismatchCount();
					baseValid = (tf >= mis) ? (tf - mis) : 0;
				}
			}
			m_autoRecordBaselineValidFrames.insert(doneCpuId, baseValid);
		}
		return;
	}

	const QString reason = txFailReasonText(failReason);
	logCpuState(cpuFullName, QString::fromLocal8Bit("下发失败：%1").arg(reason));
	Log::warn(QString::fromLocal8Bit("[配置] %1 下发失败：%2（failReason=%3，最后片号=%4）")
		.arg(cpuFullName).arg(reason).arg(failReason).arg(lastFragNo));
	// S04：状态机记失败（后续 boot_seq 变化不会再误判成"已生效"）
	m_dlState[cpuIdOf(cpuFullName)].onTxFailed(failReason);
	/* S19（C-2）：同上 —— 在汇总里就记失败并重算，不在就维持单台文案 */
	if (m_downloadAgg.contains(cpuFullName))
	{
		m_downloadAgg[cpuFullName].state = 3;
		refreshDownloadAggregateText();
	}
	else
	{
		emit signalConfigStatusChanged(
			QString::fromLocal8Bit("下发失败：%1（%2）").arg(cpuFullName).arg(reason), 3);
	}

	// S07：只有"超时"类才记异常（NAK / NVM 失败 / CRC 轮次用尽是对端明确答复，不算超时）
	// 片号取 lastFragNo，正好回答"卡在第几片"
	if (failReason == int(TX_FAIL_FRAG_TIMEOUT) || failReason == int(TX_FAIL_COMMIT_TIMEOUT))
	{
		const bool isCommit = (failReason == int(TX_FAIL_COMMIT_TIMEOUT));
		const int cpuId = cpuIdOf(cpuFullName);
		m_exceptionLog.onDownloadTimeout(cpuId, uint32_t(lastFragNo), isCommit,
			quint64(QDateTime::currentMSecsSinceEpoch()));

		if (!m_exceptionLog.entries().empty())
		{
			writeExceptionLog(cpuFullName, m_exceptionLog.entries().back());
		}
	}
}

/* S04（A-2）：0x14 调试状态帧。
   四件事，顺序不能反：
     ① 先判"是否重新上电"（boot_seq 变化）—— 这是"已生效"的唯一依据（03 §3.2.4，
        ConfigDownloadState 的硬约束也是"ACTIVE 只由 boot_seq 变化触发"）
     ② 再用 config_seq 对本次下发的 seq —— 对不上就是"还在跑旧配置"，
        此时即使重启过也不能报已生效（这正是 S04 要抓的场景）
     ③ 填断点 k/m 与状态日志
     ④ 记上电次数/时间（F-11）
   状态帧是 1 Hz 周期上报的，所以所有"文案/日志"都必须按变化去重，否则界面每秒刷一次。 */
void SynchroDebugManagerUI::slotDebugStatus(const QString &cpuFullName, const DebugStatus &st)
{
	const int cpuId = st.cpuId;
	const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

	DbgStatusTrack &track = m_dbgTrack[cpuId];
	const bool firstSeen = !track.seen;
	const bool bootChanged = track.seen && (st.bootSeq != track.bootSeq);

	/* 首次收到状态帧写 **文件日志**：控制台的 [状态] 行只有开着界面才看得到，
	   排查"到底有没有收到 0x14"时 log.log 才是唯一可靠的证据。 */
	if (firstSeen)
	{
		Log::info(QString::fromLocal8Bit(
			"[状态] 首次收到 0x14（%1）：boot=%2 seq=%3 周期=%4 断点=%5/%6 状态=%7")
			.arg(cpuFullName).arg(st.bootSeq).arg(st.configSeq).arg(st.cycleCounter)
			.arg(st.bpUsed).arg(st.bpLimit)
			.arg(QString::fromLocal8Bit(dbgStateName(st.state))));
	}

	track.seen = true;
	track.lastStatusMs = nowMs;

	/* ① 上电序号 */
	if (bootChanged)
	{
		const quint32 oldBoot = track.bootSeq;
		track.bootSeq = st.bootSeq;
		track.announcedActive = false;		// 新上电：允许重新报一次"已生效"
		track.announcedMismatchSeq = 0;

		appendPowerOnRecord(cpuFullName, st);
		logCpuLine(cpuFullName, QString::fromLocal8Bit(
			"[状态] 检测到重新上电：上电序号 %1 → %2").arg(oldBoot).arg(st.bootSeq), 0);
	}
	else if (firstSeen)
	{
		track.bootSeq = st.bootSeq;
		appendPowerOnRecord(cpuFullName, st);	// 本次上电首次被发现，同样留一行
	}

	track.configSeq = st.configSeq;

	/* ② 配置序号：**只在观察到重新上电之后**才判。
	   下发成功后设备本来还在跑旧配置（要下电重上电才换），这时候报"旧配置"只会吓人；
	   真正的异常是"重启了却仍是旧 seq"（写 Flash 没成功 / 引导没读新块）。
	   wantSeq==0 表示本轮没给这台下发过，比了没意义。 */
	const quint32 wantSeq = m_configSeqByCpu.value(cpuId, 0);
	const quint32 clearSeq = m_clearSeqByCpu.value(cpuId, 0);
	const bool isClearMode = (clearSeq != 0u && wantSeq == clearSeq && st.configSeq == clearSeq);
	if (wantSeq != 0 && bootChanged)
	{
		if (st.configSeq == wantSeq)
		{
			if (!track.announcedActive)
			{
				track.announcedActive = true;
				track.announcedMismatchSeq = 0;

				/* 状态机的唯一"转 ACTIVE"入口 —— 不是上位机自己推断的 */
				m_dlState[cpuId].onBootSeqChanged();

				if (isClearMode)
				{
					logCpuLine(cpuFullName, QString::fromLocal8Bit(
						"[状态] 测试已结束，目标机已恢复正常态（空配置 seq=%1，0 断点，SAFE_MODE）")
						.arg(st.configSeq), 0);
					Log::info(QString::fromLocal8Bit("[状态] %1 已恢复正常态（空配置 seq=%2，boot=%3）")
						.arg(cpuFullName).arg(st.configSeq).arg(st.bootSeq));
				}
				else
				{
					logCpuLine(cpuFullName, QString::fromLocal8Bit(
						"[状态] 配置已生效（seq=%1，下发状态机=%2，上电 %3 拍）")
						.arg(st.configSeq)
						.arg(QString::fromLocal8Bit(m_dlState[cpuId].stateName()))
						.arg(st.cycleCounter), 0);
					Log::info(QString::fromLocal8Bit("[状态] %1 配置已生效（seq=%2，boot=%3）")
						.arg(cpuFullName).arg(st.configSeq).arg(st.bootSeq));
				}
				refreshActiveAggregate();

				/* R4（时机 4A 主路径）：预约期间任一目标 CPU 重启且新配置生效 → 静默自动开始记录 */
				if (!isClearMode && m_autoRecordArmed
					&& m_autoRecordTargetSeqs.contains(cpuId)
					&& m_autoRecordTargetSeqs.value(cpuId) == st.configSeq)
				{
					tryFireAutoRecord(cpuFullName);
				}
			}
		}
		else if (track.announcedMismatchSeq != st.configSeq)
		{
			track.announcedMismatchSeq = st.configSeq;
			track.announcedActive = false;
			m_dlState[cpuId].onConfigMismatch();

			logCpuLine(cpuFullName, QString::fromLocal8Bit(
				"[状态] 重启后仍是旧配置（设备 seq=%1，本次下发 seq=%2）—— 检查写 Flash 与引导")
				.arg(st.configSeq).arg(wantSeq), 2);
			emit signalConfigStatusChanged(
				QString::fromLocal8Bit("设备重启后仍是旧配置（%1 · seq=%2）")
					.arg(cpuFullName).arg(st.configSeq), 3);
		}
	}

	/* ③ 断点登记 k/m（0xFF = 不适用，界面显示"不适用（插桩）"而不是"未上报"） */
	emit signalBreakpointsChanged(dbgBpApplicable(st.bpLimit) ? int(st.bpUsed) : 0,
								  dbgBpApplicable(st.bpLimit) ? int(st.bpLimit) : -1);

	/* ④ 状态/标志变化才留痕（1 Hz 全打会把控制台刷满） */
	if (firstSeen || st.state != track.lastState || st.flags != track.lastFlags)
	{
		const bool expectedNormalSafe = isClearMode && (st.state == SIT_DBG_STATE_SAFE_MODE);
		int logLevel = 0;
		if (st.state == SIT_DBG_STATE_FAULT || (st.state == SIT_DBG_STATE_SAFE_MODE && !expectedNormalSafe))
			logLevel = 2;
		else if (st.state == SIT_DBG_STATE_DEGRADED)
			logLevel = 1;

		logCpuLine(cpuFullName, QString::fromLocal8Bit("[状态] %1 · %2")
			.arg(QString::fromLocal8Bit(dbgStateName(st.state)))
			.arg(QString::fromLocal8Bit(dbgFlagsText(st.flags).c_str())), logLevel);

		if (firstSeen || st.state != track.lastState)
		{
			if (st.state == SIT_DBG_STATE_FAULT)
			{
				emit signalConfigStatusChanged(
					QString::fromLocal8Bit("设备故障 FAULT（%1）").arg(cpuFullName), 3);
			}
			else if (st.state == SIT_DBG_STATE_SAFE_MODE && !expectedNormalSafe)
			{
				emit signalConfigStatusChanged(
					QString::fromLocal8Bit("设备处于安全模式（%1）").arg(cpuFullName), 3);
			}
		}
		track.lastState = st.state;
		track.lastFlags = st.flags;
	}

	/* ⑤ 降级细节：哪几个程序点没登记上 / 一直漏命中（只在掩码变化时打） */
	if (st.unregMask != 0 && st.unregMask != track.lastUnregMask)
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("[状态] 未登记程序点：%1（断点资源不足）")
			.arg(dbgMaskText(st.unregMask)), 1);
	}
	track.lastUnregMask = st.unregMask;

	if (st.missMask != 0 && st.missMask != track.lastMissMask)
	{
		logCpuLine(cpuFullName, QString::fromLocal8Bit("[状态] 持续漏命中：%1（已移出期望集合）")
			.arg(dbgMaskText(st.missMask)), 1);
	}
	track.lastMissMask = st.missMask;
}

/* S04：掩码按位展开成程序点编号 + 描述。
   描述取自 PlatformProfile（业主自己填的"表决前/输出前"），查不到就只给编号 —— 
   宁可少显示，也不要编一个名字出来。 */
QString SynchroDebugManagerUI::dbgMaskText(quint16 mask) const
{
	QStringList parts;

	for (int bit = 0; bit < 16; ++bit)
	{
		if ((mask & (quint16(1) << bit)) == 0)
		{
			continue;
		}

		QString label = QString::number(bit);

		if (mp_debugConfigUI != nullptr)
		{
			const PlatformProfile &profile = mp_debugConfigUI->platformProfile();
			for (size_t i = 0; i < profile.points.size(); ++i)
			{
				if (int(profile.points[i].ppId) != bit || profile.points[i].desc.empty())
				{
					continue;
				}
				/* desc 来自 XML → UTF-8，用 fromUtf8（与"源码字面量用 fromLocal8Bit"分开） */
				label = QString::fromLocal8Bit("%1(%2)")
					.arg(bit)
					.arg(QString::fromUtf8(profile.points[i].desc.c_str()));
				break;
			}
		}

		parts << label;
	}

	return parts.isEmpty() ? QString::fromLocal8Bit("无") : parts.join(QString::fromLatin1(", "));
}

/* S04：已生效台数汇总。
   6 台各自发一次"已生效（FCCxCPUy）"会让状态条在台名之间来回跳（C-2 的老问题），
   所以这里只报两个单调量：已生效台数 / 本轮下发台数。单台的细节在各自控制台里。 */
void SynchroDebugManagerUI::refreshActiveAggregate()
{
	if (m_configSeqByCpu.isEmpty())
	{
		return;
	}

	int total = 0;
	int active = 0;
	quint32 seqShown = 0;

	for (QMap<int, quint32>::const_iterator it = m_configSeqByCpu.constBegin();
		 it != m_configSeqByCpu.constEnd(); ++it)
	{
		++total;
		const DbgStatusTrack track = m_dbgTrack.value(it.key());
		if (track.announcedActive)
		{
			++active;
			seqShown = it.value();
		}
	}

	if (active == total)
	{
		emit signalConfigStatusChanged(
			QString::fromLocal8Bit("已生效 %1/%2 台（seq=%3）").arg(active).arg(total).arg(seqShown), 2);
	}
	else
	{
		emit signalConfigStatusChanged(
			QString::fromLocal8Bit("待下电重上电（已生效 %1/%2 台）").arg(active).arg(total), 1);
	}
}

/* S04：上电记录落盘（F-11 要的是"可追溯"，不是"目标机自报"）。
   目标机只有单调的 boot_seq 与上电起算拍数，墙钟时间取上位机的。
   追加写 CSV：一行一次上电，方便直接丢进 Excel 对账。 */
void SynchroDebugManagerUI::appendPowerOnRecord(const QString &cpuFullName, const DebugStatus &st)
{
	const QString dir = recordSettingRootDir();	// D3：上电记录跟随记录根目录设置
	QDir().mkpath(dir);

	const QString path = dir + "/PowerOnLog.csv";
	const bool needHeader = !QFile::exists(path);

	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
	{
		Log::warn(QString::fromLocal8Bit("[状态] 上电记录写不进去：%1（%2）")
			.arg(path).arg(file.errorString()));
		return;
	}

	QTextStream ts(&file);
#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
	ts.setCodec("UTF-8");
#endif

	if (needHeader)
	{
		ts << QString::fromLocal8Bit("时间,CPU,上电序号,生效配置seq,上电起算周期,控制周期内状态\n");
	}

	ts << QDateTime::currentDateTime().toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss")) << ","
	   << cpuFullName << ","
	   << st.bootSeq << ","
	   << st.configSeq << ","
	   << st.cycleCounter << ","
	   << QString::fromLocal8Bit(dbgStateName(st.state)) << "\n";
	file.close();
}



/* S19（C-2）：把逐台进度汇总成一条文案再发状态条。

	为什么不在进度回调里直接拼：6 台并行时"当前是哪台"每秒都在变，
	照原样拼出来的字读不出整体进度。这里改成只看两个单调量：
	  · 已完成台数 / 总台数
	  · 已发片数 / 总片数（各台 fragCnt 已知时才给分母，否则只报已发片数）
	两个数都只增不减，所以文案不会来回跳。 */
void SynchroDebugManagerUI::refreshDownloadAggregateText()
{
	if (m_downloadAgg.isEmpty())
	{
		return;
	}

	const int total = (m_downloadTargetCount > 0) ? m_downloadTargetCount : m_downloadAgg.size();
	int done = 0;
	int failedCnt = 0;
	int running = 0;
	int fragDone = 0;
	int fragTotal = 0;
	bool allFragKnown = true;
	QString failedList;

	for (QMap<QString, DownloadAgg>::const_iterator it = m_downloadAgg.constBegin();
		 it != m_downloadAgg.constEnd(); ++it)
	{
		const DownloadAgg &a = it.value();
		fragDone += a.fragNo;
		fragTotal += a.fragCnt;

		switch (a.state)
		{
		case 2:
			++done;
			break;
		case 3:
			++failedCnt;
			if (!failedList.isEmpty())
			{
				failedList += QString::fromLocal8Bit("、");
			}
			failedList += it.key();
			break;
		default:
			++running;
			if (a.fragCnt <= 0)
			{
				allFragKnown = false;	// 还没上报过首片，分母不全
			}
			break;
		}
	}

	QString text;
	int level = 4;	// 黄：下发中
	if (running > 0)
	{
		text = QString::fromLocal8Bit("下发中 %1/%2 台完成").arg(done).arg(total);
		if (fragTotal > 0)
		{
			text += allFragKnown
				? QString::fromLocal8Bit("（%1/%2 片）").arg(fragDone).arg(fragTotal)
				: QString::fromLocal8Bit("（已发 %1 片）").arg(fragDone);
		}
	}
	else if (failedCnt == 0)
	{
		text = QString::fromLocal8Bit("已落盘 %1 台，待下电重上电").arg(done);
		level = 1;	// 橙：已落盘待生效（与单台文案同色）
	}
	else
	{
		text = QString::fromLocal8Bit("下发结束：成功 %1 台，失败 %2 台（%3）")
			.arg(done).arg(failedCnt).arg(failedList);
		level = 3;	// 红
	}

	if (text == m_lastDownloadProgressText)
	{
		return;
	}
	m_lastDownloadProgressText = text;
	emit signalConfigStatusChanged(text, level);
}

void SynchroDebugManagerUI::slotConfigDownloadProgress(const QString &cpuFullName, int fragNo, int fragCnt)
{
	if (fragCnt <= 0)
	{
		return;
	}

	/* S19（C-2）：不在本轮勾选名单里（例如别处发起的单台下发），
	   退回原来的单台文案，不能吞掉进度。 */
	if (!m_downloadAgg.contains(cpuFullName))
	{
		const QString single = QString::fromLocal8Bit("下发中 %1（%2/%3 片）")
			.arg(cpuFullName).arg(fragNo).arg(fragCnt);
		if (single != m_lastDownloadProgressText)
		{
			m_lastDownloadProgressText = single;
			emit signalConfigStatusChanged(single, 4);
		}
		return;
	}

	DownloadAgg &agg = m_downloadAgg[cpuFullName];
	agg.state = 1;
	agg.fragNo = fragNo;
	agg.fragCnt = fragCnt;

	/* 分片进度进该台自己的控制台，但只打里程碑（25% / 50% / 75% / 发完）。
	   逐片打不行：50 ms 一拍，12 片不到 1 秒就 12 行，会把失败原因顶出可见区。
	   loggedPct 是每台一个游标 —— 停等重传会把同一片再报一遍，没有它就会重复打。 */
	{
		int pct = (fragCnt > 0) ? int((qint64(fragNo) * 100) / fragCnt) : 0;
		if (pct > 100)
		{
			pct = 100;
		}

		/* 100% 单独处理：分片总数只有 1 片时，首拍就是 100%，
		   若先走里程碑循环会打出一行假的“75%”。 */
		if (pct >= 100)
		{
			if (agg.loggedPct < 100)
			{
				agg.loggedPct = 100;
				/* 到 100% 只说明分片发完，整包回执还没回来 —— 别写成「已落盘」 */
				logCpuState(cpuFullName, QString::fromLocal8Bit("分片发完（%1/%2 片），等整包回执")
					.arg(fragNo).arg(fragCnt));
			}
		}
		else
		{
			static const int kMarks[3] = { 25, 50, 75 };
			for (int i = 0; i < 3; ++i)
			{
				if (pct >= kMarks[i] && agg.loggedPct < kMarks[i])
				{
					agg.loggedPct = kMarks[i];
					logCpuState(cpuFullName, QString::fromLocal8Bit("分片进度 %1%（%2/%3 片）")
						.arg(kMarks[i]).arg(fragNo).arg(fragCnt));
					break;
				}
			}
		}
	}

	refreshDownloadAggregateText();
}
