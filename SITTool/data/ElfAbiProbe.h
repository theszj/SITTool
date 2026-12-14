#pragma once

/*
	ElfAbiProbe —— 从 ELF 头判断目标 ABI 的整型模型（S14 / Q-02）

	为什么需要：
	  PrimitiveTypeTool 原来用 PTInfo(#name, sizeof(name)) —— 那是**上位机** ABI。
	  上位机是 Windows x64（LLP64：long = 4），目标是 AArch64 Linux（LP64：long = 8）。
	  直接把 sizeof 当目标宽度，`long` 会少算 4 字节，槽位与回传解析随之错位。

	依据：读 ELF 头前 20 字节
	  e_ident[4] EI_CLASS  1=ELF32, 2=ELF64
	  e_ident[5] EI_DATA   1=LSB, 2=MSB
	  e_machine (offset 18) 183=EM_AARCH64, 62=EM_X86_64, 40=EM_ARM, 3=EM_386

	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。
*/

#include <stdint.h>
#include <stddef.h>

/* 目标整型模型 */
enum ElfIntModel
{
	ElfModelLp64 = 0,	/* long = 8, 指针 = 8（AArch64 / x86-64 Linux）—— 本项目目标 */
	ElfModelIlp32 = 1,	/* long = 4, 指针 = 4（ARM32 / i386） */
	ElfModelCount
};

struct ElfAbiProbeResult
{
	bool ok = false;		/* 成功读出 ELF 头 */
	int  model = ElfModelLp64;	/* 判定结果；ok=false 时该值无意义 */
	int  elfClass = 0;		/* 1=ELF32, 2=ELF64 */
	int  machine = 0;		/* e_machine */
	bool bigEndian = false;
};

/* 从内存缓冲探测（至少 20 字节） */
ElfAbiProbeResult elfProbeBuffer(const uint8_t *data, size_t len);

/* 从文件探测；打不开或不是 ELF 时 ok=false */
ElfAbiProbeResult elfProbeFile(const char *path);

/*
	目标 ABI 下 PTInfo 类型（m_intValue 0~24，见 PrimitiveTypeTool.h 注释）的字节数。
	返回 0 表示未知/无宽度（越界、void 以外的非法值）。
	model 越界时按 LP64 处理（本项目唯一目标）。
*/
int elfAbiTypeSize(int elfTypeInt, int model);

const char *elfIntModelName(int model);

/* 当前目标整型模型（进程级单例状态）。默认 LP64。
   放在本层是为了让 PrimitiveTypeTool（有 Qt）与 DcVarMapper（无 Qt）共用同一个值，
   不必让纯逻辑层反向依赖 Qt。 */
int  elfTargetIntModel();
void elfSetTargetIntModel(int model);	// 非法值忽略
