#include "DataManager.h"
#include "Elf/ElfFileChoiceUI.h"

#include <QDir>
#include <QFileInfo>

namespace
{

/* 配置里允许写相对路径（相对 configs 目录），绝对路径原样保留。
   为什么：老配置里存的是绝对路径，换机器/换盘符就失效
   （实测 ElfConfigs.xml 写的是 F: 盘，而工程已经挪到 E: 盘，
     导致 ELF 地址解析、构型命令全部拿不到文件）。
   新配置一律写相对路径，例如 "ElfFile/FCCCPU1_ELF"。 */
void resolveConfigRelativePaths(QMap<QString, QString> &pathMap)
{
	const QString configPath = ApplicationTools::getConfigPath();
	for (auto it = pathMap.begin(); it != pathMap.end(); ++it)
	{
		const QString raw = it.value().trimmed();
		if (raw.isEmpty())
		{
			continue;
		}
		if (!QFileInfo(raw).isAbsolute())
		{
			/* cleanPath 必须做：配置里写的是 "../bin/wine.bin"，不清理就会留下
			   ".../configs/../bin/wine.bin"，QFile::exists 能认，但日志里难看、
			   而且和 QFileInfo::fileName() 之类的判断容易出岔子。 */
			it.value() = QDir::cleanPath(QDir(configPath).absoluteFilePath(raw));
		}
	}
}

}	// namespace

DataManager::DataManager(QObject *parent)
	: QObject(parent)
{

}

DataManager DataManager::m_instance;

DataManager::~DataManager()
{

}

void DataManager::initConfigInfo()
{
	m_configInfo = getConfigInfo();
}

void DataManager::initCpuStructureStatusMap()
{
	for (int i = 0; i < m_configInfo.m_multicastConfigInfo.m_portInfoList.size(); i++)
	{
		QString cpuName = QString("%1%2").arg(m_configInfo.m_multicastConfigInfo.m_portInfoList.at(i).m_fccName).arg(m_configInfo.m_multicastConfigInfo.m_portInfoList.at(i).m_cpuName);
		if (!m_cpuStructureStatusMap.contains(cpuName))
		{
			m_cpuNameList.append(cpuName);
			m_cpuStructureStatusMap.insert(cpuName, false);
		}
	}
}

bool DataManager::getCpuStatus(const QString &cpuName)
{
	return m_cpuStructureStatusMap[cpuName];
}

bool DataManager::getCpuInfo(const QString &cpuName, MulticastPortInfo & portInfo)
{
	MulticastConfigInfo &info = m_configInfo.m_multicastConfigInfo;

	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		MulticastPortInfo tempPortInfo = info.m_portInfoList[i];
		QString tempName = QString("%1%2").arg(tempPortInfo.m_fccName).arg(tempPortInfo.m_cpuName);
		if (tempName == cpuName)
		{
			portInfo = tempPortInfo;
			return true;
		}
	}

	return false;
}

bool DataManager::getCpuInfoListFromFccName(const QString &fccName, QList<MulticastPortInfo> & cpuPortInfoList)
{
	cpuPortInfoList.clear();

	MulticastConfigInfo &info = m_configInfo.m_multicastConfigInfo;
	bool find = false;

	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		MulticastPortInfo tempPortInfo = info.m_portInfoList[i];
		if (tempPortInfo.m_fccName == fccName)
		{
			cpuPortInfoList << tempPortInfo;
			find = true;
		}
	}

	return find;
}

bool DataManager::getCpuNameListFromFccName(const QString &fccName, QList<QString> & cpuNameList)
{
	cpuNameList.clear();

	MulticastConfigInfo &info = m_configInfo.m_multicastConfigInfo;
	bool find = false;

	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		MulticastPortInfo tempPortInfo = info.m_portInfoList[i];
		if (tempPortInfo.m_fccName == fccName)
		{
			cpuNameList << tempPortInfo.m_cpuName;
			find = true;
		}
	}

	return find;
}

void DataManager::initElfDirMap()
{
	ElfInfoXMLManager::parseFromXmlToElfMap(m_elfDirMap);
	resolveConfigRelativePaths(m_elfDirMap);
}

void DataManager::initBinDirMap()
{
	BinInfoXMLManager::parseFromXmlToBinMap(m_binDirMap);
	resolveConfigRelativePaths(m_binDirMap);

	/* Q-06：老配置里存的是绝对路径（实测运行目录那份写的是 F:/Project/.../bin/wine.bin），
	   换盘符/换机器后一律失效，而失效的后果是"固化按钮点下去只弹一句打开失败"，
	   看不出是路径问题。这里做一次**按文件名回退**：在 <configs>/../bin 下按同名找。 */
	const QString binDirPath = QDir(ApplicationTools::getConfigPath()).absoluteFilePath(QStringLiteral("../bin"));

	for (auto it = m_binDirMap.begin(); it != m_binDirMap.end(); ++it)
	{
		const QString storedPath = it.value().trimmed();
		if (storedPath.isEmpty())
		{
			continue;		// 这台没配镜像，固化时再让用户选
		}

		if (QFileInfo(storedPath).isFile())
		{
			continue;
		}

		const QString candidate = QDir(binDirPath).absoluteFilePath(QFileInfo(storedPath).fileName());
		if (QFileInfo(candidate).isFile())
		{
			Log::warn(QString::fromLocal8Bit(
				"固化镜像路径失效（%1），已按文件名回退到：%2 —— 请在固化页确认后重新选一次，"
				"下次保存会写回相对路径").arg(storedPath).arg(candidate));
			it.value() = candidate;
		}
		else
		{
			Log::warn(QString::fromLocal8Bit(
				"固化镜像不存在：%1（该 CPU 的固化会停在“打开镜像失败”，请在固化页重新选择 .bin）")
				.arg(storedPath));
		}
	}
}

void DataManager::initSolidifyTabMap()
{
	/* 旧格式/坏行的告警在 parseFromTxtToMap 里统一打，这里不重复 */
	SolidifyTabManager::parseFromTxtToMap(m_solidifyPresetMap);
}
