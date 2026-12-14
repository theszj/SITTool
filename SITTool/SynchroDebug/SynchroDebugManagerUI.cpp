#include <QElapsedTimer>
#include <QDateTime>	// S05：状态条时间显示 / 收包时刻判定
// S09：数据桥（读槽位值做记录）+ 存盘（目录、二进制文件、record.json）
#include "../data/debugconfig/DebugDataBus.h"
#include "../data/debugconfig/RunParams.h"	// A-5：回传中断阈值可配
#include "../data/PermissionGate.h"	// S13：四级角色能力矩阵
#include "../data/TxVarDataSource.h"		// S10：实时数据源（VarDataSource 实现）
#include "../data/ReplayVarDataSource.h"	// S10：回放数据源
#include "../DebugConfigUI/TimeAlignDialog.h"	// S11：离线对齐对话框
#include <QDir>
#include <QFile>
#include <QFileDialog>						// S10：回放选文件
#include <QFileInfo>						// S10：从文件名推断 CPU
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include <QStringListModel>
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
#include "./TestRunControlUI/OneClickStructureUI.h"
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
		OneClickStructureUI structureUI;
		if (structureUI.exec())
		{
			QStringList cpuNameList;
			structureUI.getStructureCpuNameList(cpuNameList);

			for (int i = 0; i < cpuNameList.size(); i++)
			{
				const QString &cpuName = cpuNameList.at(i);
				if (m_CPURunControlManagerMap.contains(cpuName))
				{
					CPURunControlManager * cpuRunControlManager = m_CPURunControlManagerMap[cpuName];

					//获取当前cpu对应的elf地址中的elf文件名
					QString elfDirPath = gp_dataManager->m_elfDirMap[cpuName];
					QStringList elfNameList;
					QDirIterator it(elfDirPath, QStringList() << "*.elf", QDir::Files);
					while (it.hasNext())
					{
						it.next();
						elfNameList.append(it.fileName());
					}

					QString result = "ELFStructure:" + elfNameList.join(",");

					cpuRunControlManager->sendSystemCmd(CmdStructure, 0, 0, 0, result);
				}
			}
		}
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
	connect(ui.previewGotoConfigBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotGotoDebugConfigPage);
	connect(ui.stopBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);
	connect(ui.resetBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);
	connect(ui.resetAndStopBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);	
	// S08: 故障复位（DIF_FAIL_RESET）
	connect(ui.resetFailBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);

	connect(ui.choiceariableVBtn, &QPushButton::clicked, this, &SynchroDebugManagerUI::slotButtonClicked);	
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

	//配置界面
	for (int i = 0; i < m_fccConfigUIInfoList.size(); i++)
	{
		FccConfigUIInfo fccUIInfo = m_fccConfigUIInfoList.at(i);

		// 界面分组固定 4 个（FCC1/FCC2/FCC3/BFCC），而 fccNameList 的长度取决于配置文件里实际配了几台 FCC，
		// 两者可能不一致（只配 3 台 / 某台被跳过 / 配置文件解析失败时为空）。
		// 必须"先判边界再取值"：QList::at() 越界在 Debug 版直接断言崩溃，在 Release 版读到脏数据。
		if (i < fccNameList.size() && !fccNameList.at(i).isEmpty())
		{
			const QString &fccName = fccNameList.at(i);
			fccUIInfo.box->setTitle(fccName);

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
 * 构型状态按钮：灰 = 单独构型 / 绿 = 取消构型状态 / 红 = 重新构型
 *
 * 为什么绿色只能"取消状态"：协议里没有"取消构型"命令（0x08 只有下发名单），
 * 目标机收到什么就构什么。这里复位的是上位机的状态与"已构型"清单，
 * 目标机已加载的配置保留 —— 日志里会明确写清，避免被当成"已让目标机退出构型"。
 * ------------------------------------------------------------------ */

void SynchroDebugManagerUI::bindStructureButtons()
{
	m_structBtnCpu.clear();
	m_cpuStructState.clear();

	for (int i = 0; i < m_fccConfigUIInfoList.size(); ++i)
	{
		const FccConfigUIInfo &info = m_fccConfigUIInfoList.at(i);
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
		tip = QString::fromLocal8Bit("已构型：点击取消构型状态（仅上位机；目标机配置保留）");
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
	m_cpuStructState.insert(cpuFullName, CpuStructNone);
	gp_dataManager->m_cpuStructureStatusMap[cpuFullName] = false;
	applyStructureState(cpuFullName);

	logCpuLine(cpuFullName, QString::fromLocal8Bit(
				   "已取消构型状态（仅上位机；协议无取消命令，目标机已加载的配置保留）"), 1);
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

void SynchroDebugManagerUI::slotConfigDownloadClicked()
{
	// S13：下发属于测试配置动作，检验角色不可用
	if (!permAllow(CapConfigDownload, QString::fromLocal8Bit("配置下发")))
	{
		return;
	}

	// 00c Step 5：先选目标 CPU（默认全选 6 台；BFCC 不参与以太网，不列出、不要勾选）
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
		QMessageBox::information(this, QString::fromLocal8Bit("配置下发"),
			QString::fromLocal8Bit("没有可下发的 CPU（BFCC 不参与以太网）。"));
		return;
	}
	std::sort(candidates.begin(), candidates.end());

	QDialog dlg(this);
	dlg.setWindowTitle(QString::fromLocal8Bit("配置下发"));
	QVBoxLayout *dlgLayout = new QVBoxLayout(&dlg);
	dlgLayout->addWidget(new QLabel(QString::fromLocal8Bit("选择要下发的 CPU（默认全选）："), &dlg));

	QList<QCheckBox *> boxes;
	for (int i = 0; i < candidates.size(); ++i)
	{
		QCheckBox *box = new QCheckBox(candidates.at(i), &dlg);
		box->setChecked(true);		// 默认全选
		dlgLayout->addWidget(box);
		boxes << box;
	}

	QHBoxLayout *btnLayout = new QHBoxLayout();
	QPushButton *btnAll = new QPushButton(QString::fromLocal8Bit("全选"), &dlg);
	QPushButton *btnNone = new QPushButton(QString::fromLocal8Bit("全不选"), &dlg);
	QPushButton *btnOk = new QPushButton(QString::fromLocal8Bit("下发"), &dlg);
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
		return;
	}

	QStringList targets;
	for (int i = 0; i < boxes.size(); ++i)
	{
		if (boxes.at(i)->isChecked())
		{
			targets << boxes.at(i)->text();
		}
	}
	if (targets.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("配置下发"),
			QString::fromLocal8Bit("请至少选择一台 CPU。"));
		return;
	}

	// 00c Step 7：逐台编译 + 真下发。
	// 顺序必须是"先注入组表、再启动分片下发"——组表不进，回传解析会整帧丢弃。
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

void SynchroDebugManagerUI::appendFccLog(const QString &fccName, const QString &text, int logState)
{
	if (fccName.isEmpty())
	{
		// 设备级消息（初始化失败、读回不可用）：所有 FCC 控制台各打一条
		QMap<QString, LogUI *>::const_iterator it;
		for (it = gp_dataManager->mp_LogUIMap.constBegin();
			 it != gp_dataManager->mp_LogUIMap.constEnd(); ++it)
		{
			if (it.value() != nullptr)
			{
				it.value()->appendLogText(text, QString::fromLocal8Bit("离散量"), logState);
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

void SynchroDebugManagerUI::startRecording()
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("开始记录")))
	{
		return;
	}

	if (m_recording)
	{
		return;
	}

	if (m_recordSlotsByCpu.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit(
				"还没有下发过配置，不知道要记录哪些槽位。\n\n"
				"请先「配置下发」，设备下电重上电后再开始记录。"));
		return;
	}

	// 03 §3.4.2 硬规则 4：设备还在跑旧配置时禁止存盘
	QStringList stale;
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		CPURunControlManager *mgr = cpuManagerById(it.key());
		if (mgr != nullptr && mgr->txConfigMismatchCount() > 0)
		{
			stale << m_cpuFullNameById.value(it.key(), QString::number(it.key()));
		}
	}
	if (!stale.isEmpty())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit(
				"设备配置未生效（配置序号不一致）：%1\n\n"
				"此时回传数据里的槽位含义还是旧配置，记录下来的数据不可用。\n"
				"请先下电重新上电，等顶部状态条转为「配置已生效」后再记录。").arg(stale.join(QString::fromLatin1(","))));
		return;
	}

	const QString base = QString::fromLatin1("%1/record").arg(ApplicationTools::getConfigPath());
	const QString stamp = QDateTime::currentDateTime().toString(QString::fromLatin1("yyyyMMdd-HHmmss"));
	const QString dir = QString::fromLatin1("%1/%2").arg(base, stamp);

	if (!QDir().mkpath(dir))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("数据记录"),
			QString::fromLocal8Bit("创建记录目录失败：%1").arg(dir));
		return;
	}

	m_recorders.clear();
	for (QMap<int, QVector<quint16>>::const_iterator it = m_recordSlotsByCpu.constBegin();
		 it != m_recordSlotsByCpu.constEnd(); ++it)
	{
		m_recorders.insert(it.key(), DebugRecorder());
	}

	m_recordDir = dir;
	m_recordTimeText = QDateTime::currentDateTime().toString(Qt::ISODate);
	m_recording = true;

	appendFccLog(QString(), QString::fromLocal8Bit("[记录] 开始记录 → %1").arg(dir), 0);
}

void SynchroDebugManagerUI::stopRecording()
{
	if (!permAllow(CapDataRecord, QString::fromLocal8Bit("停止记录")))
	{
		return;
	}

	if (!m_recording)
	{
		return;
	}
	m_recording = false;

	if (m_recordDir.isEmpty())
	{
		return;
	}

	QJsonArray cpuArray;
	int totalEntries = 0;
	QStringList verifyFailed;

	for (QMap<int, DebugRecorder>::const_iterator it = m_recorders.constBegin();
		 it != m_recorders.constEnd(); ++it)
	{
		const int cpuId = it.key();
		const DebugRecorder &rec = it.value();
		const QString cpuName = m_cpuFullNameById.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId));
		const QString binPath = QString::fromLatin1("%1/%2.bin").arg(m_recordDir, cpuName);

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

		totalEntries += int(rec.count());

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

		cpuArray.append(c);
	}

	QJsonObject root;
	root.insert(QString::fromLatin1("recordTime"), m_recordTimeText);
	root.insert(QString::fromLatin1("software"), QString::fromLocal8Bit("综合监控设备软件V1.0"));
	root.insert(QString::fromLatin1("totalEntries"), totalEntries);
	root.insert(QString::fromLatin1("cpus"), cpuArray);

	QFile jsonFile(QString::fromLatin1("%1/record.json").arg(m_recordDir));
	if (jsonFile.open(QIODevice::WriteOnly))
	{
		jsonFile.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
		jsonFile.close();
	}

	QString msg = QString::fromLocal8Bit("[记录] 结束：共 %1 条，目录 %2")
		.arg(totalEntries).arg(m_recordDir);
	if (!verifyFailed.isEmpty())
	{
		msg += QString::fromLocal8Bit("；自检未通过：%1").arg(verifyFailed.join(QString::fromLatin1(",")));
	}
	appendFccLog(QString(), msg, verifyFailed.isEmpty() ? 0 : 2);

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

	int written = 0;
	for (QMap<int, DebugRecorder>::const_iterator it = m_recorders.constBegin();
		 it != m_recorders.constEnd(); ++it)
	{
		const int cpuId = it.key();
		const QString cpuName = m_cpuFullNameById.value(cpuId, QString::fromLatin1("CPU%1").arg(cpuId));

		// toCsv 按 slot 直接索引变量名数组，所以数组要按"最大槽位 + 1"开
		const QHash<quint16, QString> slotVar = m_slotVarNameByCpu.value(cpuId);
		quint16 maxSlot = 0;
		for (QHash<quint16, QString>::const_iterator vit = slotVar.constBegin();
			 vit != slotVar.constEnd(); ++vit)
		{
			if (vit.key() > maxSlot)
			{
				maxSlot = vit.key();
			}
		}

		std::vector<std::string> varNames(size_t(maxSlot) + 1);
		for (QHash<quint16, QString>::const_iterator vit = slotVar.constBegin();
			 vit != slotVar.constEnd(); ++vit)
		{
			varNames[size_t(vit.key())] = vit.value().toStdString();
		}

		const std::string csv = it.value().toCsv(varNames);
		QFile f(QString::fromLatin1("%1/%2.csv").arg(m_recordDir, cpuName));
		if (!f.open(QIODevice::WriteOnly))
		{
			continue;
		}
		f.write(csv.data(), qint64(csv.size()));
		f.close();
		++written;
	}

	appendFccLog(QString(), QString::fromLocal8Bit("[记录] 导出 CSV %1 个 → %2")
		.arg(written).arg(m_recordDir), 0);
}

/* ==================== S10：回放 ==================== */

void SynchroDebugManagerUI::loadReplay()
{
	if (!permAllow(CapDataView, QString::fromLocal8Bit("加载回放")))
	{
		return;
	}

	if (m_replaying)
	{
		stopReplay();
	}

	if (m_recording)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("正在记录数据，请先停止记录再回放。"));
		return;
	}

	// 选 .bin 文件（默认路径在 configs/record/ 下）
	const QString base = QString::fromLatin1("%1/record").arg(ApplicationTools::getConfigPath());
	const QString binPath = QFileDialog::getOpenFileName(this,
		QString::fromLocal8Bit("选择录制文件"), base,
		QString::fromLocal8Bit("录制文件 (*.bin);;所有文件 (*)"));
	if (binPath.isEmpty())
	{
		return;
	}

	if (!m_replaySource.loadFromFile(binPath.toLocal8Bit().constData()))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("回放"),
			QString::fromLocal8Bit("加载录制文件失败（格式不正确或文件损坏）：\n%1").arg(binPath));
		return;
	}

	// 从文件名推断 cpuId（FCC1CPU1.bin → 匹配 m_cpuFullNameById）
	const QString cpuName = QFileInfo(binPath).completeBaseName();
	int cpuId = -1;
	for (QMap<int, QString>::const_iterator it = m_cpuFullNameById.constBegin();
		 it != m_cpuFullNameById.constEnd(); ++it)
	{
		if (it.value() == cpuName)
		{
			cpuId = it.key();
			break;
		}
	}
	if (cpuId < 0)
	{
		// 文件名不匹配任何已知 CPU，尝试从 record.json 同目录找
		cpuId = 0;	// 默认用 0
	}

	// 保存当前绑定，换上回放数据源 —— 只换匹配的那台 CPU（.bin 是一台一个文件）
	m_savedBindings.clear();
	if (mp_variablePlotUI != nullptr && cpuId >= 0)
	{
		VarDataSource *old = mp_variablePlotUI->swapSnapshotSource(cpuId, &m_replaySource);
		if (old != nullptr)
		{
			SavedBinding sb;
			sb.cpuFullName = cpuName;
			sb.source = old;
			m_savedBindings.insert(cpuId, sb);
		}
	}
	m_replayCpuId = cpuId;

	// 设置回放
	m_replaying = true;
	m_replayPlaying = true;
	m_replayTimeSec = 0.0;
	m_replaySpeed = 1;

	if (mp_variablePlotUI != nullptr)
	{
		mp_variablePlotUI->setReplayMode(true);
		mp_variablePlotUI->setReplayTime(0.0);
	}

	// 建定时器（20 ms 一步 = 50 Hz，与实时快照同频率）
	if (mp_replayTimer == nullptr)
	{
		mp_replayTimer = new QTimer(this);
		connect(mp_replayTimer, &QTimer::timeout, this, [this]() {
			if (!m_replaying || !m_replayPlaying) return;

			if (!m_replaySource.stepForward())
			{
				// 到末尾，暂停
				m_replayPlaying = false;
				if (mp_replayTimer != nullptr) mp_replayTimer->stop();
				appendFccLog(QString(), QString::fromLocal8Bit("[回放] 到达末尾，已暂停"), 0);
				return;
			}

			// 每步 20 ms 录制间隔 → 回放时间步进 0.02 s（按倍速缩放实际定时器间隔）
			m_replayTimeSec += 0.02;

			if (mp_variablePlotUI != nullptr)
			{
				mp_variablePlotUI->setReplayTime(m_replayTimeSec);
				// 手动触发绘图刷新（回放不走 signalDataSnapshotPushed，避免触发记录/动态表）
				mp_variablePlotUI->slotSnapshotPushed(m_replayCpuId, 1);
			}
		});
	}
	mp_replayTimer->start(20 / m_replaySpeed);

	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 加载 %1（%2 条，%3 步）")
		.arg(binPath).arg(m_replaySource.totalEntries()).arg(m_replaySource.totalSteps()), 0);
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
		if (mp_replayTimer != nullptr)
		{
			mp_replayTimer->start(20 / m_replaySpeed);
		}
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 继续播放"), 0);
	}
	else
	{
		if (mp_replayTimer != nullptr)
		{
			mp_replayTimer->stop();
		}
		appendFccLog(QString(), QString::fromLocal8Bit("[回放] 暂停"), 0);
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
		return;
	}

	if (mp_replayTimer != nullptr)
	{
		mp_replayTimer->stop();
	}

	// 恢复实时数据源
	if (mp_variablePlotUI != nullptr)
	{
		for (QMap<int, SavedBinding>::const_iterator it = m_savedBindings.constBegin();
			 it != m_savedBindings.constEnd(); ++it)
		{
			mp_variablePlotUI->swapSnapshotSource(it.key(), it.value().source);
		}
		mp_variablePlotUI->setReplayMode(false);
	}
	m_savedBindings.clear();

	m_replaying = false;
	m_replayPlaying = false;
	m_replayTimeSec = 0.0;
	m_replaySource.clear();

	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 停止，恢复实时数据源"), 0);
}

void SynchroDebugManagerUI::setReplaySpeed(int speed)
{
	if (speed < 1) speed = 1;
	if (speed > 8) speed = 8;
	m_replaySpeed = speed;

	if (m_replaying && m_replayPlaying && mp_replayTimer != nullptr)
	{
		mp_replayTimer->start(20 / m_replaySpeed);
	}
	appendFccLog(QString(), QString::fromLocal8Bit("[回放] 倍速 %1×").arg(speed), 0);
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
	if (m_replaying)
	{
		stopReplay();
	}

	TimeAlignDialog dlg(this);
	dlg.exec();
}

void SynchroDebugManagerUI::slotRefreshDynamicTableValues(int cpuId, quint32 dirtyCount)
{
	Q_UNUSED(dirtyCount);

	if (mp_variablePlotUI == nullptr)
	{
		return;
	}

	// cpuId → CPU 全名：只登记过下发成功的 CPU，没下发过的直接返回（表里也不会有它的值）
	const QString cpuFullName = m_cpuFullNameById.value(cpuId);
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

				logCpuLine(cpuFullName, QString::fromLocal8Bit(
					"[状态] 配置已生效（seq=%1，下发状态机=%2，上电 %3 拍）")
					.arg(st.configSeq)
					.arg(QString::fromLocal8Bit(m_dlState[cpuId].stateName()))
					.arg(st.cycleCounter), 0);
				Log::info(QString::fromLocal8Bit("[状态] %1 配置已生效（seq=%2，boot=%3）")
					.arg(cpuFullName).arg(st.configSeq).arg(st.bootSeq));
				refreshActiveAggregate();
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
		logCpuLine(cpuFullName, QString::fromLocal8Bit("[状态] %1 · %2")
			.arg(QString::fromLocal8Bit(dbgStateName(st.state)))
			.arg(QString::fromLocal8Bit(dbgFlagsText(st.flags).c_str())), 0);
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
	const QString dir = QString("%1/record").arg(ApplicationTools::getConfigPath());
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
