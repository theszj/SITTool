#include "SITToolTools.h"
#include "data/DataManager.h"
#include "data/PermissionGate.h"	// S13
#include <QMessageBox>
#include <QSettings>

SITTool * gp_SITTool = nullptr;
DataManager *gp_dataManager = nullptr;

SITToolSetting *gp_setting = nullptr;


/* ---- S13：权限门禁 ---- */

bool permHas(int capability)
{
	if (gp_dataManager == nullptr)
	{
		return false;	// 未初始化一律拒绝，不放行
	}
	return permissionAllows((int)gp_dataManager->m_userPermission, capability);
}

bool permAllow(int capability, const QString &actionText)
{
	if (permHas(capability))
	{
		return true;
	}

	const int role = (gp_dataManager == nullptr) ? -1 : (int)gp_dataManager->m_userPermission;
	Log::warn(QString::fromLocal8Bit("[权限] 拒绝：角色「%1」无「%2」权限，动作=%3")
		.arg(QString::fromLocal8Bit(permissionName(role)))	// 纯 C++ 模块返回的中文是执行字符集(GBK)
		.arg(QString::fromLocal8Bit(permissionCapabilityName(capability)))
		.arg(actionText));

	QMessageBox::warning(nullptr, QString::fromLocal8Bit("权限不足"),
		QString::fromLocal8Bit("当前角色「%1」没有「%2」权限。\n\n动作：%3")
			.arg(QString::fromLocal8Bit(permissionName(role)))
			.arg(QString::fromLocal8Bit(permissionCapabilityName(capability)))
			.arg(actionText));
	return false;
}
const QString getSettingPath()
{
	return QString("%1/%2").arg(ApplicationTools::getConfigPath()).arg("Setting");
}

bool createSettingPath()
{
	QDir dir;
	return dir.mkpath(getSettingPath());
}

void initSITTool(SITTool * SITTool)
{
	gp_SITTool = SITTool;
}

SITTool * getSITTool()
{
	return gp_SITTool;
}

void initSITToolSetting()
{
	QString configPath = ApplicationTools::getConfigPath();
	QString fileName = QString("%1%2%3").arg(configPath).arg(QDir::separator()).arg("SITTool.ini");
	gp_setting = new SITToolSetting(fileName);
}

QtAwesome* gp_awesomeFont = nullptr;
bool initAwesomeFont()
{
	gp_awesomeFont = new QtAwesome();
	return gp_awesomeFont->initFontAwesome();
}

void initDataManager()
{
	gp_dataManager = DataManager::getInstance();
}

void setActionOption(QAction *action, const QIcon &icon, const QKeySequence &shortcut /*= QKeySequence::UnknownKey*/, const QString &statusTip /*= QString()*/, const QString &toolTip /*= QString()*/)
{
	action->setIcon(icon);
	action->setShortcut(shortcut);
	action->setStatusTip(statusTip);
	action->setToolTip(toolTip);
}

void setMenuAction(QAction *action, fa::icon icon, QColor color /*= IconActionDefaultColor*/, const QKeySequence &shortcut /*= QKeySequence::UnknownKey*/, const QString &statusTip /*= QString()*/, const QString &toolTip /*= QString()*/)
{
	QVariantMap options;
	options.insert("color", color);
	options.insert("color-active", IconActionActiveColor);
	options.insert("color-disabled", IconActionDisableColor);
	options.insert("color-selected", IconActionSelectedColor);

	action->setIcon(gp_awesomeFont->icon(icon, options));
	action->setShortcut(shortcut);
	action->setStatusTip(statusTip);
	action->setToolTip(toolTip);
}

QVariantMap getBaseOptions()
{
	QVariantMap options;
	options.insert("color", IconActionDefaultColor);
	options.insert("color-active", IconActionActiveColor);
	options.insert("color-disabled", IconActionDisableColor);
	return options;
}

QIcon getLocalIcon(const QString & iconName /*= nullptr*/)
{
	QIcon icon;
	fa::icon awesomeIconName = fa::cube;
	QVariantMap options = getBaseOptions();

	if (iconName.isEmpty())
	{
		icon = QIcon(":/UI/Resources/UI/icon.png");
	}
	else if (iconName == QStringLiteral("xml") || iconName == QStringLiteral("txt"))
	{
		icon = QIcon(":/UI/Resources/UI/txtFile.png");
	}
	else if (iconName == QStringLiteral("xlsx") ||
		iconName == QStringLiteral("xls"))
	{
		awesomeIconName = fa::fileexcelo;
		return gp_awesomeFont->icon(awesomeIconName, options);
	}
	else if (iconName == QStringLiteral("docx") ||
		iconName == QStringLiteral("dox"))
	{
		awesomeIconName = fa::filewordo;
		return gp_awesomeFont->icon(awesomeIconName, options);
	}
	else
	{
		QString iconTempName = QString(":/UI/Resources/UI/%1.png").arg(iconName);
		icon = QIcon(iconTempName);
	}

	return icon;
}

QIcon getLocalIcon(fa::icon icon)
{
	QVariantMap options = getBaseOptions();
	return gp_awesomeFont->icon(icon, options);
}

CommunicationType WidgetTypeFromStr(const QString & widgetTypeStr)
{
	CommunicationType widgetType;
	if (widgetTypeStr.contains(QString::fromLocal8Bit("SerialPort")) || widgetTypeStr.contains(QString::fromLocal8Bit("串口")))
	{
		widgetType = SerialPort;
	}
	else if (widgetTypeStr.contains(QString::fromLocal8Bit("CHR429")) || widgetTypeStr.contains(QString::fromLocal8Bit("429")))
	{
		widgetType = CHR429;
	}
	else if (widgetTypeStr.contains(QString::fromLocal8Bit("CAN")))
	{
		widgetType = CAN;
	}
	else if (widgetTypeStr.contains(QString::fromLocal8Bit("DO")))
	{
		widgetType = DO;
	}
	else if (widgetTypeStr.contains(QString::fromLocal8Bit("DI")))
	{
		widgetType = DI;
	}

	return widgetType;
}

QString WidgetTypeToStr(CommunicationType widgetType)
{
	QString reslut;
	switch (widgetType)
	{
	case SerialPort:
		reslut = "SerialPort";
		break;
	case CHR429:
		reslut = "429";
		break;
	case CAN:
		reslut = "CAN";
		break;
	case DI:
		reslut = "DI";
		break;
	case DO:
		reslut = "DO";
		break;
	default:
		break;
	}

	return reslut;
}

void setTimeElapsed(int ms)
{
	QElapsedTimer timer;
	timer.start();
	while (timer.elapsed() < ms)
	{
		QApplication::processEvents();
	}
}

void initLanguage()
{	
	QString qmName;
	bool isEnglish = true;

	if (gp_setting->isLanguageOfChinese())
	{
		qmName += ":/SITTool/SITTool_zh.qm";
		isEnglish = false;
	}
	if (!isEnglish)
	{
		QTranslator *globalTranslator = ApplicationTools::getTranslator();
		bool ok = globalTranslator->load(qmName);
		ok = qApp->installTranslator(globalTranslator);
		int a = 0;
	}
	if (isEnglish)
	{
		Log::info(QString("Set language of English."));
	}
	else
	{
		Log::info(QString("Set language of Chinese."));
	}
}


const QString getICDPath()
{
	return QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg("ICD");
}

bool createICDPath()
{
	QDir dir;
	return dir.mkpath(getICDPath());
}

const QString getICDConvertPath()
{
	return QString("%1/%2").arg(getICDPath()).arg("Convert");
}

bool createICDConvertPath()
{
	QDir dir;
	return dir.mkpath(getICDConvertPath());
}

const QString getTestScriptPath()
{
	return QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg("Script");

}

bool createTestScriptPath()
{
	QDir dir;
	return dir.mkpath(getTestScriptPath());

	QDir testFileDir;
	QString testFile = QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg(QString::fromLocal8Bit("测试报告"));
	return testFileDir.mkpath(testFile);
}

bool isBfccName(const QString &name)
{
	return name.trimmed().startsWith(QString::fromLatin1("BFCC"), Qt::CaseInsensitive);
}

bool isBfccVisible()
{
	const QString iniPath = QString::fromLatin1("%1/SITTool.ini").arg(ApplicationTools::getConfigPath());
	QSettings s(iniPath, QSettings::IniFormat);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	s.setIniCodec("UTF-8");
#endif
	return s.value(QString::fromLatin1("UI/showBFCC"), false).toBool();
}
