#include "TsStructure.h"

#include <string.h>

namespace ts
{

namespace
{

const char *const kPrefix = "ELFStructure:";
const size_t kPrefixLen = 13;		/* strlen("ELFStructure:")，编译期常量，不用 strlen 以免依赖运行库 */

/* 去首尾 ASCII 空白（空格 / 制表 / CR / LF）。文件名里不会有这些字符。 */
std::string trimAscii(const std::string &s)
{
	size_t b = 0;
	size_t e = s.size();
	while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
	{
		++b;
	}
	while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
	{
		--e;
	}
	return s.substr(b, e - b);
}

char asciiLower(char c)
{
	return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* 大小写不敏感比较（只对 ASCII 有意义；ELF 文件名不会出现非 ASCII） */
bool equalsNoCase(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
	{
		return false;
	}
	for (size_t i = 0; i < a.size(); ++i)
	{
		if (asciiLower(a[i]) != asciiLower(b[i]))
		{
			return false;
		}
	}
	return true;
}

/* 应答文本长度估算：前缀 + 名字（含逗号）+ ",OK"/",FAILED" */
size_t replyLenFor(const std::vector<std::string> &names)
{
	size_t n = kPrefixLen + 8;			/* 前缀 + ",FAILED"（比 ",OK" 长） */
	for (size_t i = 0; i < names.size(); ++i)
	{
		n += names[i].size() + 1;
	}
	return n;
}

} /* namespace */

StructureResult::StructureResult()
	: prefixOk(false)
	, listEmpty(true)
	, truncated(false)
	, ok(false)
{
}

bool parseStructureRequest(const char *payload, size_t len, StructureResult &out,
						   std::string *why)
{
	out = StructureResult();

	if (why != NULL)
	{
		why->clear();
	}

	if (payload == NULL || len == 0)
	{
		if (why != NULL)
			*why = "负载为空";
		return false;
	}

	if (len < kPrefixLen || memcmp(payload, kPrefix, kPrefixLen) != 0)
	{
		if (why != NULL)
			*why = "前缀不是 ELFStructure:";
		return false;
	}

	out.prefixOk = true;

	/* 手动扫描而不是 split：负载没有 NUL 结尾，且要边扫边做长度/条数限制。
	   末尾补一个分隔符，统一处理"最后一个名字后面没有逗号"的情况。 */
	std::string cur;
	for (size_t i = kPrefixLen; i <= len; ++i)
	{
		const char c = (i < len) ? payload[i] : ',';
		if (c != ',')
		{
			cur.push_back(c);
			continue;
		}

		const std::string name = trimAscii(cur);
		cur.clear();
		if (name.empty())
		{
			continue;			/* 空项（"a,,b" / 末尾逗号）直接丢 */
		}

		if (out.received.size() >= (size_t)kStructMaxNames)
		{
			out.truncated = true;
			continue;
		}

		if (name.size() > (size_t)kStructMaxNameLen)
		{
			out.truncated = true;
			out.received.push_back(name.substr(0, (size_t)kStructMaxNameLen));
			continue;
		}

		out.received.push_back(name);
	}

	out.listEmpty = out.received.empty();
	return true;
}

void verifyStructureExpected(const std::vector<std::string> &expected, StructureResult &out)
{
	out.unexpected.clear();

	if (!expected.empty())
	{
		for (size_t i = 0; i < out.received.size(); ++i)
		{
			bool found = false;
			for (size_t k = 0; k < expected.size(); ++k)
			{
				if (equalsNoCase(out.received[i], expected[k]))
				{
					found = true;
					break;
				}
			}
			if (!found)
			{
				out.unexpected.push_back(out.received[i]);
			}
		}
	}
	/* expected 为空 = 全接受（00 §7 TS13），unexpected 保持空 */

	out.ok = out.prefixOk && !out.listEmpty && !out.truncated && out.unexpected.empty();

	/* 应答装不下（极端长名单）：按失败回空名单，别让组帧失败——
	   那样上位机只能看到"等超时"，分不清是目标机没实现还是报文太大。 */
	const std::vector<std::string> &names = out.ok ? out.received : out.unexpected;
	if (replyLenFor(names) > (size_t)kStructMaxReplyLen)
	{
		out.truncated = true;
		out.ok = false;
		out.unexpected.clear();
	}
}

std::string buildStructureReply(const StructureResult &r)
{
	std::string reply(kPrefix);

	const std::vector<std::string> &names = r.ok ? r.received : r.unexpected;
	for (size_t i = 0; i < names.size(); ++i)
	{
		if (i != 0)
		{
			reply.push_back(',');
		}
		reply += names[i];
	}

	reply += r.ok ? ",OK" : ",FAILED";
	return reply;
}

std::string handleStructureRequest(const char *payload, size_t len,
								   const std::vector<std::string> &expected,
								   StructureResult &out, std::string *why)
{
	parseStructureRequest(payload, len, out, why);
	verifyStructureExpected(expected, out);
	return buildStructureReply(out);
}

} /* namespace ts */
