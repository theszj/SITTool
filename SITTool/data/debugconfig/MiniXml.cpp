#include "MiniXml.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------
 * XmlNode
 * ------------------------------------------------------------------ */

void XmlNode::setAttr(const std::string &name, const std::string &value)
{
	for (size_t i = 0; i < attrs.size(); ++i)
	{
		if (attrs[i].name == name)
		{
			attrs[i].value = value;
			return;
		}
	}
	XmlAttr a;
	a.name = name;
	a.value = value;
	attrs.push_back(a);
}

const std::string *XmlNode::attr(const std::string &name) const
{
	for (size_t i = 0; i < attrs.size(); ++i)
	{
		if (attrs[i].name == name)
		{
			return &attrs[i].value;
		}
	}
	return NULL;
}

XmlNode *XmlNode::addChild(const std::string &childTag)
{
	XmlNode n;
	n.tag = childTag;
	children.push_back(n);
	return &children.back();
}

const XmlNode *XmlNode::findChild(const std::string &childTag) const
{
	for (size_t i = 0; i < children.size(); ++i)
	{
		if (children[i].tag == childTag)
		{
			return &children[i];
		}
	}
	return NULL;
}

std::string XmlNode::toXml(int indent) const
{
	std::string pad((size_t)indent * 2, ' ');
	std::string out = pad + "<" + tag;

	for (size_t i = 0; i < attrs.size(); ++i)
	{
		out += " " + attrs[i].name + "=\"" + escapeXml(attrs[i].value) + "\"";
	}

	if (children.empty())
	{
		out += "/>\n";
		return out;
	}

	out += ">\n";
	for (size_t i = 0; i < children.size(); ++i)
	{
		out += children[i].toXml(indent + 1);
	}
	out += pad + "</" + tag + ">\n";
	return out;
}

/* ------------------------------------------------------------------
 * 转义
 * ------------------------------------------------------------------ */

std::string escapeXml(const std::string &s)
{
	std::string out;
	out.reserve(s.size() + 8);
	for (size_t i = 0; i < s.size(); ++i)
	{
		switch (s[i])
		{
		case '&':	out += "&amp;";	break;
		case '<':	out += "&lt;";	break;
		case '>':	out += "&gt;";	break;
		case '"':	out += "&quot;";	break;
		case '\'':	out += "&apos;";	break;
		default:	out += s[i];	break;
		}
	}
	return out;
}

static void appendUtf8(std::string &out, unsigned long cp)
{
	if (cp < 0x80)
	{
		out += (char)cp;
	}
	else if (cp < 0x800)
	{
		out += (char)(0xC0 | (cp >> 6));
		out += (char)(0x80 | (cp & 0x3F));
	}
	else if (cp < 0x10000)
	{
		out += (char)(0xE0 | (cp >> 12));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	}
	else
	{
		out += (char)(0xF0 | (cp >> 18));
		out += (char)(0x80 | ((cp >> 12) & 0x3F));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	}
}

bool unescapeXml(const std::string &s, std::string &out)
{
	out.clear();
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i)
	{
		if (s[i] != '&')
		{
			out += s[i];
			continue;
		}
		const size_t semi = s.find(';', i + 1);
		if (semi == std::string::npos || semi - i > 10)
		{
			return false;
		}
		const std::string ent = s.substr(i + 1, semi - i - 1);
		if (ent == "amp")			out += '&';
		else if (ent == "lt")		out += '<';
		else if (ent == "gt")		out += '>';
		else if (ent == "quot")		out += '"';
		else if (ent == "apos")		out += '\'';
		else if (!ent.empty() && ent[0] == '#')
		{
			unsigned long cp = 0;
			char *end = NULL;
			if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
			{
				cp = strtoul(ent.c_str() + 2, &end, 16);
			}
			else
			{
				cp = strtoul(ent.c_str() + 1, &end, 10);
			}
			if (end == NULL || *end != '\0' || cp == 0 || cp > 0x10FFFF)
			{
				return false;
			}
			appendUtf8(out, cp);
		}
		else
		{
			return false;
		}
		i = semi;
	}
	return true;
}

/* ------------------------------------------------------------------
 * 数字
 * ------------------------------------------------------------------ */

static bool parseULong(const std::string &text, unsigned long maxValue, unsigned long &out)
{
	if (text.empty())
	{
		return false;
	}

	/* Reject a leading minus sign (also after blanks): strtoul("-1") silently
	   returns ULONG_MAX, which would turn addr="-1" into 0xFFFFFFFF with no
	   error at all - a hand-edited config typo must not become a valid address. */
	{
		size_t k = 0;
		while (k < text.size() && (text[k] == ' ' || text[k] == '	'))
		{
			++k;
		}
		if (k < text.size() && text[k] == '-')
		{
			return false;
		}
	}
	char *end = NULL;
	/* ULONG_MAX 在 32 位平台恰好等于 parseU32 的 maxValue，溢出饱和无法靠
	   v > maxValue 发现，必须看 errno（ERANGE）。 */
	errno = 0;
	const unsigned long v = strtoul(text.c_str(), &end, 0);	/* base 0：支持 0x 前缀 */
	if (end == text.c_str() || end == NULL || *end != '\0' || errno == ERANGE)
	{
		return false;
	}
	if (v > maxValue)
	{
		return false;
	}
	out = v;
	return true;
}

bool parseU32(const std::string &text, uint32_t &out)
{
	unsigned long v = 0;
	if (!parseULong(text, 0xFFFFFFFFUL, v))
	{
		return false;
	}
	out = (uint32_t)v;
	return true;
}

bool parseU16(const std::string &text, uint16_t &out)
{
	unsigned long v = 0;
	if (!parseULong(text, 0xFFFFUL, v))
	{
		return false;
	}
	out = (uint16_t)v;
	return true;
}

bool parseU8(const std::string &text, uint8_t &out)
{
	unsigned long v = 0;
	if (!parseULong(text, 0xFFUL, v))
	{
		return false;
	}
	out = (uint8_t)v;
	return true;
}

/* ------------------------------------------------------------------
 * 解析
 * ------------------------------------------------------------------ */

namespace
{

class Parser
{
public:
	explicit Parser(const std::string &t) : text(t), pos(0), line(1) {}

	bool run(XmlNode &root, std::string &error)
	{
		/* 跳过 UTF-8 BOM */
		if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
			(unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
		{
			pos = 3;
		}

		skipWsComments();
		if (starts("<?xml"))
		{
			if (!skipUntil("?>"))
			{
				return fail(error, "XML 声明未闭合");
			}
			skipWsComments();
		}
		if (!parseNode(root, error))
		{
			return false;
		}
		skipWsComments();
		if (pos != text.size())
		{
			return fail(error, "根元素之后还有多余内容");
		}
		return true;
	}

private:
	bool fail(std::string &error, const char *what)
	{
		char buf[64];
		sprintf(buf, "第 %d 行：", line);
		error = std::string(buf) + what;
		return false;
	}

	bool starts(const char *s) const
	{
		const size_t n = strlen(s);
		return text.compare(pos, n, s) == 0;
	}

	void advance()
	{
		if (pos < text.size())
		{
			if (text[pos] == '\n')
			{
				++line;
			}
			++pos;
		}
	}

	bool skipUntil(const char *marker)
	{
		const size_t n = strlen(marker);
		while (pos + n <= text.size())
		{
			if (text.compare(pos, n, marker) == 0)
			{
				for (size_t k = 0; k < n; ++k)
				{
					advance();
				}
				return true;
			}
			advance();
		}
		return false;
	}

	void skipWsComments()
	{
		for (;;)
		{
			while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' ||
										 text[pos] == '\r' || text[pos] == '\n'))
			{
				advance();
			}
			if (starts("<!--"))
			{
				if (!skipUntil("-->"))
				{
					return;
				}
				continue;
			}
			return;
		}
	}

	static bool isNameStart(char c)
	{
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
	}

	static bool isNameChar(char c)
	{
		return isNameStart(c) || (c >= '0' && c <= '9') || c == '.' || c == ':' || c == '-';
	}

	bool readName(std::string &out)
	{
		out.clear();
		if (pos >= text.size() || !isNameStart(text[pos]))
		{
			return false;
		}
		while (pos < text.size() && isNameChar(text[pos]))
		{
			out += text[pos];
			++pos;
		}
		return true;
	}

	bool parseAttrs(XmlNode &node, bool &selfClosed, std::string &error)
	{
		selfClosed = false;
		for (;;)
		{
			skipWsComments();
			if (pos >= text.size())
			{
				return fail(error, "元素未闭合");
			}
			if (text[pos] == '>')
			{
				advance();
				return true;
			}
			if (text[pos] == '/' && pos + 1 < text.size() && text[pos + 1] == '>')
			{
				advance();
				advance();
				selfClosed = true;
				return true;
			}

			std::string name;
			if (!readName(name))
			{
				return fail(error, "属性名非法");
			}
			skipWsComments();
			if (pos >= text.size() || text[pos] != '=')
			{
				return fail(error, "属性名后缺少 =");
			}
			advance();
			skipWsComments();
			if (pos >= text.size() || text[pos] != '"')
			{
				return fail(error, "属性值必须用双引号");
			}
			advance();
			std::string raw;
			while (pos < text.size() && text[pos] != '"')
			{
				raw += text[pos];
				advance();
			}
			if (pos >= text.size())
			{
				return fail(error, "属性值未闭合");
			}
			advance();	/* 关闭引号 */

			std::string value;
			if (!unescapeXml(raw, value))
			{
				return fail(error, "属性值里的实体非法");
			}
			node.setAttr(name, value);
		}
	}

	bool parseNode(XmlNode &node, std::string &error)
	{
		if (pos >= text.size() || text[pos] != '<')
		{
			return fail(error, "应以 < 开始元素");
		}
		advance();

		if (!readName(node.tag))
		{
			return fail(error, "元素名非法");
		}

		bool selfClosed = false;
		if (!parseAttrs(node, selfClosed, error))
		{
			return false;
		}
		if (selfClosed)
		{
			return true;
		}

		for (;;)
		{
			skipWsComments();
			if (pos >= text.size())
			{
				return fail(error, "元素未闭合");
			}
			if (text[pos] == '<' && pos + 1 < text.size() && text[pos + 1] == '/')
			{
				advance();
				advance();
				std::string closeTag;
				if (!readName(closeTag))
				{
					return fail(error, "结束标签名非法");
				}
				if (closeTag != node.tag)
				{
					return fail(error, "结束标签与开始标签不匹配");
				}
				skipWsComments();
				if (pos >= text.size() || text[pos] != '>')
				{
					return fail(error, "结束标签未闭合");
				}
				advance();
				return true;
			}
			if (text[pos] != '<')
			{
				return fail(error, "不支持文本节点（数据请放属性里）");
			}
			XmlNode child;
			if (!parseNode(child, error))
			{
				return false;
			}
			node.children.push_back(child);
		}
	}

	const std::string &text;
	size_t pos;
	int line;
};

}	/* namespace */

bool parseXml(const std::string &text, XmlNode &root, std::string &error)
{
	root = XmlNode();
	error.clear();
	Parser p(text);
	return p.run(root, error);
}
