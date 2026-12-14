/*
	check_config_compile.cpp —— 用真实配置文件离线跑一遍"编译链"，
	回答"下发配置到底卡在哪一步"（不需要起上位机）。

	它照抄 DebugConfigUI::compileForCpu 的调用顺序：
	  debugConfigFromXml() → dcApplyDerivedPoints() → compileDebugConfig()
	编译失败就把错误码逐条打出来，与界面弹窗同一个来源。

	用法：
	  g++ -std=c++11 -O0 -o check_config_compile.exe check_config_compile.cpp \
	      ../../SITTool/data/debugconfig/DebugConfigXmlIO.cpp \
	      ../../SITTool/data/debugconfig/MiniXml.cpp \
	      ../../SITTool/data/debugconfig/DebugConfigCompiler.cpp \
	      ../../SITTool/data/debugconfig/DebugConfigValidator.cpp \
	      ../../SITTool/data/debugconfig/PlatformProfile.cpp \
	      ../../SITTool/data/debugconfig/DcPointDerive.cpp \
	      ../../SITTool/data/debugconfig/DebugConfigCodec.cpp \
	      ../../SITTool/data/ElfAbiProbe.cpp \
	      ../../shared/proto/crc16.c
	  ./check_config_compile.exe <配置目录>      # 默认 ../x64/Debug/SITTool/configs
*/

#include "../../SITTool/data/debugconfig/DebugConfigXmlIO.h"
#include "../../SITTool/data/debugconfig/DebugConfigCompiler.h"
#include "../../SITTool/data/debugconfig/DebugConfigValidator.h"
#include "../../SITTool/data/debugconfig/PlatformProfile.h"
#include "../../SITTool/data/debugconfig/DcPointDerive.h"

#include <stdio.h>
#include <fstream>
#include <sstream>
#include <string>

static std::string readAll(const std::string &path)
{
	std::ifstream in(path.c_str(), std::ios::binary);
	if (!in)
	{
		return std::string();
	}
	std::ostringstream os;
	os << in.rdbuf();
	return os.str();
}

static void printErrors(const char *tag, const std::vector<DcError> &errs)
{
	for (size_t i = 0; i < errs.size(); ++i)
	{
		const DcError &e = errs[i];
		printf("    [%s] 码=%d (%s) 组=%d 下标=%d 字段=%s\n",
			   tag, int(e.code), dcErrorText(e.code), int(e.group), e.index,
			   e.field ? e.field : "");
	}
}

int main(int argc, char **argv)
{
	const std::string dir = (argc > 1) ? std::string(argv[1])
									   : std::string("../../x64/Debug/SITTool/configs");

	printf("配置目录：%s\n\n", dir.c_str());

	/* 1) 平台表 */
	PlatformProfile profile;
	std::vector<DcError> perr;
	const std::string profileText = readAll(dir + "/PlatformProfile.xml");
	if (profileText.empty())
	{
		printf("PlatformProfile.xml 读不到，停\n");
		return 2;
	}
	parsePlatformProfile(profileText, profile, perr);
	printf("平台表：%zu 个错误，%zu 个程序点\n", perr.size(), profile.points.size());
	printErrors("profile", perr);
	for (size_t i = 0; i < profile.points.size(); ++i)
	{
		const ProfilePoint &p = profile.points[i];
		printf("    点 %d addr=0x%08X src=%d %s\n",
			   int(p.ppId), p.addr, int(p.addrSource), p.enable ? "enable" : "disable");
	}
	printf("\n");

	/* 2) 每台配置 */
	for (int cpu = 0; cpu <= 5; ++cpu)
	{
		char name[512];
		sprintf(name, "%s/DebugConfig-%d.xml", dir.c_str(), cpu);
		const std::string text = readAll(name);
		if (text.empty())
		{
			printf("CPU%d：%s（无配置文件，跳过）\n\n", cpu, name);
			continue;
		}

		DebugConfigDocument doc;
		std::vector<DcError> xerr;
		if (!debugConfigFromXml(text, doc, xerr))
		{
			printf("CPU%d：XML 解析失败\n", cpu);
			printErrors("xml", xerr);
			printf("\n");
			continue;
		}

		DebugConfig cfg = doc.cfg;
		cfg.cpuId = (uint8_t)cpu;

		std::vector<DcError> derr;
		dcApplyDerivedPoints(cfg, profile, derr);

		CompileOptions opts;
		opts.seq = 1;

		CompiledConfig out;
		std::vector<DcError> cerr;
		const bool ok = compileDebugConfig(cfg, out, cerr, opts);

		printf("CPU%d：%s  点=%zu 采集=%zu 写回=%zu 波形=%zu  字节=%zu\n",
			   cpu, ok ? "编译通过" : "编译失败",
			   cfg.points.size(), cfg.samples.size(), cfg.writes.size(), cfg.waves.size(),
			   ok ? out.blob.size() : 0u);

		if (!derr.empty())
		{
			printf("  推导点的错误：\n");
			printErrors("derive", derr);
		}
		if (!cerr.empty())
		{
			printf("  编译错误：\n");
			printErrors("compile", cerr);
		}
		printf("\n");
	}

	return 0;
}
