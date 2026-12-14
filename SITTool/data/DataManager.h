#pragma once

#include <QObject>

#include "SITToolTools.h"

#include "ConfigInfo.h"
#include "TestRunControlUI/TestRunConfigInfo.h"

class SITTool;
class LogUI;
enum UserPermission
{
	// 四级角色（详细设计方案 5.2.1.2 / F-02）。
	// 数值沿用历史值，避免既有账号的 m_permission 错位：
	//   0 = 平台开发人员（原“超级管理员”，原值同为 0）
	//   2 = 测试开发人员（原“测试人员”，原值同为 2）
	//   3 = 课题人员（原值 3）
	//   4 = 检验（原“检验人员”，原值 4）
	// 原值 1“开发人员”已并入平台开发人员：登录时 1→0 归一，数据库另有一次性迁移。
	UP_PlatformDev = 0,
	UP_TestDev     = 2,
	UP_TaskWorker  = 3,
	UP_Inspector   = 4
};

class DataManager : public QObject
{
	Q_OBJECT

public:
	static DataManager *getInstance() { return &m_instance; }
	~DataManager();

	//控制台输出 key:FCCName value 控制台
	QMap<QString, LogUI *> mp_LogUIMap;	

	UserPermission m_userPermission = UP_PlatformDev;	//登录人员的权限（S13：未登录时按平台开发人员全权，避免未初始化）

	ConfigInfo m_configInfo;	//ip配置信息
	void initConfigInfo();

	QReadWriteLock m_sendStatusMapLock;
	QHash<QString, SendStatus> m_sendStatusMap;		//key:CPU名		value:发送结构体（发送状态，发送数据）

	//cpu名称列表以及构型状态
	QStringList m_cpuNameList;
	QHash<QString, bool> m_cpuStructureStatusMap;
	//QList<bool> m_cpuStructureStatusMap;
	void initCpuStructureStatusMap();
	bool getCpuStatus(const QString &cpuName);
	bool getCpuInfo(const QString &cpuName, MulticastPortInfo & portInfo);
	bool getCpuInfoListFromFccName(const QString &fccName, QList<MulticastPortInfo> & cpuPortInfoList);
	bool getCpuNameListFromFccName(const QString &fccName, QList<QString> & cpuNameList);

	//key: cpuName value: cpu的elf文件夹路径
	QMap<QString, QString> m_elfDirMap;
	void initElfDirMap();

	//key: cpuName value: cpu的bin文件夹路径
	QMap<QString, QString> m_binDirMap;
	void initBinDirMap();

	//key: CPU 全名（FCC1CPU1） value: bin 路径 + 固化地址（v2 固化配置表）
	QMap<QString, SolidifyPreset> m_solidifyPresetMap;
	void initSolidifyTabMap();
private:
	DataManager(QObject *parent = nullptr);
	static DataManager m_instance;	

};
