#include "ElfFileInfo.h"

#include <QSaveFile>		// 原子写（S17：解析中途被中断不会留半截 XML）
#include <QXmlStreamReader>	// 只读 XML 抬头，不建 DOM

QDomElement baseInfoToEle(QDomDocument &doc, const ElfFileBaseInfo &baseInfo)
{
	QDomElement baseInfoEle = doc.createElement("BaseInfo");

	baseInfoEle.setAttribute("filename", baseInfo.m_fileName);
	baseInfoEle.setAttribute("filesize", baseInfo.m_fileSize);
	baseInfoEle.setAttribute("createtime", baseInfo.m_createTime.toString("yyyy-MM-dd hh:mm:ss"));
	baseInfoEle.setAttribute("modifiedtime", baseInfo.m_modifiedTime.toString("yyyy-MM-dd hh:mm:ss"));
	baseInfoEle.setAttribute("parserversion", baseInfo.m_parserVersion);	// S15：解析规则版本
	
	QDomText baseInfoText = doc.createTextNode(baseInfo.m_filePath);
	baseInfoEle.appendChild(baseInfoText);

	return baseInfoEle;
}

bool eleToBaseInfo(const QDomElement &ele, ElfFileBaseInfo &baseInfo)
{
	baseInfo.m_fileName = ele.attribute("filename");
	baseInfo.m_fileSize = ele.attribute("filesize").toLongLong();
	baseInfo.m_createTime = QDateTime::fromString(ele.attribute("createtime"), "yyyy-MM-dd hh:mm:ss");
	baseInfo.m_modifiedTime = QDateTime::fromString(ele.attribute("modifiedtime"), "yyyy-MM-dd hh:mm:ss");
	/* S15：旧缓存没有这个属性 → 0 → 与 CurrentElfParseVersion 不符 → 触发重建 */
	baseInfo.m_parserVersion = ele.attribute("parserversion").toInt();
	
	baseInfo.m_filePath = ele.text();
	return true;
}

QList<QString> getPartitionIdStrList(const QString &channel)
{
	QList<QString> result;
	if (channel == "D")
	{
		result << "0";
	}
	else
	{
		result << "1" << "2" << "3" << "4"<< "5";
	}

	return result;
}

bool ElfFileInfoXMLManager::parseFromXML(ElfFileInfo &fileInfo, const QString &fullName)
{
	QFile file(fullName);
	if (!file.open(QFile::ReadOnly))
	{
		QString log = QString("Open file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	QDomDocument doc;
	if (!doc.setContent(&file))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.")
			.arg(fullName);
		Log::warn(log);
		return false;
	}
	file.close();
	
	// 获取根节点
	QDomElement rootEle = doc.documentElement(); //返回根节点
	fileInfo.m_cpu = rootEle.attribute("cpu");
	fileInfo.m_partitionId = rootEle.attribute("partitionid").toUInt();


	// 基本信息
	QDomElement baseInfoEle = rootEle.firstChildElement("BaseInfo");
	if (!baseInfoEle.isNull())
	{
		eleToBaseInfo(baseInfoEle, fileInfo.m_baseInfo);
	}

	// 符号表信息
	QDomElement symbolTableInfoEle = rootEle.firstChildElement("SymbolTable");
	if (!symbolTableInfoEle.isNull())
	{
		eleToSymbolTableInfo (symbolTableInfoEle, fileInfo.m_symbolTableInfo);
	}

	// 全局变量信息
	QDomElement gvInfoEle = rootEle.firstChildElement("GVInfo");
	if (!gvInfoEle.isNull())
	{
		eleToGVInfo(gvInfoEle, fileInfo.m_gvInfo);
	}

	return true;
}

bool ElfFileInfoXMLManager::saveToXML(const ElfFileInfo &fileInfo, const QString &fullName)
{
	bool result = false;

	/* 用 QSaveFile 而不是 QFile：QSaveFile 先写临时文件、commit() 时才原子替换。
	   原来直接 WriteOnly|Truncate，一旦写到一半被中断（用户在 ELF 解析途中关掉对话框、
	   进程被杀），磁盘上就是半截 XML —— 下次打开读它必然失败，只能删掉重来。
	   换成原子写之后，中断的产物要么是旧的完整文件、要么根本不存在。 */
	QSaveFile file(fullName);
	if (!file.open(QFile::WriteOnly))
	{
		QString log = QString("Open file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	/*
	写入头
		添加root
		基本信息
		符号表信息
		全局变量信息
	*/

	// write head
	QDomDocument doc;
	QDomProcessingInstruction instruction = doc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"UTF-8\"");
	doc.appendChild(instruction);

	// add root
	QDomElement root = doc.createElement("ElfFileInfo");
	doc.appendChild(root);
	root.setAttribute("cpu", fileInfo.m_cpu);
	root.setAttribute("partitionid", fileInfo.m_partitionId);
	
	// 基本信息
	QDomElement baseInfoEle = baseInfoToEle(doc, fileInfo.m_baseInfo);
	root.appendChild(baseInfoEle);

	// 符号表信息
	QDomElement symbolTableInfoEle = symbolTableInfoToEle(doc, fileInfo.m_symbolTableInfo);
	root.appendChild(symbolTableInfoEle);

	// 全局变量信息
	QDomElement gvInfoEle = gvInfoToEle(doc, fileInfo.m_gvInfo);
	root.appendChild(gvInfoEle);

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	out_stream.flush();

	/* QSaveFile：commit() 成功才算写完（内部是"临时文件 + 原子替换"）。
	   不要在这里再调用 file.close() —— QSaveFile 的 close 不提交，必须走 commit。 */
	if (!file.commit())
	{
		QString log = QString("Commit file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	result = true;
	return result;
}

/*
	只读 XML 抬头：流式解析到第一个 BaseInfo 元素就停。
	- 不用 QDomDocument：一份 CL.xml 600 KB / 4178 个 SymbolItem，为了取一个版本号不值当；
	- 解析失败（半截文件、不是 XML）时 ok=false，调用方按"未解析"处理。
*/
ElfXmlHeadInfo readElfXmlHead(const QString &xmlPath)
{
	ElfXmlHeadInfo head;

	QFile file(xmlPath);
	if (!file.open(QFile::ReadOnly))
	{
		return head;
	}

	QXmlStreamReader reader(&file);
	while (!reader.atEnd())
	{
		reader.readNext();
		if (!reader.isStartElement())
		{
			continue;
		}

		if (reader.name() == QLatin1String("BaseInfo"))
		{
			const QXmlStreamAttributes attrs = reader.attributes();
			QString versionText = attrs.value(QLatin1String("parserversion")).toString();
			head.parserVersion = versionText.isEmpty() ? -1 : versionText.toInt();
			head.modifiedTime = attrs.value(QLatin1String("modifiedtime")).toString();
			head.filePath = reader.readElementText();
			head.ok = true;
			break;
		}
	}

	if (reader.hasError())
	{
		head.ok = false;
	}

	return head;
}

void ElfFileBaseInfo::parseFromFile(const QString &filePath)
{
	QFileInfo fileInfo(filePath);

	m_fileName = fileInfo.fileName();
	m_filePath = filePath;
	m_fileSize = fileInfo.size();

	m_createTime = fileInfo.birthTime();
	m_modifiedTime = fileInfo.lastModified();

	/* S15：新解析出来的产物一定带当前规则版本，随 BaseInfo 一起落盘 */
	m_parserVersion = CurrentElfParseVersion;
}

const QString ElfFileInfo::getElfFile() const
{
	QString fileName = m_baseInfo.m_fileName;
	QFileInfo fileInfo(fileName);

	QString elfFile = fileInfo.baseName();
	return elfFile;
}
