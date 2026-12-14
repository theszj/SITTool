#include "ElfTool.h"
#include "../../SITToolForward.h"

const QString getElfBasePath()
{
	return QString("%1/%2").arg(ApplicationTools::getConfigPath()).arg("ElfFile");
}

bool createElfBasePath()
{
	QDir dir;
	return dir.mkpath(getElfBasePath());
}

QList<QString> getElfFileList()
{
	QList<QString> result;

	QDir dir(getElfBasePath());
	QList<QFileInfo> fileInfoList = dir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);
	for (int i = 0; i < fileInfoList.size(); ++i)
	{
		const QFileInfo &fileInfo = fileInfoList[i];
		if (fileInfo.isDir())
		{
			result.append(fileInfo.fileName());
		}
	}

	return result;
}

QString getElfFileInfoXmlPath(const QString &cpuName, const QString &elfFile)
{
	QString xmlPath = QString("%1/%2/%3/%4/%5.xml")
		.arg(ApplicationTools::getConfigPath())
		.arg("ElfFile")
		.arg("ParseXML")
		.arg(cpuName)
		.arg(elfFile);
	return xmlPath;
}

QString getGVAddressXmlPath(const QString &elfFile, const QString &cpuName)
{
	/* 只算路径，不建目录。
	   原实现在这里 mkpath：每次启动只要读一次缓存，就在 configs/ElfFile/<cpu>/<elf>/ 下
	   留一个空目录（2026-11-10 现场：7 个空目录，里面从没写出过文件）。
	   建目录改到 saveGVAddressInfoWithElfFile —— 只有真正要写才建。 */
	return QString("%1/%2/%3/%4")
		.arg(getElfBasePath()).arg(cpuName).arg(elfFile).arg(GlobalVarNameAddressFileName);
}

bool getGVAddressInfoWithElfFile(const QString &elfFile, const QString &cpuName, GVAddressInfo &addressInfo)
{
	QString xmlPath = getGVAddressXmlPath(elfFile.mid(0, elfFile.indexOf(".")), cpuName);
	return GVAddressInfoXMLManager::parseFromXML(addressInfo, xmlPath);
}

bool saveGVAddressInfoWithElfFile(const QString &elfFile, const QString &cpuName, const GVAddressInfo &addressInfo)
{
	const QString baseName = elfFile.mid(0, elfFile.indexOf("."));
	const QString xmlDirPath = QString("%1/%2/%3")
		.arg(getElfBasePath()).arg(cpuName).arg(baseName);

	// 只有真正要写才建目录（读路径不再建，见 getGVAddressXmlPath）
	QDir dir;
	if (!dir.exists(xmlDirPath))
	{
		dir.mkpath(xmlDirPath);
	}

	const QString xmlPath = QString("%1/%2").arg(xmlDirPath).arg(GlobalVarNameAddressFileName);
	return GVAddressInfoXMLManager::saveToXML(addressInfo, xmlPath);
}
