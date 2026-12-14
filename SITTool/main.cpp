
#include <QtWidgets/QApplication>

#include "SITTool.h"
#include "data/DataManager.h"
#include "data/debugconfig/DebugStatusMeta.h"	// S04：0x14 状态帧（跨线程按值传，需注册元类型）
#include "UserInUI/UserInUI.h"	// S13：登录 -> 角色 -> 权限门禁

/*
注册自定义类型
*/
void registerMyType()
{
	qRegisterMetaType<QList<uint32_t>>("QList<uint32_t>");
	qRegisterMetaType<uint32_t>("uint32_t");
	/* S04：QueuedConnection 传结构体必须注册，否则 connect 会静默失效
	   （运行期只打印 "Cannot queue arguments of type 'DebugStatus'"）。 */
	qRegisterMetaType<DebugStatus>("DebugStatus");
}

/*
*/

void createDirs()
{
	/*

	*/

	ApplicationTools::createDataPath();
	ApplicationTools::createLogPath();
	createICDConvertPath();
	createTestScriptPath();
}

void dbInit()
{
	// 初始化，并创建所有表格
	createAllTables();
	// 创建所有
	createAllIndexs();
	//用户表中添加默认管理员
	insertAdministratorInfo();
	// S13：权限 5→4 的数据迁移（历史值 1 → 0），幂等
	migrateUserPermissionToFourLevels();
}

int main(int argc, char *argv[])
{
	system("CHCP 65001");  // 将控制台编码改成UTF-8（默认是936GBK）

#if (QT_VERSION >= QT_VERSION_CHECK(6,0,0))
						   //设置高分屏缩放舍入策略
	QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::Floor);
#endif
#if (QT_VERSION > QT_VERSION_CHECK(5,6,0))
	//设置启用高分屏缩放支持
	//要注意开启后计算到的控件或界面宽度高度可能都不对,全部需要用缩放比例运算下
	QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
	//设置启用高分屏图片支持
	QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif

	QApplication a(argc, argv);
	a.setStyle(new RibbonStyle());

	//注册自定义类型
	registerMyType();

	// 判断程序是否重复运行
	QSharedMemory singleton(a.applicationName());
	if (!singleton.create(1))
	{
		QMessageBox::warning(NULL, "Waring", "Program is running,repeated running is not allowed!");
		qApp->quit();
		return false;
	}

	// 设置当前工作目录
	QDir::setCurrent(ApplicationTools::getCurrentAppDir());
	//QBreakpadInstance.setDumpPath("crashes");    // 设置生成dump文件路径

	// 初始化日志系统
	// 注意：日志文件位于exe所在的目录/config/log4cplus.properties
	Log::setDefaultLoggerName(QStringLiteral("SITTool"));
	Log::initLog4cplus();

	createDirs();

	// init SITTool setting
	initSITToolSetting();
	initDataManager();

	//获取udp信息,初始化构型信息
	gp_dataManager->initConfigInfo();
	gp_dataManager->initCpuStructureStatusMap();
	gp_dataManager->initElfDirMap();
	gp_dataManager->initBinDirMap();
	gp_dataManager->initSolidifyTabMap();
	
	dbInit();

	// 设置应用程序信息
	{
		QCoreApplication::setApplicationName("SITTool");
		QCoreApplication::setOrganizationName("SITTool");
		QCoreApplication::setApplicationVersion(gp_setting->getAppVersion());
	}

	// init awesomefont
	// 资源：需要这样设置：:/Resources/fonts/fontawesome-4.7.0.ttf
	// ref: https://github.com/gamecreature/QtAwesome
	initAwesomeFont();

	// init language
	initLanguage();

	/* S13：登录界面已接入。
	   权限门禁（PermissionGate）依赖登录写入的 m_userPermission，
	   不接登录则角色恒为平台开发人员，门禁形同虚设。
	   UserInUI 内部在登录成功后自行创建并显示主窗口。 */
	UserInUI userInUI;
	if (userInUI.exec() != QDialog::Accepted)
	{
		Log::info(QStringLiteral("login cancelled or failed, exit"));
		return 0;
	}

	return a.exec();
}
