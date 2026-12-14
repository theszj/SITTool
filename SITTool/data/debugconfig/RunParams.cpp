#include "RunParams.h"

#include "MiniXml.h"

#include <sstream>

namespace
{
	/* 值域（工程合理性，不是协议约束） */
	const uint32_t kFragMin = 50;
	const uint32_t kFragMax = 5000;
	const uint32_t kCommitMin = 200;
	const uint32_t kCommitMax = 60000;
	const uint32_t kRxMin = 500;
	const uint32_t kRxMax = 120000;

	/* 读一个 uint32 属性：
	   · 属性不存在 → missing=true，out 保持原值（"没写"等于"用默认"）
	   · 属性存在但不是合法数字 → 返回 false，error 指出是哪个属性 */
	bool readAttrU32(const XmlNode &root, const char *name, uint32_t &out,
					 std::string &error, bool &missing)
	{
		missing = false;

		const std::string *value = root.attr(name);
		if (value == NULL)
		{
			missing = true;
			return true;
		}

		uint32_t parsed = 0;
		if (!parseU32(*value, parsed))
		{
			error = std::string("属性 ") + name + " 不是合法数字：" + *value;
			return false;
		}

		out = parsed;
		return true;
	}

	void clampOne(const char *name, uint32_t &value, uint32_t lo, uint32_t hi,
				  std::vector<std::string> *notes)
	{
		if (value >= lo && value <= hi)
		{
			return;
		}

		const uint32_t old = value;
		value = (value < lo) ? lo : hi;

		if (notes != NULL)
		{
			std::ostringstream os;
			os << name << "=" << old << " 超出 [" << lo << ", " << hi
			   << "]，已按 " << value << " 处理";
			notes->push_back(os.str());
		}
	}

	/* 进程级存储：函数内静态，首次使用时用默认值初始化 */
	RunParamsValues &rpStorage()
	{
		static RunParamsValues s = rpDefaults();
		return s;
	}
}

RunParamsValues rpDefaults()
{
	RunParamsValues v;
	v.fragTimeoutMs = 200;
	v.commitTimeoutMs = 2000;
	v.rxTimeoutMs = 3000;
	return v;
}

bool rpParse(const std::string &xmlText, RunParamsValues &out, std::string &error)
{
	error.clear();

	XmlNode root;
	std::string xmlError;
	if (!parseXml(xmlText, root, xmlError))
	{
		error = "XML 解析失败：" + xmlError;
		return false;
	}

	if (root.tag != "RunParams")
	{
		error = "根元素应为 <RunParams>，实际是 <" + root.tag + ">";
		return false;
	}

	/* 三个属性互不牵连：写坏一个就整份不用，不带着半份配置往下跑 */
	bool missing = false;
	if (!readAttrU32(root, "fragTimeoutMs", out.fragTimeoutMs, error, missing))
	{
		return false;
	}
	if (!readAttrU32(root, "commitTimeoutMs", out.commitTimeoutMs, error, missing))
	{
		return false;
	}
	if (!readAttrU32(root, "rxTimeoutMs", out.rxTimeoutMs, error, missing))
	{
		return false;
	}

	return true;
}

std::string rpSerialize(const RunParamsValues &v)
{
	std::ostringstream os;
	os << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	   << "<!--\n"
	   << "  W5000 控制律集成测试验证设备 · 上位机运行参数\n"
	   << "\n"
	   << "  这三个值只影响上位机的判定口径，**不下发给目标机**：\n"
	   << "    fragTimeoutMs    下发单片的停等超时（等不到 ack 就重发，3 次用尽判失败）\n"
	   << "    commitTimeoutMs  整包回执超时（等 CfgAck 的 0xFFFF）\n"
	   << "    rxTimeoutMs      回传中断判定：连续这么久没收到回传帧就算断\n"
	   << "\n"
	   << "  单位毫秒。出厂默认 200 / 2000 / 3000（与引入配置前的代码常量一致）。\n"
	   << "  改完要重启上位机才生效 —— 与\"配置编译后才下发\"的口径一致。\n"
	   << "  值域：分片 [50, 5000]、整包 [200, 60000]、回传 [500, 120000]，越界按边界处理。\n"
	   << "-->\n"
	   << "<RunParams fragTimeoutMs=\"" << v.fragTimeoutMs << "\""
	   << " commitTimeoutMs=\"" << v.commitTimeoutMs << "\""
	   << " rxTimeoutMs=\"" << v.rxTimeoutMs << "\"/>\n";
	return os.str();
}

RunParamsValues rpClamp(const RunParamsValues &in, std::vector<std::string> *notes)
{
	RunParamsValues out = in;
	clampOne("fragTimeoutMs", out.fragTimeoutMs, kFragMin, kFragMax, notes);
	clampOne("commitTimeoutMs", out.commitTimeoutMs, kCommitMin, kCommitMax, notes);
	clampOne("rxTimeoutMs", out.rxTimeoutMs, kRxMin, kRxMax, notes);
	return out;
}

const RunParamsValues &rpCurrent()
{
	return rpStorage();
}

void rpSetCurrent(const RunParamsValues &v)
{
	rpStorage() = v;
}
