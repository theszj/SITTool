#pragma once

/*
	极小 XML 文档（只支持"属性承载数据"的子集）

	为什么不用 QDomDocument：
		调试配置的读写逻辑（模型 <-> 文本）是本步唯一要验的东西，如果直接依赖 Qt，
		就只能在你开着 VS 的机器上验。这里把"文本层"独立出来，Qt 只在 U16 里做两件事：
		QFile::readAll() / write()，不参与任何映射逻辑。

	只支持（够用即止，**不要拿它读外部 XML**）：
		· XML 声明  <?xml version="1.0" encoding="UTF-8"?>（可省）
		· 元素          <tag a="1" b="2"> ... </tag>
		· 自闭合元素    <tag a="1"/>
		· 注释          <!-- ... -->
		· 属性值里的实体  &amp; &lt; &gt; &quot; &apos; &#NN; &#xNN;
	不支持（遇到即报错，不猜）：
		· 文本节点（除空白）、CDATA、DTD、命名空间、处理指令
		· 单引号属性值（写的时候一律用双引号，读的时候也要求双引号）

	所有数据都放在属性里，因此不存在"空白字符要不要保留"的问题。
*/

#include <stdint.h>
#include <string>
#include <vector>

struct XmlAttr
{
	std::string name;
	std::string value;
};

struct XmlNode
{
	std::string tag;
	std::vector<XmlAttr> attrs;
	std::vector<XmlNode> children;

	/* 设置/覆盖属性（保持首次插入的顺序） */
	void setAttr(const std::string &name, const std::string &value);

	/* 取属性值；不存在返回 NULL */
	const std::string *attr(const std::string &name) const;

	/* 取/加子元素 */
	XmlNode *addChild(const std::string &tag);
	const XmlNode *findChild(const std::string &tag) const;

	/* 序列化：indent 为当前缩进层数（每层 2 空格）。
	   输出以 "\n" 结尾；调用方自行决定行尾。 */
	std::string toXml(int indent = 0) const;
};

/* 解析：成功返回 true；失败时 error 带行号与原因（UTF-8 文本，显示侧 fromLocal8Bit） */
bool parseXml(const std::string &text, XmlNode &root, std::string &error);

/* 属性值转义 / 反转义（公开出来便于测试与日志显示） */
std::string escapeXml(const std::string &s);
bool unescapeXml(const std::string &s, std::string &out);

/* 数字解析：接受十进制与 0x 前缀十六进制；解析失败返回 false */
bool parseU32(const std::string &text, uint32_t &out);
bool parseU16(const std::string &text, uint16_t &out);
bool parseU8(const std::string &text, uint8_t &out);
