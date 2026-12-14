#include "ElfDataManager.h"
#include "../../data/PrimitiveTypeTool.h"	// S14：ABI 探测
#include "data/DataManager.h"
#include "SITToolTools.h"

#include <QFileInfo>
#include <QStringList>

ElfDataManager ElfDataManager::m_instance;

ElfDataManager::ElfDataManager(QObject *parent /*= nullptr*/) {}

ElfDataManager::~ElfDataManager() {}

void ElfDataManager::initElfFileDataProcMapFromXml()
{
	//遍历已生成的XMl文件夹
	QString filePath = QString::fromLocal8Bit("%1/ElfFile/ParseXML").arg(ApplicationTools::getConfigPath());

	//获取file文件夹中所有后缀名为“.xml”的文件（递归）
	QStringList fileList;
	QDirIterator it(filePath, QStringList() << "*.xml", QDir::Files, QDirIterator::Subdirectories);
	while (it.hasNext())
	{
		QString filePath = it.next();
		fileList.append(filePath);
	}

	//遍历容器
	for (auto fileInfo : fileList)
	{
		ElfFileInfo elfFileInfo;
		QString fullName = fileInfo;
		ElfFileInfoXMLManager::parseFromXML(elfFileInfo, fullName);

		addElfFileInfo(elfFileInfo);
	}
}

bool ElfDataManager::getElfFilePath(QString &elfAbsolutePath, const QString &cpuName, const QString &elfFileName)
{
	//m_elfFileDataProcMap key: cpuName, value: QHash<QString,ElfDataProc*> key : elfBaseName  value : ElfDataProc
	QHash<QString, ElfDataProc*> tempMap = m_elfFileDataProcMap[cpuName];
	const QString elfBaseName = elfFileName.mid(0, elfFileName.indexOf("."));
	ElfDataProc *elfDataProc = tempMap.value(elfBaseName, nullptr);

	// 没有该 ELF 的解析结果：清空路径，交给调用方记日志（原实现在这里会空指针）
	if (elfDataProc == nullptr)
	{
		elfAbsolutePath.clear();
		return false;
	}

	const QString recordedPath = elfDataProc->m_elfFileInfo.m_baseInfo.m_filePath;
	const QString fileName = elfDataProc->m_elfFileInfo.m_baseInfo.m_fileName;

	// 1) 解析 XML 里记录的绝对路径（正常情况）
	if (!recordedPath.isEmpty() && QFile::exists(recordedPath))
	{
		elfAbsolutePath = recordedPath;
		return true;
	}

	/* 2) 换机器 / 换盘符 / 项目搬家后，解析 XML 里的绝对路径会失效
	      （实测：XML 里还是 F:/Project/...，而工程已经挪到 E: 盘）。
	      此时按"当前配置目录 + 原路径的末级目录名 + 文件名"重新定位。
	      例如 F:/.../ElfFile/FCCCPU1_ELF/CPU1_hello.elf
	        -> <configPath>/ElfFile/FCCCPU1_ELF/CPU1_hello.elf */
	const QString configPath = ApplicationTools::getConfigPath();
	QStringList candidates;
	/* 注意取的是"父目录名"，不是 QFileInfo::fileName()——对文件路径后者返回文件名，
	   会拼出 <configPath>/ElfFile/CPU1_CL.elf/CPU1_CL.elf 这种永远不存在的路径。 */
	const QString dirName = QFileInfo(recordedPath).dir().dirName();
	if (!dirName.isEmpty() && !fileName.isEmpty())
	{
		candidates << QString("%1/ElfFile/%2/%3").arg(configPath).arg(dirName).arg(fileName);
	}
	if (!fileName.isEmpty())
	{
		candidates << QString("%1/ElfFile/%2/%3").arg(configPath).arg(cpuName).arg(fileName);
	}

	for (int i = 0; i < candidates.size(); ++i)
	{
		if (QFile::exists(candidates.at(i)))
		{
			elfAbsolutePath = candidates.at(i);
			Log::warn(QString("Elf path in parse-xml is stale, fallback to: %1").arg(elfAbsolutePath));
			return true;
		}
	}

	// 都不存在：保留原值，让调用方打日志时能看到"本来想用哪个路径"
	elfAbsolutePath = recordedPath;
	return false;
}

void ElfDataManager::addElfFileInfo(const ElfFileInfo &elfFileInfo)
{
	//QString elfFile = elfFileInfo.getElfFile();
	QString cpuName = elfFileInfo.m_cpu;
	QString fileName = elfFileInfo.m_baseInfo.m_fileName;
	QString filePath = elfFileInfo.m_baseInfo.m_filePath;
	QFileInfo info(fileName);
	QString fileBaseName = info.baseName();

	ElfDataProc *proc = new ElfDataProc();
	proc->m_elfFileInfo = elfFileInfo;
	proc->updateGVNameAndHashs();
	proc->updateEditVarTreeModel();

	// key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
	if (!m_elfFileDataProcMap.contains(cpuName))
	{
		QHash<QString, ElfDataProc*> tempMap;
		tempMap.insert(fileBaseName, proc);
		m_elfFileDataProcMap.insert(cpuName ,tempMap);
	}
	else
	{
		bool find = false;
		for (int i = 0; i < m_elfFileDataProcMap[cpuName].size(); i++)
		{
			if (m_elfFileDataProcMap[cpuName].contains(fileBaseName))
			{
				find = true;
				break;
			}
		}

		if (!find)
		{
			m_elfFileDataProcMap[cpuName].insert(fileBaseName,proc);
		}
	}

	//获取该elf文件全局变量地址信息,初始化变量地址信息
	updateElfMapRelationMap();	//每次解析elf文件时，都刷新一下映射表
	addElfVarProtocolInfoMap(cpuName, filePath);
}

bool ElfDataManager::getElfVarProtocolInfoMap(const QList<GVNameType> &varNameList, QMap<QString, QMap<QString, ElfVarProtocolInfo>> &elfVarPrototolInfoMap)
{
	/*

	elf varlist
	elflist varlist

	清空之前的
	加载全局变量地址文件（xml）
	获取需要地址的全局变量列表（不存在则添加）
	获取地址
	生成对应ElfVarProtocolInfo
	*/

	//首先处理varNameList，得到map <elf, varlist>
	QMap<QString, QMap<QString, QStringList>> elfVarNameListMap;	//key: cpuName key: elfBaseName  value: varNameList
	for (int i = 0; i < varNameList.size(); i++)
	{
		const GVNameType &temp = varNameList[i];
		const QString &elfBaseName = temp.m_elfBaseName;
		const QString &varName = temp.m_varName;
		const QString &cpuName = temp.m_cpuFullName;

		if (!elfVarNameListMap.contains(cpuName))
		{
			QStringList list;
			list.append(varName);

			QMap<QString, QStringList> tempMap;
			tempMap.insert(elfBaseName, list);

			elfVarNameListMap.insert(cpuName, tempMap);
		}
		else
		{
			QMap<QString, QStringList> &temp = elfVarNameListMap[cpuName];
			temp[elfBaseName].append(varName);
		}
	}


	//清空之前的
	elfVarPrototolInfoMap.clear();

	//遍历elf获取需要地址的变量列表
	for (auto it = elfVarNameListMap.begin(); it != elfVarNameListMap.end(); it++)
	{
		QString cpuName = it.key();
		QMap<QString, QStringList> tempMap = it.value();//elf varlist

		for (auto map = tempMap.begin(); map != tempMap.end(); map++)
		{
			QString elfName = map.key();
			QStringList needGetAddressVarNameList = map.value();
			QStringList checkNeedGetAddressVarNameList = needGetAddressVarNameList;

			//获取elf文件变量地址信息
			GVAddressInfo addressInfo;
			bool ok = getGVAddressInfoWithElfFile(elfName, cpuName, addressInfo);

			if (ok)
			{
				for (int i = 0; i < addressInfo.m_gvAddressItemList.size(); ++i)
				{
					checkNeedGetAddressVarNameList.removeAll(addressInfo.m_gvAddressItemList[i].m_varName);
				}
			}

			//所需获取地址依然非空，解析
			if (!checkNeedGetAddressVarNameList.isEmpty())
			{
				QString elfAbsolutePath;

				ok = getElfFilePath(elfAbsolutePath, cpuName, elfName);
				if (!ok)
				{
					/* 不能在这里 return：缓存里已经读到的地址是有效的，一 return 就全丢了，
					   调用方拿到的是一张空表，表现为"所有变量都未解析"（包括本来有地址的）。 */
					Log::warn(QString("Elf file not exist. Elf file: %1，改用缓存中已有的地址")
						.arg(elfAbsolutePath));
				}
				else
				{
					// 调用gdb，获取变量地址
					ElfParseTool elfParseTool;
					ok = elfParseTool.extractAddressInfo(elfAbsolutePath, checkNeedGetAddressVarNameList);
					if (!ok)
					{
						Log::warn(QString("gdb extract address failed. Elf: %1，改用缓存中已有的地址")
							.arg(elfAbsolutePath));
					}
					else
					{
						GVAddressInfo tempAddressInfo = elfParseTool.getGVAddressInfo();
						addressInfo.m_gvAddressItemList.append(tempAddressInfo.m_gvAddressItemList);

						// save
						saveGVAddressInfoWithElfFile(elfName, cpuName, addressInfo);
					}
				}
			}

			//写入到elfVarPrototolInfoMap中,生成对应ElfVarProtocolInfo
			//QHash<QString, QHash<QString,ElfDataProc*>> m_elfFileDataProcMap; key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
			QHash<QString, ElfDataProc*> &tempMap = m_elfFileDataProcMap[cpuName];

			ElfDataProc *elfDataProc = tempMap[elfName];
			int protocolIndex = 0;
			for (int i = 0; i < needGetAddressVarNameList.size(); ++i)
			{
				QString varName = needGetAddressVarNameList[i];
				QString addressStr = addressInfo.getVarAddress(varName);
				unsigned int address = addressStr.toUInt(nullptr, 16);
				QString typeName;
				ok = elfDataProc->getTypeNameWithVarName(varName, typeName);
				if (!ok)
				{
					QString log = QString("Get type name failed. Var name: %1").arg(varName);
					Log::warn(log);
					continue;
				}
				typeName = elfDataProc->getOriTypeName(typeName);

				if (!isPrimitiveType(typeName))
				{
					QString log = QString("Type not primitive type. Var name: %1, type name: %2").arg(varName).arg(typeName);
					Log::warn(log);
					continue;
				}
				PTInfo ptInfo = g_ptNameInfoMap[typeName];

				ElfVarProtocolInfo protocolInfo;
				protocolInfo.m_varName = varName;
				protocolInfo.m_varType = typeName;
				protocolInfo.m_typeInt = ptInfo.m_intValue;
				protocolInfo.m_typeSize = ptInfo.m_size;
				protocolInfo.m_address = address;

				// key: elf名称, value: Map(key : 变量名 value : ElfVarProtocolInfo)
				if (elfVarPrototolInfoMap.contains(elfName))
				{
					elfVarPrototolInfoMap[elfName].insert(varName, protocolInfo);
				}
				else
				{
					QMap<QString, ElfVarProtocolInfo> varMap;
					varMap.insert(varName, protocolInfo);
					elfVarPrototolInfoMap.insert(elfName, varMap);
				}
			}
		}
	}

	return true;
}

void ElfDataManager::resetElfVarProtocolInfoMap(QList<GVNameType> &varNameList)
{
	/*
	
	elf varlist
	elflist varlist

	清空之前的
	加载全局变量地址文件（xml）
	获取需要地址的全局变量列表（不存在则添加）
	获取地址
	生成对应ElfVarProtocolInfo
	*/

	//首先处理varNameList，得到map <elf, varlist>
	QMap<QString,QMap<QString, QStringList>> elfVarNameListMap;	//key: cpuName key: elfBaseName  value: varNameList
	for (int i = 0; i < varNameList.size(); i++)
	{
		GVNameType &temp = varNameList[i];
		QString &elfBaseName = temp.m_elfBaseName;
		QString &varName = temp.m_varName;
		QString &cpuName = temp.m_cpuFullName;

		if (!elfVarNameListMap.contains(cpuName))
		{
			QStringList list;
			list.append(varName);

			QMap<QString, QStringList> tempMap;
			tempMap.insert(elfBaseName,list);

			elfVarNameListMap.insert(cpuName, tempMap);
		}
		else
		{
			QMap<QString, QStringList> &temp = elfVarNameListMap[cpuName];
			temp[elfBaseName].append(varName);
		}
	}


	//清空之前的
	m_elfVarPrototolInfoMap.clear();

	//遍历elf获取需要地址的变量列表
	for (auto it = elfVarNameListMap.begin(); it != elfVarNameListMap.end(); it++)
	{
		QString cpuName = it.key();
		QMap<QString, QStringList> tempMap = it.value();//elf varlist

		for (auto map = tempMap.begin(); map != tempMap.end(); map++)
		{
			QString elfName = map.key();
			QStringList needGetAddressVarNameList = map.value();
			QStringList checkNeedGetAddressVarNameList = needGetAddressVarNameList;
			
			//获取elf文件变量地址信息
			GVAddressInfo addressInfo;
			bool ok = getGVAddressInfoWithElfFile(elfName, cpuName, addressInfo);

			if (ok)
			{
				for (int i = 0; i < addressInfo.m_gvAddressItemList.size(); ++i)
				{
					checkNeedGetAddressVarNameList.removeAll(addressInfo.m_gvAddressItemList[i].m_varName);
				}
			}

			//所需获取地址依然非空，解析
			if (!checkNeedGetAddressVarNameList.isEmpty())
			{
				QString elfAbsolutePath;

				ok = getElfFilePath(elfAbsolutePath, cpuName, elfName);
				if (!ok)
				{
					/* 同 getElfVarProtocolInfoMap：这里不能 return，
					   否则已读到的缓存地址也会被丢掉。 */
					Log::warn(QString("Elf file not exist. Elf file: %1，改用缓存中已有的地址")
						.arg(elfAbsolutePath));
				}
				else
				{
					// 调用gdb，获取变量地址
					ElfParseTool elfParseTool;
					ok = elfParseTool.extractAddressInfo(elfAbsolutePath, checkNeedGetAddressVarNameList);
					if (!ok)
					{
						Log::warn(QString("gdb extract address failed. Elf: %1，改用缓存中已有的地址")
							.arg(elfAbsolutePath));
					}
					else
					{
						GVAddressInfo tempAddressInfo = elfParseTool.getGVAddressInfo();
						addressInfo.m_gvAddressItemList.append(tempAddressInfo.m_gvAddressItemList);

						// save
						saveGVAddressInfoWithElfFile(elfName, cpuName, addressInfo);
					}
				}
			}

			//写入到m_elfVarPrototolInfoMap中,生成对应ElfVarProtocolInfo
			//QHash<QString, QHash<QString,ElfDataProc*>> m_elfFileDataProcMap; key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
			QHash<QString, ElfDataProc*> &tempMap = m_elfFileDataProcMap[cpuName];
			
			ElfDataProc *elfDataProc = tempMap[elfName];
			int protocolIndex = 0;
			for (int i = 0; i < needGetAddressVarNameList.size(); ++i)
			{
				QString varName = needGetAddressVarNameList[i];
				QString addressStr = addressInfo.getVarAddress(varName);
				unsigned int address = addressStr.toUInt(nullptr, 16);
				QString typeName;
				ok = elfDataProc->getTypeNameWithVarName(varName, typeName);
				if (!ok)
				{
					QString log = QString("Get type name failed. Var name: %1").arg(varName);
					Log::warn(log);
					continue;
				}
				typeName = elfDataProc->getOriTypeName(typeName);

				if (!isPrimitiveType(typeName))
				{
					QString log = QString("Type not primitive type. Var name: %1, type name: %2").arg(varName).arg(typeName);
					Log::warn(log);
					continue;
				}
				PTInfo ptInfo = g_ptNameInfoMap[typeName];

				ElfVarProtocolInfo protocolInfo;
				protocolInfo.m_varName = varName;
				protocolInfo.m_varType = typeName;
				protocolInfo.m_typeInt = ptInfo.m_intValue;
				protocolInfo.m_typeSize = ptInfo.m_size;
				protocolInfo.m_address = address;

				// key: elf名称, value: Map(key : 变量名 value : ElfVarProtocolInfo)
				if (m_elfVarPrototolInfoMap.contains(elfName))
				{
					m_elfVarPrototolInfoMap[elfName].insert(varName, protocolInfo);
				}
				else
				{
					QMap<QString, ElfVarProtocolInfo> varMap;
					varMap.insert(varName, protocolInfo);
					m_elfVarPrototolInfoMap.insert(elfName, varMap);
				}
			}
		}
	}
}

void ElfDataManager::addElfVarProtocolInfoMap(QString &cpuName, QString &elfFilePath)
{
	/* S14（Q-02）：类型宽度按**目标** ABI 算。这里先读 ELF 头确认是 LP64 还是 ILP32，
	   再让 PrimitiveTypeTool 按该模型给 m_typeSize；探测失败沿用当前模型（默认 LP64）。 */
	probeTargetIntModelFromElf(elfFilePath);

	/*
	从历史xml中获取变量地址信息
	写入到m_elfVarPrototolInfoMap中,生成对应ElfVarProtocolInfo
	*/
	QFileInfo file(elfFilePath);
	QString elfBaseName = file.baseName();

	//获取elf文件变量地址信息
	GVAddressInfo addressInfo;
	bool ok = getGVAddressInfoWithElfFile(elfBaseName, cpuName, addressInfo);
 
	//QHash<QString, QHash<QString,ElfDataProc*>> m_elfFileDataProcMap; key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
	QHash<QString, ElfDataProc*> &tempMap = m_elfFileDataProcMap[cpuName];

	ElfDataProc *elfDataProc = tempMap[elfBaseName];
	int protocolIndex = 0;

	for (int i = 0; i < addressInfo.m_gvAddressItemList.size(); ++i)
	{
		QString varName = addressInfo.m_gvAddressItemList.at(i).m_varName;
		QString addressStr = addressInfo.m_gvAddressItemList.at(i).m_varAddress;
		unsigned int address = addressStr.toUInt(nullptr, 16);
		QString typeName;
		bool ok = elfDataProc->getTypeNameWithVarName(varName, typeName);
		if (!ok)
		{
			QString log = QString("Get type name failed. Var name: %1").arg(varName);
			Log::warn(log);
			continue;
		}
		typeName = elfDataProc->getOriTypeName(typeName);

		if (!isPrimitiveType(typeName))
		{
			QString log = QString("Type not primitive type. Var name: %1, type name: %2").arg(varName).arg(typeName);
			Log::warn(log);
			continue;
		}
		PTInfo ptInfo = g_ptNameInfoMap[typeName];

		ElfVarProtocolInfo protocolInfo;
		protocolInfo.m_varName = varName;
		protocolInfo.m_varType = typeName;
		protocolInfo.m_typeInt = ptInfo.m_intValue;
		protocolInfo.m_typeSize = ptInfo.m_size;
		protocolInfo.m_address = address;

		// key: elf名称, value: Map(key : 变量名 value : ElfVarProtocolInfo)
		if (m_elfVarPrototolInfoMap.contains(elfBaseName))
		{
			m_elfVarPrototolInfoMap[elfBaseName].insert(varName, protocolInfo);
		}
		else
		{
			QMap<QString, ElfVarProtocolInfo> varMap;
			varMap.insert(varName, protocolInfo);
			m_elfVarPrototolInfoMap.insert(elfBaseName, varMap);
		}
	}

}

void ElfDataManager::updateElfMapRelationMap()
{
	//遍历获取其中界面需要的参数, m_elfFileDataProcMap   key: cpuName, value: QHash<QString,ElfDataProc*> key : elf  value : ElfDataProc
	for (auto temp = m_elfFileDataProcMap.begin(); temp != m_elfFileDataProcMap.end(); ++temp)
	{
		QString cpuName = temp.key();
		QHash<QString, ElfDataProc*> &tempMap = temp.value();

		for (auto it = tempMap.begin(); it != tempMap.end(); it++)
		{
			QString fileName = it.value()->m_elfFileInfo.m_baseInfo.m_fileName;
			QString elfBaseName = fileName.mid(fileName.indexOf("."));

			ElfMapRelation elfMapRelation;
			for (int j = 0; j < it.value()->m_elfFileInfo.m_symbolTableInfo.m_symbolItemList.size(); j++)
			{
				SymbolItem symbolItem = it.value()->m_elfFileInfo.m_symbolTableInfo.m_symbolItemList.at(j);
				//判断当前数据是否有效
				if (symbolItem.m_size != 0 && symbolItem.m_address != 0)
				{
					//判断当前elfBaseInfoList
					ElfBaseInfo elfBaseInfo;
					elfBaseInfo.m_varName = QString::fromLocal8Bit("%1").arg(symbolItem.m_name);
					elfBaseInfo.m_varAddr = QString::number(symbolItem.m_address, 16);
					elfBaseInfo.m_varSize = symbolItem.m_size;
					elfBaseInfo.m_varVis = symbolItem.m_vis;
					elfBaseInfo.m_varType = QString::fromLocal8Bit("%1").arg(symbolItem.m_type);
					if (!elfMapRelation.m_VarToGetAddrMap.contains(elfBaseInfo.m_varName) && !elfMapRelation.m_AddrToGetVarMap.contains(elfBaseInfo.m_varAddr))
					{
						//避免重复覆盖
						elfMapRelation.m_elfBaseInfoList.append(elfBaseInfo);
						elfMapRelation.m_VarToGetAddrMap.insert(elfBaseInfo.m_varName, elfBaseInfo.m_varAddr);
						elfMapRelation.m_AddrToGetVarMap.insert(elfBaseInfo.m_varAddr, elfBaseInfo.m_varName);
						elfMapRelation.m_VarToGetSizeMap.insert(elfBaseInfo.m_varName, elfBaseInfo.m_varSize);
						elfMapRelation.m_VarToGetVisMap.insert(elfBaseInfo.m_varName, elfBaseInfo.m_varVis);
					}
				}

			}
			m_elfBaseInfoMap.insert(elfBaseName, elfMapRelation);
		}
	}
}
