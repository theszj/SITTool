#include <qapplication.h>
#include <QVBoxLayout>
#include <QSplitter>
#include <QFile>
#include <QFrame>
#include <QFont>
#include <QTimer>

#include "SITTool.h"
#include "data/PermissionGate.h"	// S13：四级角色能力矩阵

#include "LogUI/LogUI.h"
#include "UI/DockWidget/MainTabUI.h"
#include "SynchroDebug/SynchroDebugManagerUI.h"
#include "DebugConfigUI/DebugConfigUI.h"
#include "DebugConfigUI/DcPreviewPanel.h"
#include "DebugConfigUI/DeviceStatusBar.h"
#include "data/debugconfig/DebugConfigXmlIO.h"
#include "data/debugconfig/RunParams.h"	// A-5：运行参数（超时阈值）可配
#include "UserInUI/UserManageUI.h"	// S18 权限管理页


namespace
{
	/* A-5：读 configs/RunParams.xml → 进程级当前值。
	   · 文件不存在：首次安装的正常情况，按出厂默认跑，不记 WARN
	   · 打不开 / 解析失败：按出厂默认跑，**记 WARN** ——
	     "改了配置但其实没生效"是最难查的一类问题，必须留痕迹
	   · 值越界：钳到边界并逐条记 WARN，不静默改数
	   末尾固定打一条 INFO 带生效值：现场靠它确认"我改的那个数到底吃进去没有"。 */
	void loadRunParamsFromConfig()
	{
		RunParamsValues values = rpDefaults();
		QString source = QString::fromLocal8Bit("出厂默认（未找到文件）");

		const QString path = QString("%1/RunParams.xml").arg(ApplicationTools::getConfigPath());
		QFile file(path);

		if (file.exists())
		{
			if (!file.open(QIODevice::ReadOnly))
			{
				source = QString::fromLocal8Bit("出厂默认（打不开，见 WARN）");
				Log::warn(QString::fromLocal8Bit("[运行参数] 打不开 %1：%2")
					.arg(path).arg(file.errorString()));
			}
			else
			{
				const QByteArray raw = file.readAll();
				file.close();

				std::string error;
				if (!rpParse(raw.toStdString(), values, error))
				{
					values = rpDefaults();
					source = QString::fromLocal8Bit("出厂默认（解析失败，见 WARN）");
					Log::warn(QString::fromLocal8Bit("[运行参数] %1 解析失败：%2")
						.arg(path).arg(QString::fromLocal8Bit(error.c_str())));
				}
				else
				{
					std::vector<std::string> notes;
					values = rpClamp(values, &notes);
					source = QString::fromLocal8Bit("configs/RunParams.xml");
					for (size_t i = 0; i < notes.size(); ++i)
					{
						Log::warn(QString::fromLocal8Bit("[运行参数] %1")
							.arg(QString::fromLocal8Bit(notes[i].c_str())));
					}
				}
			}
		}

		rpSetCurrent(values);

		Log::info(QString::fromLocal8Bit(
			"[运行参数] 下发超时 分片 %1 ms / 整包 %2 ms，回传中断 %3 ms（来源：%4）")
			.arg(values.fragTimeoutMs).arg(values.commitTimeoutMs)
			.arg(values.rxTimeoutMs).arg(source));
	}
}


SITTool::SITTool(QWidget *parent)
	: RibbonWindow(parent)
{
	initSITTool(this);

	initUI();
	initConnects();
}

SITTool::~SITTool()
{
	
}

void SITTool::initUI()
{
	/* A-5：先把运行参数读进来 —— MulticastThreadWork 建 txAdapter 时要用
	   （各台 worker 在 initCPURunControlManagerMap 里创建，晚于这里）。 */
	loadRunParamsFromConfig();

	initFccNameUI();

	//界面布局设置
	initDockManager();
	initDockWidgets();

	initMainTabWidgetUI();

	//创建菜单栏
	createSynchroDebugPage();
	// S13：调试配置（含下发/编辑）需要「调试配置编辑」权限；无权限的用户看不到该页。
	// mp_debugConfigPage 保持 nullptr，后续用到它的地方已有空指针保护。
	if (permHas(CapConfigEdit))
	{
		createDebugConfigPage();
	}
	else
	{
		Log::info(QString::fromLocal8Bit("[权限] 当前角色无「调试配置编辑」权限，隐藏调试配置页"));
	}

	// S18：权限管理（用户增删改 + 四级角色分配）。
	// 详细设计方案 5.2.1.2 的四级角色此前只有矩阵、没有分配入口 —— 全工程只有 admin 一个账号。
	// 与调试配置页同样处理：无「用户管理」能力就不建页，mp_permissionPage 保持 nullptr。
	if (permHas(CapUserManage))
	{
		createPermissionPage();
	}
	else
	{
		Log::info(QString::fromLocal8Bit("[权限] 当前角色无「用户管理」权限，隐藏权限管理页"));
	}

	installToolBar();

	//设置窗口图标及名称
	this->setWindowIcon(getLocalIcon());
	QString infoText = QString::fromLocal8Bit("综合监控设备软件V1.0");
	this->setWindowTitle(infoText);
}

void SITTool::initConnects()
{
	connect(ribbonBar(), &RibbonBar::currentPageChanged, this, &SITTool::slotCurrentPageChanged);	//菜单栏切换
}

void SITTool::initFccNameUI()
{
	MulticastConfigInfo &info = gp_dataManager->m_configInfo.m_multicastConfigInfo;

	//解析出各FCC信息
	m_fccNameList.clear();	//用于定位顺序
	m_fccMulticastPortInfoMap.clear();		//每个FCC下各CPU通道配置信息
	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		const MulticastPortInfo & portInfo = info.m_portInfoList.at(i);

		if (portInfo.m_fccName.isEmpty())
		{
			continue;
		}

		if (m_fccMulticastPortInfoMap.contains(portInfo.m_fccName))
		{
			m_fccMulticastPortInfoMap[portInfo.m_fccName] << portInfo;
		}
		else
		{
			QList<MulticastPortInfo> portList;
			portList << portInfo;
			m_fccMulticastPortInfoMap.insert(portInfo.m_fccName, portList);
			m_fccNameList << portInfo.m_fccName;
		}
	}
}

void SITTool::initDockManager()
{
	mp_dockManager = new CDockManager(this);
}

void SITTool::initDockWidgets()
{
	QString title;
	QVariantMap options = getBaseOptions();

	// MainTabUI
	title = QString::fromLocal8Bit("主界面");
	mp_dockMainTabUI = new ads::CDockWidget(title, nullptr);
	mp_dockMainTabUI->setIcon(gp_awesomeFont->icon("columns", options));
	mp_dockMainTabUI->setWidget(new MainTabUI());
	ads::CDockAreaWidget *centralArea = mp_dockManager->setCentralWidget(mp_dockMainTabUI);
	centralArea->setAllowedAreas(ads::DockWidgetArea::OuterDockAreas);

	// getLogUI
	mp_dockLogUIList.clear();
	mp_actionLogUIList.clear();
	gp_dataManager->mp_LogUIMap.clear();
	ads::CDockAreaWidget *lastLogArea;
	for (int i = 0; i < m_fccNameList.size(); ++i)
	{
		QString fccName = QString::fromLocal8Bit("%1控制台").arg(m_fccNameList.at(i));
		ads::CDockWidget * dockLogUI = new ads::CDockWidget(fccName, nullptr);
		dockLogUI->setIcon(gp_awesomeFont->icon("laptop", options));
		
		//解析出CPU名称
		QList<MulticastPortInfo> PortInfoList = m_fccMulticastPortInfoMap[m_fccNameList.at(i)];
		QList<QString> cpuNameList;
		for (auto portInfo : PortInfoList)
		{
			cpuNameList << portInfo.m_cpuName;
		}
		
		dockLogUI->setWidget(new LogUI(fccName, cpuNameList));


		if (i == 0)
		{
			lastLogArea = mp_dockManager->addDockWidget(ads::DockWidgetArea::RightDockWidgetArea, dockLogUI, centralArea);
			lastLogArea->setMinimumWidth(500);
		}
		else
		{
			lastLogArea = mp_dockManager->addDockWidget(ads::DockWidgetArea::CenterDockWidgetArea, dockLogUI, lastLogArea);
		}

		QAction * actionLogUI = dockLogUI->toggleViewAction();
		setActionOption(actionLogUI, getLocalIcon(fa::laptop), QKeySequence::UnknownKey, fccName, fccName);

		mp_actionLogUIList << actionLogUI;
		mp_dockLogUIList << dockLogUI;
		gp_dataManager->mp_LogUIMap.insert(QString::fromLocal8Bit("%1").arg(m_fccNameList.at(i)), (LogUI*)dockLogUI->widget());
	}
}

void SITTool::initMainTabWidgetUI()
{
	
	mp_SynchroDebugManagerUI = new SynchroDebugManagerUI();
	mp_SynchroDebugManagerUI->initFccNameUI(m_fccMulticastPortInfoMap, m_fccNameList);

	getCentralUI()->addTabWidget(mp_SynchroDebugManagerUI, QString::fromLocal8Bit("同步调试"));

	// 00c Step 2: 同步调试页的"去配置 →"跳到调试配置页（原同步配置区已删，不再有页内配置入口）
	// 注意：必须连 switchToDebugConfigPage 而不是直接 changeMainTabWidget ——
	// 后者只换内容页、不换 Ribbon 菜单页，菜单会停在"同步调试"上，页内状态与菜单不同步。
	connect(mp_SynchroDebugManagerUI, &SynchroDebugManagerUI::signalGotoDebugConfigPage, this,
		[this]() { switchToDebugConfigPage(); });

	// 00c Step 5: 配置下发状态 → 顶部状态条常驻显示（下发面板已删，不能只靠滚屏日志）
	connect(mp_SynchroDebugManagerUI, &SynchroDebugManagerUI::signalConfigStatusChanged, this,
		[this](const QString &status, int level) {
			if (mp_deviceStatusBar != nullptr)
			{
				mp_deviceStatusBar->slotUpdateConfigStatusEx(status, level);
			}
		});

	// S05: 在线数 / 丢包率 / 数据中断 → 顶部状态条（同步调试页 1 s 统计一次）
	// 注意：这里的 lambda 在 1 s 后才触发，那时 mp_deviceStatusBar 已经建好（空指针兜底判过）
	connect(mp_SynchroDebugManagerUI, &SynchroDebugManagerUI::signalOnlineCountChanged, this,
		[this](int online, int total) {
			if (mp_deviceStatusBar != nullptr)
			{
				mp_deviceStatusBar->slotUpdateOnlineCount(online, total);
			}
		});
	connect(mp_SynchroDebugManagerUI, &SynchroDebugManagerUI::signalLinkStatsChanged, this,
		[this](double lossPercent, bool rxAlive, const QString &lastOkText) {
			if (mp_deviceStatusBar != nullptr)
			{
				mp_deviceStatusBar->slotUpdateLossRate(lossPercent);
				mp_deviceStatusBar->slotUpdateRxState(rxAlive, lastOkText);
			}
		});
	// S04：断点登记 k/m（0x14 状态帧）。limit<0 = 设备报"不适用（插桩）"
	connect(mp_SynchroDebugManagerUI, &SynchroDebugManagerUI::signalBreakpointsChanged, this,
		[this](int used, int limit) {
			if (mp_deviceStatusBar != nullptr)
			{
				mp_deviceStatusBar->slotUpdateBreakpoints(used, limit);
			}
		});

	//调试配置页（U16 配置表 + U17 状态条/下发面板）
	//注意：MainTabUI 的标签栏是隐藏的，只能用 Ribbon 页切换（见 slotCurrentPageChanged）
	{
		QWidget *page = new QWidget();

		//字号与旧界面统一（旧页面的 .ui 里控件一律 12pt）
		{
			QFont pageFont = page->font();
			pageFont.setPointSize(12);
			page->setFont(pageFont);
		}

		QVBoxLayout *pageLayout = new QVBoxLayout(page);
		pageLayout->setContentsMargins(6, 6, 6, 6);
		pageLayout->setSpacing(6);

		//顶部状态条：CPU 在线数 / 配置生效状态 / 时序拟定提示
		mp_deviceStatusBar = new DeviceStatusBar(page);
		pageLayout->addWidget(mp_deviceStatusBar);

		//配置区：占满整页宽度（00c Step 4 调整：预览不再放右栏）
		QFrame *leftFrame = new QFrame(page);
		leftFrame->setFrameShape(QFrame::Box);
		leftFrame->setFrameShadow(QFrame::Raised);
		leftFrame->setMinimumWidth(520);
		QVBoxLayout *leftLayout = new QVBoxLayout(leftFrame);
		leftLayout->setContentsMargins(2, 2, 2, 2);
		mp_debugConfigUI = new DebugConfigUI(leftFrame);
		leftLayout->addWidget(mp_debugConfigUI);

		// 00c Step 4/6：把调试配置页交给同步调试页
		// （"选择变量"要读 configStore、"配置下发"要读每台配置，不注入就会报"尚未初始化"）
		mp_SynchroDebugManagerUI->setConfigPage(mp_debugConfigUI);

		pageLayout->addWidget(leftFrame, 1);

		// 00c Step 4：配置预览放页面底部（整页宽度）。
		// 曾尝试放右栏（约 400px），7 列放不下、只能横向滚动，故改回底部。
		mp_pagePreview = new DcPreviewPanel(DcPreviewPanel::PreviewSingle, page);
		mp_pagePreview->setMaximumHeight(210);
		pageLayout->addWidget(mp_pagePreview);

		mp_debugConfigPageWidget = page;
		getCentralUI()->addTabWidget(page, QString::fromLocal8Bit("调试配置"));

		// 00c Step 4：构造 cpuId -> 显示名（FCC1CPU1…），供预览面板的 CPU 列 / 过滤菜单 / 跳转用
		// 必须按 m_fccNameList（配置里的出现顺序）走，不能直接遍历 m_fccMulticastPortInfoMap：
		// 那是 QMap，遍历顺序按 key 字典序，"BFCC" < "FCC1"（B < F）。
		QMap<int, QString> cpuNameMap;
		for (int f = 0; f < m_fccNameList.size(); ++f)
		{
			const QList<MulticastPortInfo> portInfos = m_fccMulticastPortInfoMap.value(m_fccNameList.at(f));
			for (int i = 0; i < portInfos.size(); ++i)
			{
				const MulticastPortInfo &portInfo = portInfos.at(i);
				cpuNameMap.insert(portInfo.m_id, QString("%1%2").arg(portInfo.m_fccName).arg(portInfo.m_cpuName));
			}
		}
		m_cpuTotal = cpuNameMap.size();
		mp_debugConfigUI->setCpuNames(cpuNameMap);

		//初始状态：在线数未知（0/总数），配置未下发
		mp_deviceStatusBar->slotUpdateOnlineCount(0, m_cpuTotal);
		mp_deviceStatusBar->slotUpdateConfigStatus(QString::fromLocal8Bit("未下发"));


		//—— 配置页数据源：平台配置（U08 地址门禁）+ 运行配置（U07 XML）
		const QString configDir = ApplicationTools::getConfigPath();
		mp_debugConfigUI->setPlatformProfilePath(QString("%1/PlatformProfile.xml").arg(configDir));
		{
			QFile profileFile(QString("%1/PlatformProfile.xml").arg(configDir));
			if (profileFile.open(QIODevice::ReadOnly))
			{
				PlatformProfile profile;
				std::vector<DcError> profileErrors;
				parsePlatformProfile(QString::fromUtf8(profileFile.readAll()).toStdString(), profile, profileErrors);
				profileFile.close();
				mp_debugConfigUI->setPlatformProfile(profile);

				/* C-1：控制周期只在平台表里声明（<Timing cycleUs>），
				   原来状态条那句"时序为拟定值"没有任何数据源、也没人调用。
				   现在按平台表的实际值显示，provisional="true" 时标注"（拟定值）"。 */
				mp_deviceStatusBar->slotTimingInfo(profile.timing.cycleUs,
												   profile.timing.provisional);
			}
		}
		{
			//运行配置：每台 CPU 一份 configs/DebugConfig-<CPU号>.xml
			QMap<int, DebugConfig> cfgMap;
			for (int cpu = 0; cpu <= 5; cpu++)
			{
				QFile cfgFile(QString("%1/DebugConfig-%2.xml").arg(configDir).arg(cpu));
				if (!cfgFile.open(QIODevice::ReadOnly))
				{
					continue;
				}

				DebugConfigDocument doc;
				std::vector<DcError> cfgErrors;
				if (debugConfigFromXml(QString::fromUtf8(cfgFile.readAll()).toStdString(), doc, cfgErrors))
				{
					doc.cfg.cpuId = (uint8_t)cpu;		// 以文件名为准
					cfgMap.insert(cpu, doc.cfg);
				}
				cfgFile.close();
			}

			//兼容上一版的单文件写法（DebugConfig.xml），读过一次就不再生成
			QFile legacyFile(QString("%1/DebugConfig.xml").arg(configDir));
			if (legacyFile.open(QIODevice::ReadOnly))
			{
				DebugConfigDocument doc;
				std::vector<DcError> cfgErrors;
				if (debugConfigFromXml(QString::fromUtf8(legacyFile.readAll()).toStdString(), doc, cfgErrors))
				{
					if (!cfgMap.contains((int)doc.cfg.cpuId))
					{
						cfgMap.insert((int)doc.cfg.cpuId, doc.cfg);
					}
				}
				legacyFile.close();
			}

			mp_debugConfigUI->setConfigStore(cfgMap, 0);
		}
		
		// 00c Step 4：预览数据由 DebugConfigUI 供出；两处预览面板（同步调试页 / 调试配置页右栏）据此刷新
		auto refreshAllPreviews = [this]() {
			if (mp_debugConfigUI == nullptr)
			{
				return;
			}
			const QMap<int, DebugConfig> store = mp_debugConfigUI->configStore();
			const PlatformProfile &profile = mp_debugConfigUI->platformProfile();
			const QMap<int, QString> &names = mp_debugConfigUI->cpuNames();

			if (mp_pagePreview != nullptr)
			{
				mp_pagePreview->setProfile(profile);
				mp_pagePreview->setCpuNames(names);
				mp_pagePreview->setData(store);
				mp_pagePreview->setHighlightCpu(mp_debugConfigUI->currentCpu());
			}
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->syncPreviewFrom(mp_debugConfigUI);
			}
		};
		connect(mp_debugConfigUI, &DebugConfigUI::signalPreviewDataChanged, this, refreshAllPreviews);
		refreshAllPreviews();	// 启动时先填一次

		//保存 → 每台 CPU 各写一个文件（U7 只做文本，文件 I/O 在 UI 层）
		connect(mp_debugConfigUI, &DebugConfigUI::signalAllConfigsSaved, this,
			[this](const QMap<int, DebugConfig> &cfgMap) {
				const QString dir = ApplicationTools::getConfigPath();
				int okCount = 0;
				QStringList failedCpus;

				for (auto it = cfgMap.constBegin(); it != cfgMap.constEnd(); ++it)
				{
					DebugConfigDocument doc;
					doc.cfg = it.value();
					doc.name = "DebugConfig";

					QFile outFile(QString("%1/DebugConfig-%2.xml").arg(dir).arg(it.key()));
					if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
					{
						failedCpus << QString::number(it.key());
						continue;
					}
					outFile.write(QByteArray::fromStdString(debugConfigToXml(doc)));
					outFile.close();
					okCount++;
				}

				if (mp_deviceStatusBar != nullptr)
				{
					if (failedCpus.isEmpty())
					{
						mp_deviceStatusBar->slotUpdateConfigStatus(
							QString::fromLocal8Bit("已保存 %1 台，待下发").arg(okCount));
					}
					else
					{
						mp_deviceStatusBar->slotUpdateConfigStatus(
							QString::fromLocal8Bit("保存失败：CPU %1").arg(failedCpus.join(",")));
					}
				}
			});
	}

}

void SITTool::changeMainTabWidget(MainTabWidget widget)
{
	getCentralUI()->setCurrentTabIndex(widget);
}

void SITTool::switchToDebugConfigPage()
{
	// 先切 Ribbon 菜单页：切换成功时 RibbonBar 会发 currentPageChanged，
	// 经 slotCurrentPageChanged 联动内容页 —— 这样菜单高亮和内容页始终一致。
	if (RibbonBar *ribbon = ribbonBar())
	{
		if (mp_debugConfigPage != nullptr)
		{
			const int pageIndex = ribbon->pages().indexOf(mp_debugConfigPage);
			if (pageIndex >= 0 && pageIndex != ribbon->currentPageIndex())
			{
				ribbon->setCurrentPageIndex(pageIndex);
			}
		}
	}

	// 兜底再切一次内容页：如果菜单本来就已在"调试配置"上（例如重复点"去配置"、
	// 或用户先从菜单进来又回到同步调试页），上面不会发 currentPageChanged，内容页就切不过去。
	// setCurrentIndex 幂等，多切一次没有副作用。
	changeMainTabWidget(DebugConfigTab);
}

void SITTool::createSynchroDebugPage()
{
	mp_synchroDebugPage = ribbonBar()->addPage(QString::fromLocal8Bit("同步调试"));
}

void SITTool::createDebugConfigPage()
{
	mp_debugConfigPage = ribbonBar()->addPage(QString::fromLocal8Bit("调试配置"));

	// 本页的入口都跟平台表有关；页内不再放重复按钮
	RibbonGroup *group = new RibbonGroup(mp_debugConfigPage, QString::fromLocal8Bit("平台表"));
	mp_debugConfigPage->addGroup(group);

	// 编辑程序点：表格对话框，直接改 PlatformProfile.xml 的 <Points> 段
	QAction *actionPointTable = new QAction(QString::fromLocal8Bit("编辑程序点"));
	setMenuAction(actionPointTable, fa::table);
	group->addAction(actionPointTable, Qt::ToolButtonTextUnderIcon);
	{
		auto *ctl = group->controlByAction(actionPointTable);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	}
	connect(actionPointTable, &QAction::triggered, this, [this]() {
		if (mp_debugConfigUI != nullptr)
		{
			mp_debugConfigUI->slotOpenPointTable();
		}
	});

	// 重新加载平台表：重读 XML，并按新地址回填 addr 列（改完 XML / 改完程序点表后点这个）
	QAction *actionReloadProfile = new QAction(QString::fromLocal8Bit("重新加载平台表"));
	setMenuAction(actionReloadProfile, fa::refresh);
	group->addAction(actionReloadProfile, Qt::ToolButtonTextUnderIcon);
	{
		auto *ctl = group->controlByAction(actionReloadProfile);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	}
	connect(actionReloadProfile, &QAction::triggered, this, [this]() {
		if (mp_debugConfigUI != nullptr)
		{
			mp_debugConfigUI->slotReloadPlatformProfile();
		}
	});
}

/* S18：权限管理页。
	界面本体用既有的 UserManageUI（表格 + 分页 + 新增/修改/删除 + 角色下拉），
	它一直登记在工程里但全工程零实例化 —— 没有入口，所以界面上看不到。
	本函数只做三件事：建 Ribbon 页、把 UserManageUI 挂成内容页、让 UI 自己装工具条。 */
void SITTool::createPermissionPage()
{
	mp_permissionPage = ribbonBar()->addPage(QString::fromLocal8Bit("权限管理"));

	mp_userManageUI = new UserManageUI();
	// 字号与调试配置页统一（该 .ui 没有指定字号，跟随系统默认会明显偏小）
	{
		QFont pageFont = mp_userManageUI->font();
		pageFont.setPointSize(12);
		mp_userManageUI->setFont(pageFont);
	}

	// 新增用户 / 信息修改 / 删除用户 三个按钮装进本页
	mp_userManageUI->installToolBar(mp_permissionPage);

	// 内容页：顺序必须排在"同步调试""调试配置"之后，与 MainTabWidget 枚举一致
	getCentralUI()->addTabWidget(mp_userManageUI, QString::fromLocal8Bit("权限管理"));
}

void SITTool::installToolBar()
{
	//将icd管理界面置于icd管理菜单栏中
	mp_SynchroDebugManagerUI->installToolBar(mp_synchroDebugPage);

	//添加Log
	{
		RibbonGroup* group = new RibbonGroup(mp_synchroDebugPage, QString::fromLocal8Bit("日志信息"));
		mp_synchroDebugPage->addGroup(group);

		for (int i = 0; i < mp_actionLogUIList.size(); i++)
		{
			group->addAction(mp_actionLogUIList.at(i), Qt::ToolButtonTextUnderIcon);
		}
	}	

	// S09: 数据记录（存盘）。放在 Ribbon 上而不是页面里 —— "配置与运行"那块已经有 5 个按钮，
	// 再塞两个会把页面挤变形；而且记录是"整轮运行"级别的操作，不是单次下发动作。
	{
		RibbonGroup *group = new RibbonGroup(mp_synchroDebugPage, QString::fromLocal8Bit("数据记录"));
		mp_synchroDebugPage->addGroup(group);

		QAction *actionStartRecord = new QAction(QString::fromLocal8Bit("开始记录"));
		setMenuAction(actionStartRecord, fa::play);
		group->addAction(actionStartRecord, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionStartRecord);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionStartRecord, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->startRecording();
			}
		});

		QAction *actionStopRecord = new QAction(QString::fromLocal8Bit("停止记录"));
		setMenuAction(actionStopRecord, fa::stop);
		group->addAction(actionStopRecord, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionStopRecord);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionStopRecord, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->stopRecording();
			}
		});

		QAction *actionExportCsv = new QAction(QString::fromLocal8Bit("导出 CSV"));
		setMenuAction(actionExportCsv, fa::download);
		group->addAction(actionExportCsv, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionExportCsv);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionExportCsv, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->exportRecordingCsv();
			}
		});

		// S10: 回放按钮（与记录同组）
		QAction *actionReplayLoad = new QAction(QString::fromLocal8Bit("加载回放"));
		setMenuAction(actionReplayLoad, fa::folderopen);
		group->addAction(actionReplayLoad, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionReplayLoad);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionReplayLoad, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->loadReplay();
			}
		});

		QAction *actionReplayPlay = new QAction(QString::fromLocal8Bit("播放/暂停"));
		setMenuAction(actionReplayPlay, fa::pause);
		group->addAction(actionReplayPlay, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionReplayPlay);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionReplayPlay, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->toggleReplayPlay();
			}
		});

		QAction *actionReplayStop = new QAction(QString::fromLocal8Bit("停止回放"));
		setMenuAction(actionReplayStop, fa::stop);
		group->addAction(actionReplayStop, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionReplayStop);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionReplayStop, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->stopReplay();
			}
		});

		// S11: 离线对齐按钮
		QAction *actionTimeAlign = new QAction(QString::fromLocal8Bit("离线对齐"));
		setMenuAction(actionTimeAlign, fa::linechart);
		group->addAction(actionTimeAlign, Qt::ToolButtonTextUnderIcon);
		{
			auto *ctl = group->controlByAction(actionTimeAlign);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
			ctl->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
		}
		connect(actionTimeAlign, &QAction::triggered, this, [this]() {
			if (mp_SynchroDebugManagerUI != nullptr)
			{
				mp_SynchroDebugManagerUI->openTimeAlignDialog();
			}
		});

		/* S13：按角色隐藏入口（越权时按钮不出现；即便被程序化触发，
		   SynchroDebugManagerUI 内对应方法也有 permAllow 兜底并记日志）。 */
		actionStartRecord->setVisible(permHas(CapDataRecord));
		actionStopRecord->setVisible(permHas(CapDataRecord));
		actionExportCsv->setVisible(permHas(CapDataRecord));
		actionReplayLoad->setVisible(permHas(CapDataView));
		actionReplayPlay->setVisible(permHas(CapDataView));
		actionReplayStop->setVisible(permHas(CapDataView));
		actionTimeAlign->setVisible(permHas(CapDataView));
	}
}

void SITTool::slotCurrentPageChanged(RibbonPage* page)
{
	if (page == mp_synchroDebugPage)
	{
		changeMainTabWidget(SynchroDebug);
	}
	else if (page == mp_debugConfigPage)
	{
		changeMainTabWidget(DebugConfigTab);
	}
	else if (page == mp_permissionPage)
	{
		changeMainTabWidget(PermissionTab);
	}
	
}

