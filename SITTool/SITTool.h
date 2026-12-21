#ifndef SITTool_H
#define SITTool_H

#include <QtWidgets/QMainWindow>

#include "RibbonWindow/RibbonWindow.h"
#include "SITToolForward.h"
#include "SITToolTools.h"
#include "StyleTools.h"
#include "data/ConfigInfo.h"

using namespace ads;

class LogUI;
class MainTabUI;
class SynchroDebugManagerUI;
class UserManageUI;			// S18 权限管理页（用户增删改 + 四级角色分配）
	class DebugConfigUI;			// U16 调试配置页
	class DcPreviewPanel;			// 00c Step 4: 配置预览（原下发区位置）
class QTimer;
class QAction;
class SITTool : public RibbonWindow
{
	Q_OBJECT

public:
	SITTool(QWidget *parent = 0);
	~SITTool();

public slots:
	void slotCurrentPageChanged(RibbonPage* page);

signals:
	//udp
	void signalStartUDPWorker();		//启动线程
	void signalStopUDPWorker();		//停止线程

private:

	void initUI();
	void initConnects();

	//根据配置文件更新界面FCC名称
	void initFccNameUI();
	QList<QString> m_fccNameList;	//用于定位顺序
	QMap<QString, QList<MulticastPortInfo>> m_fccMulticastPortInfoMap;		//每个FCC下各CPU通道配置信息

	//CDock界面管理
	ads::CDockManager* mp_dockManager;
	void initDockManager();
	void initDockWidgets();			// 初始化DockWidget（MainTabUI，ConsoleUI，ErrorLogUI）

	ads::CDockWidget* mp_dockMainTabUI = nullptr;		// 主页
	MainTabUI *getCentralUI() { return (MainTabUI*)mp_dockMainTabUI->widget(); }
	
	QList<ads::CDockWidget *> mp_dockLogUIList;
	QList<QAction *> mp_actionLogUIList;
	//ads::CDockWidget *mp_dockLogUI = nullptr;		// 控制台 


	//主页下所有页面合集
	enum MainTabWidget
	{
		SynchroDebug,
		DebugConfigTab,
		PermissionTab			// S18：顺序必须与 addTabWidget 的调用顺序一致（changeMainTabWidget 直接当索引用）
	};
	
	//同步调试界面
	SynchroDebugManagerUI * mp_SynchroDebugManagerUI = nullptr;

	/* D2：开始/停止记录按钮与记录状态的启用联动（不显示状态区，用户按按钮状态即可判断） */
	QAction *mp_actionStartRecord = nullptr;
	QAction *mp_actionStopRecord = nullptr;
	void updateRecordStateUi(int state);

	//调试配置页（U16 配置表；00c Step 4：下发面板已删，配置预览由 DcPreviewPanel 展示）
	QWidget *mp_debugConfigPageWidget = nullptr;
	DebugConfigUI *mp_debugConfigUI = nullptr;
	DcPreviewPanel *mp_pagePreview = nullptr;		// 页面底部预览（单 CPU，7 列）

	/*
	菜单栏
	同步调试界面
	测试控制功能
	实时资源管理功能
	平台健康管理功能
	权限管理功能
	*/
	RibbonPage* mp_synchroDebugPage;
	void createSynchroDebugPage();

	//调试配置页（U16/U17）
	RibbonPage* mp_debugConfigPage = nullptr;
	void createDebugConfigPage();

	// S18：权限管理页（用户增删改 + 角色分配），只对「用户管理」能力开放
	RibbonPage* mp_permissionPage = nullptr;
	UserManageUI *mp_userManageUI = nullptr;
	void createPermissionPage();

	void initMainTabWidgetUI();
	void changeMainTabWidget(MainTabWidget widget);

	/* 切到"调试配置"页。
	   Ribbon 菜单页和内容页必须一起切：只调用 changeMainTabWidget 会把内容页换成
	   调试配置，而菜单高亮还停在"同步调试"，于是再点"同步调试"菜单不会发
	   currentPageChanged（页没变），回不去，必须先点"调试配置"再点"同步调试"。*/
	void switchToDebugConfigPage();

	void installToolBar();
};

#endif // SITTool_H
