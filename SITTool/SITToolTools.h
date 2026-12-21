#pragma once
#include <QApplication>
#include "SITToolSetting.h"
#include "SITToolForward.h"
#include "StyleTools.h"
#include "./db/DBTools.h"

class SITTool;
extern SITTool *gp_SITTool;
void initSITTool(SITTool *SITTool);
SITTool *getSITTool();

extern SITToolSetting *gp_setting;
void initSITToolSetting();

void initLanguage();

extern QtAwesome* gp_awesomeFont;
bool initAwesomeFont();

class DataManager;
extern DataManager *gp_dataManager;
void initDataManager();

// 设置菜单Action
void setActionOption(QAction *action, const QIcon &icon, const QKeySequence &shortcut = QKeySequence::UnknownKey, const QString &statusTip = QString(), const QString &toolTip = QString());
void setMenuAction(QAction *action, fa::icon icon,QColor color = IconActionDefaultColor, const QKeySequence &shortcut = QKeySequence::UnknownKey, const QString &statusTip = QString(), const QString &toolTip = QString());

/* S13：权限门禁。能力项见 data/PermissionGate.h 的 PermCapability。 */
bool permHas(int capability);
/* 越权拦截：记 [权限] 日志 + 弹提示，返回 false（用 if (!permAllow(...)) return;） */
bool permAllow(int capability, const QString &actionText);
QVariantMap getBaseOptions();
QIcon getLocalIcon(const QString & iconName = nullptr);
QIcon getLocalIcon(fa::icon icon);

//日志类型
enum LogInfoType
{
	Info = 0,
	Warn,
	Error
};
// 设置系统日志
void setSysLogInfoMessage(const LogInfoType &logInfoType, const QString &logInfoMessage);


enum CommunicationType
{
	SerialPort, CHR429, CAN, DI, DO, P2P
};
CommunicationType WidgetTypeFromStr(const QString & widgetTypeStr);
QString WidgetTypeToStr(CommunicationType widgetType);

//延时
void setTimeElapsed(int ms);

const QString getICDPath();
bool createICDPath();
const QString getICDConvertPath();
bool createICDConvertPath();
const QString getTestScriptPath();
bool createTestScriptPath();

// 设置目录（config/Setting）。只是路径工具，与已删除的 ToolSettingInfo 结构无关。
const QString getSettingPath();
bool createSettingPath();

/* U52：界面显隐开关（读 configs/SITTool.ini [UI] showBFCC，默认 false） */
bool isBfccVisible();
bool isBfccName(const QString &name);