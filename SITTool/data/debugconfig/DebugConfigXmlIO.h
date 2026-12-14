#pragma once

/*
	运行配置的 XML 读写（DebugConfigDocument <-> 文本）

	分工：
		· 本文件只做「模型 <-> XML 文本」，不碰文件系统、不碰 Qt。
		  文件读写留给上层（U16 用 QFile，避免 std::ofstream 在中文路径下的编码问题）。
		· 显示属性（配置名、变量显示名、单位、备注）**只存在 XML 里**，
		  不进入 DebugConfig 的字节流，因此改名/改单位不会改变下发内容（有断言保证）。

	对齐规则（重要）：
		pointMeta / sampleMeta / writeMeta / waveMeta 与 cfg 里同名容器**按下标对齐**。
		条目数多于 meta 时，缺的部分按空串处理（不报错）；meta 多于条目时多的忽略。
		这样界面上"新增一行但还没填名字"不会变成保存失败。
*/

#include <string>
#include <vector>

#include "DebugConfig.h"
#include "DebugConfigValidator.h"

/* 单条目的显示属性（都不进字节流） */
struct EntryMeta
{
	std::string name;	// 显示名（如"俯仰角速率"）
	std::string unit;	// 单位（如"deg/s"）
	std::string note;	// 备注
};

/* 一份完整的运行配置文档 = 模型 + 显示属性 */
struct DebugConfigDocument
{
	DebugConfig cfg;

	std::string name;	// 配置名（如"3 号试验-纵向通道"）
	std::string note;	// 整体备注

	std::vector<EntryMeta> pointMeta;
	std::vector<EntryMeta> sampleMeta;
	std::vector<EntryMeta> writeMeta;
	std::vector<EntryMeta> waveMeta;
};

/* 序列化成 XML 文本（UTF-8，行尾 \n；调用方按需转 CRLF） */
std::string debugConfigToXml(const DebugConfigDocument &doc);

/* 从 XML 文本解析。成功返回 true；失败时 errors 带 (组别, 条目下标, 错误码, 字段) */
bool debugConfigFromXml(const std::string &text, DebugConfigDocument &doc,
						std::vector<DcError> &errors);
