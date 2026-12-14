#include "ElfAbiProbe.h"
#include <cstdio>

/* ---- ELF 常量（不引 <elf.h>：MinGW 与 MSVC 都没有完整实现） ---- */
static const uint8_t kElfMagic0 = 0x7F;
static const int kEiClass = 4;
static const int kEiData = 5;
static const int kOffMachine = 18;
static const size_t kMinHeaderLen = 20;

static const int kElfClass32 = 1;
static const int kElfClass64 = 2;
static const int kElfDataLsb = 1;
static const int kElfDataMsb = 2;

static const int kEm386 = 3;
static const int kEmArm = 40;
static const int kEmX8664 = 62;
static const int kEmAArch64 = 183;

/* ---- 探测 ---- */

ElfAbiProbeResult elfProbeBuffer(const uint8_t *data, size_t len)
{
	ElfAbiProbeResult r;
	if (data == nullptr || len < kMinHeaderLen)
	{
		return r;
	}
	if (data[0] != kElfMagic0 || data[1] != 'E' || data[2] != 'L' || data[3] != 'F')
	{
		return r;	/* 不是 ELF */
	}

	const int eiClass = int(data[kEiClass]);
	const int eiData = int(data[kEiData]);
	if (eiClass != kElfClass32 && eiClass != kElfClass64)
	{
		return r;
	}
	if (eiData != kElfDataLsb && eiData != kElfDataMsb)
	{
		return r;
	}

	const bool be = (eiData == kElfDataMsb);
	const uint8_t *p = &data[kOffMachine];
	const int machine = be ? ((int(p[0]) << 8) | int(p[1]))
	                       : ((int(p[1]) << 8) | int(p[0]));

	r.ok = true;
	r.elfClass = eiClass;
	r.machine = machine;
	r.bigEndian = be;

	/* ELF64 一律 LP64：x86-64 / AArch64 / RISC-V64 的 Linux ABI 都是 long=8。
	   注意 Windows 的 LLP64 不产生 ELF，故这里不必区分。 */
	if (eiClass == kElfClass64)
	{
		r.model = ElfModelLp64;
	}
	else
	{
		r.model = ElfModelIlp32;	/* ARM32 / i386 */
	}

	return r;
}

ElfAbiProbeResult elfProbeFile(const char *path)
{
	ElfAbiProbeResult r;
	if (path == nullptr)
	{
		return r;
	}

	FILE *f = fopen(path, "rb");
	if (f == nullptr)
	{
		return r;
	}

	uint8_t buf[kMinHeaderLen] = {0};
	const size_t rd = fread(buf, 1, sizeof(buf), f);
	fclose(f);

	if (rd < kMinHeaderLen)
	{
		return r;
	}
	return elfProbeBuffer(buf, rd);
}

/* ---- 类型宽度表（唯一真相） ----
   与 PrimitiveTypeTool.h 注释里的 0~24 编号一一对应。 */

int elfAbiTypeSize(int elfTypeInt, int model)
{
	const bool ilp32 = (model == ElfModelIlp32);

	switch (elfTypeInt)
	{
	case 0:									/* unsigned char */
	case 1:									/* char */
	case 2:									/* signed char */
		return 1;

	case 3:									/* unsigned short */
	case 4:									/* short unsigned int */
	case 5:									/* short */
	case 6:									/* signed short */
	case 7:									/* short int */
		return 2;

	case 8:									/* unsigned int */
	case 9:									/* int */
	case 10:								/* signed int */
		return 4;

	case 11:								/* unsigned long */
	case 12:								/* long unsigned int */
	case 13:								/* long */
	case 14:								/* signed long */
	case 15:								/* long int */
		return ilp32 ? 4 : 8;				/* LP64 下是 8，不是上位机的 4 */

	case 16:								/* unsigned long long */
	case 17:								/* long long unsigned int */
	case 18:								/* long long */
	case 19:								/* signed long long */
	case 20:								/* long long int */
		return 8;

	case 21:								/* float */
		return 4;

	case 22:								/* double */
		return 8;

	case 23:								/* long double */
		return ilp32 ? 8 : 16;				/* AArch64 是 IEEE 128-bit */

	case 24:								/* void（沿用原实现的占位宽度 4） */
		return 4;

	default:
		return 0;
	}
}

/* ---- 当前模型（进程级） ---- */

static int g_elfTargetIntModel = ElfModelLp64;

int elfTargetIntModel()
{
	return g_elfTargetIntModel;
}

void elfSetTargetIntModel(int model)
{
	if (model != ElfModelLp64 && model != ElfModelIlp32)
	{
		return;
	}
	g_elfTargetIntModel = model;
}

const char *elfIntModelName(int model)
{
	switch (model)
	{
	case ElfModelLp64:  return "LP64（long=8, long double=16）";
	case ElfModelIlp32: return "ILP32（long=4, long double=8）";
	default:            return "未知";
	}
}
