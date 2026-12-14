#pragma once

#include <QString>
#include <QObject>
#include <QList>
#include <QSet>
#include <QMap>
#include <QByteArray>

#include "SITToolForward.h"
#include "ElfDataProc.h"
#include "../../data/GraphDataManager.h"
#include "GDB/GVAddressInfo.h"
#include "ElfTool.h"
#include "ElfParseTool.h"

/*
	Elf数据管理
		管理多个ElfDataProc
*/
class ElfDataManager : public QObject
{
	Q_OBJECT

public:
	static ElfDataManager *getInstance() { return &m_instance; }
	~ElfDataManager();

	
	QHash<QString, QHash<QString,ElfDataProc*>> m_elfFileDataProcMap;// key: cpuName, value: QHash<QString,ElfDataProc*> key : elfBaseName  value : ElfDataProc
	void initElfFileDataProcMapFromXml();
	

	//界面显示使用
	QHash<QString, ElfMapRelation> m_elfBaseInfoMap; //key:elfBaseName value:ElfMapRelation
	void updateElfMapRelationMap();

	bool getElfFilePath(QString &elfAbsolutePath, const QString &cpuName, const QString &elfFileName); // 根据elf文件名称从m_elfFileDataProcMap获取elf文件绝对路径

	//添加elfInfo，并更新对应的变量地址信息
	void addElfFileInfo(const ElfFileInfo &elfFileInfo);
				
	/*
	elf变量地址获取解析
	*/
	QMap<QString, QMap<QString, ElfVarProtocolInfo>> m_elfVarPrototolInfoMap; // key: elf名称, value: Map(key : 变量名 value : ElfVarProtocolInfo)
	bool getElfVarProtocolInfoMap(const QList<GVNameType> &varNameList, QMap<QString, QMap<QString, ElfVarProtocolInfo>> &elfVarPrototolInfoMap);	//key: elf名称, value : Map(key : 变量名 value : ElfVarProtocolInfo)
	void resetElfVarProtocolInfoMap(QList<GVNameType> &varNameList);
	void addElfVarProtocolInfoMap(QString &cpuName, QString &elfFilePath);

private:
	ElfDataManager(QObject *parent = nullptr);
	static ElfDataManager m_instance;
};