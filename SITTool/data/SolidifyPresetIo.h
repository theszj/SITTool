#ifndef SOLIDIFY_PRESET_IO_H
#define SOLIDIFY_PRESET_IO_H

/*
 * SolidifyPresetIo.h —— 一键固化配置的文本存取（纯 C++，无 Qt，可 g++ 直跑）
 *
 * 文件：configs/SolidifyTab.txt（UTF-8）
 *
 * v2 格式（一行一台）：
 *     CPU>>bin路径>>固化地址
 *   例：FCC1CPU1>>E:/bin/a.bin>>0x00100000
 *
 * v1 旧格式是 "bin路径>>固化地址"，没有 CPU 归属，无法可靠迁移 ——
 * 解析时**跳过并计数**（skippedOld），由调用方打一条告警，不静默丢数据。
 *
 * '>>' 作分隔符是安全的：Windows 文件名不允许 '>'。
 */

#include <stddef.h>

#include <string>
#include <vector>

namespace ts
{

/* 单字段上限（防脏行把内存撑爆）；超限的行整行跳过 */
enum { kSolidifyPresetMaxField = 512 };

struct SolidifyPresetEntry
{
	std::string cpu;
	std::string binPath;
	std::string addrText;
};

/* 解析。空行忽略；字段数 != 3 的行计入 skippedOld。
   返回 false 只表示参数非法（不会因为坏行失败）。 */
bool parseSolidifyPresetText(const std::string &text,
							 std::vector<SolidifyPresetEntry> &out,
							 int *skippedOld = NULL);

/* 序列化：每行 "cpu>>path>>addr\n"（UTF-8 字节）。空 CPU 的条目不写。 */
std::string buildSolidifyPresetText(const std::vector<SolidifyPresetEntry> &entries);

} /* namespace ts */

#endif /* SOLIDIFY_PRESET_IO_H */
