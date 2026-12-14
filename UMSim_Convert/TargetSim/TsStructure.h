#ifndef TS_STRUCTURE_H
#define TS_STRUCTURE_H

/*
 * TsStructure.h —— 0x08 构型请求的解析与应答（TS13，纯 C++，无 Qt）
 *
 * 为什么单独一层：构型的全部判据（前缀、拆分、空表、期望名单、应答文本）
 * 都是纯字符串逻辑，埋在 TsInstance（带 Q_OBJECT）里就只能靠联网手测。
 * 拆出来后可 g++ 直接跑 ts13_test。
 *
 * 协议（00 §7 TS13 / 00 §4 命令表）：
 *   请求 0x08 负载：UTF-8 文本 "ELFStructure:a.elf,b.elf"
 *   应答 0x08 文本："ELFStructure:<名字,名字>,OK" 或 "ELFStructure:<坏名>,FAILED"
 *
 * 三条硬约束：
 *   1) 应答**只能是 ASCII/UTF-8、不能含中文**——上位机靠 contains("OK") 判成功
 *      （MulticastThreadWork.cpp:312）。失败文案里出现 "OK" 会被当成成功。
 *   2) 失败时只回**对不上的名字**；前缀错/空表没有名字可回 → "ELFStructure:,FAILED"。
 *   3) 期望名单为空 = 全接受（TargetSim.xml 未配 <ExpectedElf> 时的默认行为）。
 *
 * 本文件不 include proto_def.h：类型/端口常量只在 .cpp 里用。
 */

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace ts
{

/* 上限（仿真约定，不是协议值）：
   32 个名字足够 6 台各 1~2 个 ELF；128 字符覆盖 Windows 长文件名。
   超限不让它悄悄截断成"看起来成功"——置 truncated 并按失败处理。
   应答总长另设 400 B 上限：TsInstance 的应答缓冲是 512 B（含 26 B 帧开销），
   装不下就只回 "ELFStructure:,FAILED"，而不是组帧失败（txDrop 后上位机只能等超时）。 */
enum
{
	kStructMaxNames = 32,
	kStructMaxNameLen = 128,
	kStructMaxReplyLen = 400
};

struct StructureResult
{
	bool prefixOk;						/* 负载以 "ELFStructure:" 开头 */
	bool listEmpty;						/* 拆分后没有有效名字 */
	bool truncated;						/* 名字条数/长度超上限（按失败处理） */
	bool ok;							/* 最终结论：前缀 + 非空 + 期望名单全通过 + 未截断 */

	std::vector<std::string> received;	/* 请求里的名字（已去首尾空白、丢空项） */
	std::vector<std::string> unexpected;/* 不在期望名单里的名字（未配置期望时恒空） */

	StructureResult();
};

/* 1) 解析：校验前缀、按 ',' 拆分、去空白、丢空项、限条数。
      返回 false 时 why（可空）给出原因；out.prefixOk/listEmpty 仍被填好，
      供调用方组 "ELFStructure:,FAILED"。 */
bool parseStructureRequest(const char *payload, size_t len, StructureResult &out,
						   std::string *why = NULL);

/* 2) 与期望名单比对（大小写不敏感：Windows 目录不区分大小写）。
      expected 为空 → 全接受。结果写进 out.unexpected / out.ok。 */
void verifyStructureExpected(const std::vector<std::string> &expected, StructureResult &out);

/* 3) 组应答文本（纯 ASCII）。成功回 received，失败回 unexpected（可能为空）。 */
std::string buildStructureReply(const StructureResult &r);

/* 一步到位：解析 + 比对 + 组文本。TsInstance 用这个，测试也可逐段调。 */
std::string handleStructureRequest(const char *payload, size_t len,
								   const std::vector<std::string> &expected,
								   StructureResult &out, std::string *why = NULL);

} /* namespace ts */

#endif /* TS_STRUCTURE_H */
