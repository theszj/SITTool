#pragma once

/*
	ELF工具
*/

#include <QString>
#include <QDir>
#include <QFile>
#include <QList>
#include <QFileInfo>

#include "../../SITToolTools.h"
#include "GDB/GVAddressInfo.h"

const QString GlobalVarNameAddressFileName = QString("GlobalVarNameAddress.xml");

const QString getElfBasePath();	// {app}/data/ELF/ELFList
bool createElfBasePath();

QList<QString> getElfFileList(); // 返回保存的Elf文件列表

/* 根据 elf 文件 + CPU，获取解析产物 xml 路径。

   注意：解析产物是**按 CPU 分子目录**存的（<configs>/ElfFile/ParseXML/<CPU>/<elf>.xml），
   而旧版签名只有 elfFile、拼出来的是平铺路径 ParseXML/<elf>.xml —— 那两个平铺文件
   （CL.xml / hello.xml）是历史遗留，真实产物不在那儿。结果就是"存在性判断永远为假"，
   每次点确认都全量重解析，S15 的 parserversion 判断压根没被触发过。
   这里改成显式要 CPU，避免再拼错。 */
QString getElfFileInfoXmlPath(const QString &cpuName, const QString &elfFile);
QString getGVAddressXmlPath(const QString &elfFile, const QString &cpuName);

// 根据elfFile，获取GVAddressInfo
bool getGVAddressInfoWithElfFile(const QString &elfFile, const QString &cpuName, GVAddressInfo &addressInfo);
bool saveGVAddressInfoWithElfFile(const QString &elfFile, const QString &cpuName, const GVAddressInfo &addressInfo);
