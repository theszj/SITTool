#pragma once

/*
	DcVarMapper —— ELF 变量元信息 → 采集/写回条目的 type/width（纯 C++，无 Qt）

	为什么单独一层：
	  1) ELF 的类型体系（PTInfo 的 0~24）与下发协议的 sit_var_type_t（0~10）不是一一对应，
	     `long long` 这类在协议里没有容身之处；
	  2) ElfVarProtocolInfo.m_typeSize 是**上位机 sizeof** 算出来的（PrimitiveTypeTool.cpp
	     的 PTDef 用 sizeof(name)），而目标 ELF 实测是 ELF64/AArch64（LP64），
	     long 在目标上是 8 字节、在上位机 Windows 上是 4 字节。直接采信 m_typeSize
	     会静默少读 4 字节，后续槽位全部错位。
	     所以本层按「目标 ABI」自己算尺寸，m_typeSize 只用来提示不一致。

	目标 ABI 依据：readelf -h configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf
	  Class: ELF64, Machine: AArch64 → LP64：
	    char 1 / short 2 / int 4 / long 8 / long long 8 / float 4 / double 8 / long double 16
	若将来换成 32 位目标，只改 dcTargetTypeSize 一张表。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

/* 映射结果里的 type 就是 sit_var_type_t，调用方必然要拿这些枚举做判断（F32/ARRAY/…），
   所以在这里就把协议头暴露出去，省得每个使用方各 include 一次。 */
#include "../../../shared/proto/proto_def.h"

/* 一个待映射的变量（由界面从 ElfDataProc / ElfVarProtocolInfo 组装） */
struct DcVarSource
{
	std::string name;			// "a.b.c" / "a[]"，只用于报错文案
	int elfTypeInt = -1;		// PTInfo::m_intValue（0~24），见 PrimitiveTypeTool.h 注释
	int reportedSize = 0;		// ElfVarProtocolInfo.m_typeSize（上位机 ABI，仅用于提示）
	bool isArray = false;		// 整块数组（a[]）
	bool isStruct = false;		// 整个结构体（不支持，只支持成员）
	bool isPointer = false;
	bool isBitField = false;
	uint64_t arrayCount = 1;	// 数组元素总数（各维相乘）；非数组为 1
};

/* 映射结果 */
struct DcVarMapped
{
	uint8_t type = 0;			// sit_var_type_t
	uint8_t width = 0;			// 字节宽度（数组为总字节数）
	bool abiSizeMismatch = false;	// reportedSize 与目标 ABI 不一致（仅提示，不影响取值）
};

/*
	映射。成功返回 true；失败返回 false，并把中文原因写进 why（界面直接显示）。
	失败不是"异常"，是正常业务分支：
	  指针 / 位域 / 整个结构体 / 8 字节整型（long、long long）/ long double /
	  数组总长超过单条上限，都在这里被拦下。
*/
bool dcMapVarToSit(const DcVarSource &src, DcVarMapped &out, std::string *why);

/* 目标 ABI 下该原始类型的字节数；0 表示未知或不支持（void / 越界 typeInt） */
int dcTargetTypeSize(int elfTypeInt);

/* 单条条目能承载的最大字节数（= 每组槽位数 × 4 字节）；
   超过它的数组必须拆成多条，否则永远装不进一个回传帧。 */
int dcMaxVarBytes();

/* ------------------------------------------------------------------
 * 大数组切片（S16 / Q-08）
 *
 * 背景：一条采集条目最多占 14 个槽位 = 56 字节（dcMaxVarBytes）。
 * 一个 100 元素的 u32 数组是 400 字节，整块永远装不进去，旧行为是**整条拒绝**
 * （界面显示"不可用"，只能让用户手动一个个选下标）。
 *
 * 现在按元素切：每块 ≤ 56 字节，生成多条条目，各自带"基址 + 字节偏移"，
 * 由调用方（调试配置页）展开成多行。切片是纯逻辑，可独立单测。
 * ------------------------------------------------------------------ */

/* 一块 */
struct DcVarChunk
{
	std::string name;			// a[0...13] / a[7] / a[][] (0..55)：只作显示，地址才是真凭据
	uint64_t byteOffset = 0;	// 相对数组基址的字节偏移
	uint8_t width = 0;			// 本块字节数（1..dcMaxVarBytes()）
	uint8_t type = 0;			// 单元素块给元素类型；多元素块给 SIT_TYPE_ARRAY
};

/*
	把"整块数组"切成若干条。

	elfTypeInt   元素类型（PTInfo::m_intValue 0~24）
	elementCount 元素总数（各维相乘）
	baseName     界面上的变量名，只用于生成块名（"a[]" / "a[][]"）
	out          输出块列表（进入函数先清空）
	truncated    非空时回填"是否因 maxChunks 截断"
	maxChunks    最多生成多少块（防止选个 1.6 万字节的数组往表里塞几百行）
	why          失败原因（中文，可直接显示）

	返回实际块数：≥1 成功（1 表示不需要拆）；0 表示拆不了。
*/
int dcSplitArrayIntoChunks(int elfTypeInt, uint64_t elementCount, const std::string &baseName,
						   std::vector<DcVarChunk> &out, bool *truncated = nullptr,
						   int maxChunks = 256, std::string *why = nullptr);
