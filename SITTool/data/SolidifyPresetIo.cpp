#include "SolidifyPresetIo.h"

#include <string.h>

namespace ts
{

namespace
{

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

/* 按 ">>" 拆成恰好 3 段：找不到第二段或还有第三段 → 不是 v2 行 */
bool splitThree(const std::string &line, std::string &a, std::string &b, std::string &c)
{
	const size_t p1 = line.find(">>");
	if (p1 == std::string::npos)
	{
		return false;
	}
	const size_t p2 = line.find(">>", p1 + 2);
	if (p2 == std::string::npos)
	{
		return false;		/* v1：只有两段 */
	}
	if (line.find(">>", p2 + 2) != std::string::npos)
	{
		return false;		/* 多出来的段：坏行 */
	}

	a = trimAscii(line.substr(0, p1));
	b = trimAscii(line.substr(p1 + 2, p2 - p1 - 2));
	c = trimAscii(line.substr(p2 + 2));
	return true;
}

bool tooLong(const std::string &s)
{
	return s.size() > (size_t)kSolidifyPresetMaxField;
}

} /* namespace */

bool parseSolidifyPresetText(const std::string &text,
							 std::vector<SolidifyPresetEntry> &out,
							 int *skippedOld)
{
	out.clear();
	if (skippedOld != NULL)
	{
		*skippedOld = 0;
	}

	size_t pos = 0;
	while (pos <= text.size())
	{
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
		{
			end = text.size();
		}

		const std::string line = trimAscii(text.substr(pos, end - pos));
		pos = end + 1;

		if (line.empty())
		{
			continue;
		}

		SolidifyPresetEntry e;
		if (!splitThree(line, e.cpu, e.binPath, e.addrText)
			|| e.cpu.empty()
			|| tooLong(e.cpu) || tooLong(e.binPath) || tooLong(e.addrText))
		{
			if (skippedOld != NULL)
			{
				++(*skippedOld);
			}
			continue;
		}

		out.push_back(e);
	}

	return true;
}

std::string buildSolidifyPresetText(const std::vector<SolidifyPresetEntry> &entries)
{
	std::string out;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		if (entries[i].cpu.empty())
		{
			continue;
		}
		out += entries[i].cpu;
		out += ">>";
		out += entries[i].binPath;
		out += ">>";
		out += entries[i].addrText;
		out += "\n";
	}
	return out;
}

} /* namespace ts */
