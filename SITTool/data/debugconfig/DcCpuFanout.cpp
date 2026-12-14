#include "DcCpuFanout.h"

#include <cstdio>

namespace
{
/* 条目相等判断：不比 slot（编译期逐台独立分配）与 samples[].cpuId（本来就该不同）。
   varName 要比：地址相同但符号名不同，说明两台指的很可能不是同一个变量（不同 ELF / 改错了），
   这种差异必须暴露出来，不能被当成"内容相同"直接覆盖掉。 */
bool sampleEqual(const SampleItem &a, const SampleItem &b)
{
	return a.varId == b.varId && a.addr == b.addr && a.type == b.type
		&& a.width == b.width && a.ppId == b.ppId && a.varName == b.varName;
}

bool writeEqual(const WriteItem &a, const WriteItem &b)
{
	return a.addr == b.addr && a.type == b.type && a.width == b.width
		&& a.targetValue == b.targetValue
		&& a.startCycle == b.startCycle && a.endCycle == b.endCycle
		&& a.ppId == b.ppId && a.varName == b.varName;
}

bool waveEqual(const WaveItem &a, const WaveItem &b)
{
	return a.waveType == b.waveType && a.targetType == b.targetType
		&& a.targetWidth == b.targetWidth && a.amp == b.amp
		&& a.freq == b.freq && a.freqEnd == b.freqEnd
		&& a.startCycle == b.startCycle && a.endCycle == b.endCycle
		&& a.targetAddr == b.targetAddr && a.injectMode == b.injectMode
		&& a.ppId == b.ppId && a.varName == b.varName;
}

/* 按行序逐条对齐比较：前 min(n) 行逐行判等，超出的算"仅某一侧有"。
   不做集合匹配（同一条目在不同行的顺序差异也算差异）——配置是有序的，
   行序变了字节流就变了，不该被当成"内容相同"。 */
template <typename T>
void compareRows(const std::vector<T> &src, const std::vector<T> &dst,
				 bool (*eq)(const T &, const T &),
				 int &onlySrc, int &onlyDst, int &changed)
{
	onlySrc = 0;
	onlyDst = 0;
	changed = 0;

	const size_t n = (src.size() < dst.size()) ? src.size() : dst.size();
	for (size_t i = 0; i < n; ++i)
	{
		if (!eq(src[i], dst[i]))
		{
			++changed;
		}
	}

	if (src.size() > n)
	{
		onlySrc = (int)(src.size() - n);
	}
	if (dst.size() > n)
	{
		onlyDst = (int)(dst.size() - n);
	}
}

/* 把 "N 条xxx" 追加进摘要 */
void appendCount(std::string &text, int count, const char *what)
{
	if (count <= 0)
	{
		return;
	}
	if (!text.empty())
	{
		text += "、";
	}
	char buffer[64];
	std::snprintf(buffer, sizeof(buffer), "%d 条%s", count, what);
	text += buffer;
}
}

bool DcConfigDiff::hasDifference() const
{
	return totalDifference() > 0;
}

int DcConfigDiff::totalDifference() const
{
	const int total = sampleOnlySrc + sampleOnlyDst + sampleChanged
		+ writeOnlySrc + writeOnlyDst + writeChanged
		+ waveOnlySrc + waveOnlyDst + waveChanged;
	return total + (goDiffers ? 1 : 0);
}

std::string DcConfigDiff::summaryText() const
{
	std::string text;

	appendCount(text, sampleChanged, "采集不同");
	appendCount(text, sampleOnlySrc, "采集仅本台有");
	appendCount(text, sampleOnlyDst, "采集仅对方有");
	appendCount(text, writeChanged, "写回不同");
	appendCount(text, writeOnlySrc, "写回仅本台有");
	appendCount(text, writeOnlyDst, "写回仅对方有");
	appendCount(text, waveChanged, "波形不同");
	appendCount(text, waveOnlySrc, "波形仅本台有");
	appendCount(text, waveOnlyDst, "波形仅对方有");

	if (goDiffers)
	{
		if (!text.empty())
		{
			text += "、";
		}
		text += "GO 放行参数不同";
	}

	return text;
}

DcConfigDiff dcDiffConfig(const DebugConfig &src, const DebugConfig &dst)
{
	DcConfigDiff diff;

	compareRows(src.samples, dst.samples, &sampleEqual,
				diff.sampleOnlySrc, diff.sampleOnlyDst, diff.sampleChanged);
	compareRows(src.writes, dst.writes, &writeEqual,
				diff.writeOnlySrc, diff.writeOnlyDst, diff.writeChanged);
	compareRows(src.waves, dst.waves, &waveEqual,
				diff.waveOnlySrc, diff.waveOnlyDst, diff.waveChanged);

	diff.goDiffers = (src.goMode != dst.goMode) || (src.autoGoCycle != dst.autoGoCycle);

	return diff;
}

void dcFanoutConfig(const DebugConfig &src, int dstCpuId, DebugConfig &dst)
{
	dst.samples = src.samples;

	/* cpuId 必须改写成目标 CPU：这个字段决定回传数据回填到哪一台，
	   原样复制会让目标机的数据落到源 CPU 的槽位上。 */
	for (size_t i = 0; i < dst.samples.size(); ++i)
	{
		dst.samples[i].cpuId = (uint8_t)dstCpuId;
	}

	dst.writes = src.writes;
	dst.waves = src.waves;
	dst.goMode = src.goMode;
	dst.autoGoCycle = src.autoGoCycle;
	dst.cpuId = (uint8_t)dstCpuId;

	/* dst.points 保持原样：它不是"配置内容"，是各台从自己的条目推导出来的结果，
	   复制过去等于把别的机器的执行位置带过来。调用方会用 DcPointDerive 重推。 */
}

int dcCpuIndexFromName(const std::string &fullName)
{
	const std::string key("CPU");
	const size_t pos = fullName.rfind(key);
	if (pos == std::string::npos)
	{
		return -1;
	}

	size_t i = pos + key.size();
	if (i >= fullName.size())
	{
		return -1;
	}

	int value = 0;
	size_t digits = 0;
	while (i < fullName.size() && fullName[i] >= '0' && fullName[i] <= '9')
	{
		value = value * 10 + (int)(fullName[i] - '0');
		++i;
		++digits;
	}

	/* 只接受 1~2 位数字：多了说明这不是 CPU 序号（比如某个 IP 名字里带 CPU 后跟长数字） */
	if (digits == 0 || digits > 2)
	{
		return -1;
	}
	return value;
}
