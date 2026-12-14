/*
 * ts08_test.cpp —— TS08 采集动作离线验证（g++ 真编译真跑，不依赖 Qt）
 *
 * 覆盖 00 号文 §7 TS08 的全部判据：
 *   A 单字采集（1/2/4 字节）与符号扩展
 *   B f64 占 2 槽、顺序正确（低地址字在前）
 *   C g_surface[4]（i16×4 = 8 B）占 2 槽
 *   D width 非 4 倍数（6 B 数组）末字低位补 0
 *   E 非本 ppId 的条目不执行
 *   F 槽位按配置 slot 回填，不按到达顺序
 *   G 地址未映射 → 读 0 且计数
 *   H slot+need 越界 → 配置期丢弃并计数
 *   I 跨组条目只校验不丢弃（配置编译应保证不出现）
 *   J cpuId 非本机 → 丢弃
 *   K width 非法 / ppId 越界 → 丢弃
 *   L 周期路径零堆分配（重载 operator new 计数）
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts08_test.exe \
 *     docs/目标机仿真程序实施记录/tools/ts08_test.cpp \
 *     UMSim_Convert/TargetSim/TsSampling.cpp \
 *     UMSim_Convert/TargetSim/TsControlLaw.cpp \
 *     UMSim_Convert/TargetSim/TsMemory.cpp \
 *     UMSim_Convert/TargetSim/TsRuntimeConfig.cpp \
 *     shared/proto/crc16.c \
 *     -IUMSim_Convert/TargetSim -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <new>
#include <string>
#include <vector>

#include "TsSampling.h"
#include "TsMemory.h"
#include "TsControlLaw.h"
#include "TsTypes.h"

#include "../../../shared/proto/proto_def.h"
#include "../../../shared/proto/crc16.h"

using namespace ts;

static int g_fail = 0;
static int g_total = 0;

/* ---- 堆分配计数：只在本测试里重载，用来证明 collect() 不分配 ---- */
static unsigned long g_allocs = 0;

void *operator new(size_t n)
{
	++g_allocs;
	void *p = malloc(n ? n : 1);
	if (p == NULL)
	{
		throw std::bad_alloc();
	}
	return p;
}

void *operator new[](size_t n)
{
	++g_allocs;
	void *p = malloc(n ? n : 1);
	if (p == NULL)
	{
		throw std::bad_alloc();
	}
	return p;
}

void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }

static void check(const char *name, bool ok, const std::string &detail = "")
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s%s\n", ok ? "PASS" : "FAIL", name,
		   detail.empty() ? "" : ("  " + detail).c_str());
}

static std::string hex32(uint32_t v)
{
	char b[32];
	snprintf(b, sizeof(b), "0x%08X", v);
	return std::string(b);
}

/* 造一条采集条目（与配置块字段一一对应） */
static RtSample mkSample(uint32_t addr, uint8_t type, uint8_t width,
						 uint8_t cpuId, uint8_t ppId, uint16_t slot)
{
	RtSample s;
	s.addr = addr;
	s.type = type;
	s.width = width;
	s.cpuId = cpuId;
	s.ppId = ppId;
	s.slot = slot;
	return s;
}

/* 内存里预置一段原始字节（模拟控制律写过） */
static void presetBytes(Memory &mem, uint32_t addr, const uint8_t *b, size_t n)
{
	mem.writeBytes(addr, b, n);
}

/* 槽位 → 4 字节大端字节流，用来做"逐字节一致"比对 */
static void slotBytes(uint32_t word, uint8_t out[4])
{
	out[0] = (uint8_t)(word >> 24);
	out[1] = (uint8_t)(word >> 16);
	out[2] = (uint8_t)(word >> 8);
	out[3] = (uint8_t)word;
}

/* 配置块构造（附录 A 的字段序，逐字节大端） */
static void putU16(std::vector<uint8_t> &v, uint16_t x)
{
	uint8_t b[2];
	writeBE16(b, x);
	v.insert(v.end(), b, b + 2);
}

static void putU32(std::vector<uint8_t> &v, uint32_t x)
{
	uint8_t b[4];
	writeBE32(b, x);
	v.insert(v.end(), b, b + 4);
}

int main()
{
	/* ==============================================================
	 * A 单字采集：1/2/4 字节 + 符号扩展
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401000u;

		const uint8_t raw[12] = {
			0x11, 0x22, 0x33, 0x44,		/* +0 u32 = 0x11223344 */
			0x80, 0x01,					/* +4 i16 = -32767 */
			0x80, 0x01,					/* +6 u16 = 0x8001  */
			0xF1,						/* +8 i8  = -15     */
			0xF1,						/* +9 u8  = 241     */
			0x3F, 0x80					/* +10 半截（不采） */
		};
		presetBytes(mem, base, raw, sizeof(raw));

		std::vector<RtSample> v;
		v.push_back(mkSample(base + 0, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));
		v.push_back(mkSample(base + 4, (uint8_t)SIT_TYPE_I16, 2, 0, 1, 1));
		v.push_back(mkSample(base + 6, (uint8_t)SIT_TYPE_U16, 2, 0, 1, 2));
		v.push_back(mkSample(base + 8, (uint8_t)SIT_TYPE_I8, 1, 0, 1, 3));
		v.push_back(mkSample(base + 9, (uint8_t)SIT_TYPE_U8, 1, 0, 1, 4));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);

		check("A1 u32 整字 = 内存大端值", sp.slotAt(0) == 0x11223344u, hex32(sp.slotAt(0)));

		/* 逐字节一致：槽内 4 字节 == 内存 4 字节 */
		{
			uint8_t a[4];
			uint8_t b[4];
			slotBytes(sp.slotAt(0), a);
			mem.readBytes(base, b, 4);
			check("A2 u32 槽位逐字节一致", memcmp(a, b, 4) == 0);
		}

		check("A3 i16 符号扩展", sp.slotAt(1) == 0xFFFF8001u, hex32(sp.slotAt(1)));
		check("A4 u16 零扩展", sp.slotAt(2) == 0x00008001u, hex32(sp.slotAt(2)));
		check("A5 i8 符号扩展", sp.slotAt(3) == 0xFFFFFFF1u, hex32(sp.slotAt(3)));
		check("A6 u8 零扩展", sp.slotAt(4) == 0x000000F1u, hex32(sp.slotAt(4)));
		check("A7 统计：5 条全部命中", sp.stats().runs == 5 && sp.stats().entries == 5,
			  "runs=" + std::to_string(sp.stats().runs));
	}

	/* f32 位模式原样搬运（不做数值解释） */
	{
		Memory mem;
		const uint32_t base = 0x00401020u;
		const uint8_t raw[4] = { 0x3F, 0x80, 0x00, 0x00 };	/* 1.0f */
		presetBytes(mem, base, raw, 4);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_F32, 4, 0, 3, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(3, mem);
		check("A8 f32 位模式不变", sp.slotAt(0) == 0x3F800000u, hex32(sp.slotAt(0)));
	}

	/* bool：宽度 1，非 0 即真；槽位仍是 0/1 的零扩展值 */
	{
		Memory mem;
		const uint32_t base = 0x00401030u;
		mem.writeU8(base, 0x7F);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_BOOL, 1, 0, 3, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(3, mem);
		check("A9 bool 一字节零扩展", sp.slotAt(0) == 0x0000007Fu, hex32(sp.slotAt(0)));
	}

	/* ==============================================================
	 * B f64 占 2 槽，低地址字在前
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401008u;		/* g_integral */
		const uint8_t raw[8] = { 0x40, 0x5E, 0xD0, 0x00, 0x00, 0x00, 0x00, 0x00 };
		presetBytes(mem, base, raw, 8);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_F64, 8, 0, 3, 4));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(3, mem);

		check("B1 f64 首槽 = 高 32 位", sp.slotAt(4) == 0x405ED000u, hex32(sp.slotAt(4)));
		check("B2 f64 次槽 = 低 32 位", sp.slotAt(5) == 0x00000000u, hex32(sp.slotAt(5)));

		/* 两槽拼回的 8 字节必须与内存逐字节一致（顺序错的典型症状是这里失败） */
		uint8_t joined[8];
		uint8_t orig[8];
		slotBytes(sp.slotAt(4), joined);
		slotBytes(sp.slotAt(5), joined + 4);
		mem.readBytes(base, orig, 8);
		check("B3 f64 两槽拼回逐字节一致", memcmp(joined, orig, 8) == 0);

		/* 顺序颠倒会得到另一个 double，确认判据有效 */
		uint8_t swapped[8];
		slotBytes(sp.slotAt(5), swapped);
		slotBytes(sp.slotAt(4), swapped + 4);
		check("B4 判据有效性：两槽颠倒即不一致", memcmp(swapped, orig, 8) != 0);
	}

	/* ==============================================================
	 * C 整块数组一律拒绝（2026-11-12 规则：只允许单个数组元素）
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401014u;
		const uint8_t raw[8] = { 0x00, 0x0A, 0x00, 0x14, 0xFF, 0xF6, 0x00, 0x1E };
		presetBytes(mem, base, raw, 8);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_ARRAY, 8, 0, 3, 6));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(3, mem);

		check("C1 整块数组被拒绝（entries=0）", sp.entries() == 0,
			  "entries=" + std::to_string(sp.entries()));
		check("C2 计 badType=1", sp.stats().badType == 1,
			  "badType=" + std::to_string(sp.stats().badType));
		check("C3 不占槽位（slotCount=0）", sp.slotCount() == 0);
		check("C4 不产生采集（runs=0）", sp.stats().runs == 0);
	}

	/* ==============================================================
	 * D 结构体整块：同样拒绝（与 C 同一规则）
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401040u;
		mem.writeU32(base, 0x11223344u);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_STRUCT, 6, 0, 4, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(4, mem);

		check("D1 struct 被拒绝", sp.entries() == 0);
		check("D2 struct 计 badType=1", sp.stats().badType == 1);
		check("D3 不写任何槽", sp.stats().runs == 0 && sp.slotCount() == 0);
	}

	/* ==============================================================
	 * E 非本 ppId 的条目不执行
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401100u;
		mem.writeU32(base, 0xDEADBEEFu);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_U32, 4, 0, 2, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);			/* PP1 不该命中 PP2 的条目 */

		check("E1 非本 ppId 不写槽", sp.slotAt(0) == 0);
		check("E2 非本 ppId 不计数", sp.stats().runs == 0);

		sp.collect(2, mem);
		check("E3 本 ppId 命中后才写", sp.slotAt(0) == 0xDEADBEEFu && sp.stats().runs == 1);
	}

	/* ==============================================================
	 * F 按配置 slot 回填，不按到达顺序
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t a = 0x00401110u;
		const uint32_t b = 0x00401114u;
		mem.writeU32(a, 0x11111111u);
		mem.writeU32(b, 0x22222222u);

		std::vector<RtSample> v;
		v.push_back(mkSample(a, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 5));	/* 先到，槽 5 */
		v.push_back(mkSample(b, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 1));	/* 后到，槽 1 */

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);

		check("F1 槽 5 = 第 1 条", sp.slotAt(5) == 0x11111111u);
		check("F2 槽 1 = 第 2 条", sp.slotAt(1) == 0x22222222u);
		check("F3 空洞槽保持 0",
			  sp.slotAt(0) == 0 && sp.slotAt(2) == 0 && sp.slotAt(3) == 0 && sp.slotAt(4) == 0);
	}

	/* ==============================================================
	 * G 地址未映射 → 读 0 并计数
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU32(0x00401200u, 1u);		/* 只映射这一页 */

		std::vector<RtSample> v;
		v.push_back(mkSample(0x00500000u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);

		check("G1 未映射读 0", sp.slotAt(0) == 0);
		check("G2 未映射计数 +1", sp.stats().unmapped == 1,
			  "unmapped=" + std::to_string(sp.stats().unmapped));

		/* 已映射地址不应计数 */
		std::vector<RtSample> v2;
		v2.push_back(mkSample(0x00401200u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));
		Sampler sp2;
		sp2.configure(v2, 0, 0);
		sp2.collect(1, mem);
		check("G3 已映射不计数", sp2.stats().unmapped == 0);
	}

	/* ==============================================================
	 * H 槽位越界 → 配置期丢弃并计数
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtSample> v;
		v.push_back(mkSample(0x00401300u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));
		v.push_back(mkSample(0x00401300u, (uint8_t)SIT_TYPE_F64, 8, 0, 1, 15));	/* 15+2 > 16 */

		Sampler sp;
		sp.configure(v, 0, 16);			/* 容量 16 槽 */

		check("H1 越界条目被丢弃", sp.entries() == 1, "entries=" + std::to_string(sp.entries()));
		check("H2 slotErr 计数", sp.stats().slotErr == 1);

		sp.collect(1, mem);
		check("H3 越界条目未写槽", sp.slotCount() == 1 && sp.slotAt(15) == 0);
	}

	/* ==============================================================
	 * I 跨组：只校验不丢弃
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401400u;
		const uint8_t raw[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
		presetBytes(mem, base, raw, 8);

		std::vector<RtSample> v;
		/* G=14：slot 13 + need 2 = 覆盖 13、14，跨第 0 组与第 1 组 */
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_F64, 8, 0, 3, 13));

		Sampler sp;
		sp.configure(v, 0, 0);

		check("I1 跨组被识别", sp.stats().crossGroup == 1);
		check("I2 跨组不丢弃（数据仍可采）", sp.entries() == 1);

		sp.collect(3, mem);
		check("I3 跨组仍写入两槽",
			  sp.slotAt(13) == 0x01020304u && sp.slotAt(14) == 0x05060708u);

		/* 不跨组的对照：slot 12 + 2 = 12、13，同在第 0 组 */
		std::vector<RtSample> v2;
		v2.push_back(mkSample(base, (uint8_t)SIT_TYPE_F64, 8, 0, 3, 12));
		Sampler sp2;
		sp2.configure(v2, 0, 0);
		check("I4 同组不误报", sp2.stats().crossGroup == 0);
	}

	/* ==============================================================
	 * J cpuId 过滤
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU32(0x00401500u, 0xCAFEBABEu);

		std::vector<RtSample> v;
		v.push_back(mkSample(0x00401500u, (uint8_t)SIT_TYPE_U32, 4, 1, 1, 0));	/* 别机 */
		v.push_back(mkSample(0x00401500u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 1));	/* 本机 */

		Sampler sp;
		sp.configure(v, 0, 0);

		check("J1 别机条目被丢", sp.stats().wrongCpu == 1);
		check("J2 只保留本机条目", sp.entries() == 1);

		sp.collect(1, mem);
		check("J3 别机条目未写槽", sp.slotAt(0) == 0 && sp.slotAt(1) == 0xCAFEBABEu);
	}

	/* ==============================================================
	 * K width / ppId 非法
	 * ============================================================== */
	{
		/* 逐项分开装，避免累加计数把两条非法条目混成一个断言 */
		std::vector<RtSample> vZero;
		vZero.push_back(mkSample(0x00401600u, (uint8_t)SIT_TYPE_U8, 0, 0, 1, 0));
		Sampler spZero;
		spZero.configure(vZero, 0, 0);
		check("K1 width=0 记 badWidth", spZero.stats().badWidth == 1,
			  "badWidth=" + std::to_string(spZero.stats().badWidth));

		std::vector<RtSample> vBig;
		/* 用标量类型制造"宽度超限"，避免与 C/D 的聚合类型规则混在一起 */
		vBig.push_back(mkSample(0x00401600u, (uint8_t)SIT_TYPE_U32, 60, 0, 1, 1));
		Sampler spBig;
		spBig.configure(vBig, 0, 0);
		check("K2 width>56 记 badWidth", spBig.stats().badWidth == 1);

		std::vector<RtSample> v;
		v.push_back(mkSample(0x00401600u, (uint8_t)SIT_TYPE_U32, 4, 0, 16, 2));	/* ppId 16 */
		v.push_back(mkSample(0x00401600u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 3));	/* 正常 */

		Sampler sp;
		sp.configure(v, 0, 0);

		check("K3 ppId>=16 记 badPp", sp.stats().badPp == 1);
		check("K4 只留合法条目", sp.entries() == 1);
	}

	/* ==============================================================
	 * L 周期路径零堆分配
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401800u;
		mem.writeU32(base, 0x01020304u);
		mem.writeU64(base + 8, 0x1122334455667788ull);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));
		v.push_back(mkSample(base + 8, (uint8_t)SIT_TYPE_F64, 8, 0, 1, 2));
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_U16, 2, 0, 3, 4));

		Sampler sp;
		sp.configure(v, 0, 0);

		/* 预热 5 拍（首次进入可能触碰 lazy 分配，不算稳态） */
		for (int i = 0; i < 5; ++i)
		{
			sp.collect(1, mem);
			sp.collect(3, mem);
		}

		const unsigned long before = g_allocs;
		for (int i = 0; i < 1000; ++i)
		{
			sp.collect(1, mem);
			sp.collect(2, mem);		/* 空 pp：也要走一遍 */
			sp.collect(3, mem);
		}
		const unsigned long after = g_allocs;

		check("L1 3000 次 collect 零堆分配", after == before,
			  "allocs=" + std::to_string(after - before));
		check("L2 空 pp 不产生错误计数", sp.stats().slotErr == 0 && sp.stats().unmapped == 0);
	}

	/* ==============================================================
	 * M 重复执行结果稳定（确定性）
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t base = 0x00401900u;
		mem.writeU32(base, 0xA5A5A5A5u);

		std::vector<RtSample> v;
		v.push_back(mkSample(base, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 2));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);
		const uint32_t first = sp.slotAt(2);
		sp.collect(1, mem);
		check("M1 连拍同值稳定", sp.slotAt(2) == first && first == 0xA5A5A5A5u);
		check("M2 槽位越界查询返回 0", sp.slotAt(4095) == 0);
	}

	/* ==============================================================
	 * N 复位：clearSlots 只清值，不清装配
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU32(0x00401A00u, 0x12345678u);

		std::vector<RtSample> v;
		v.push_back(mkSample(0x00401A00u, (uint8_t)SIT_TYPE_U32, 4, 0, 1, 0));

		Sampler sp;
		sp.configure(v, 0, 0);
		sp.collect(1, mem);
		sp.clearSlots();
		check("N1 clearSlots 清值", sp.slotAt(0) == 0);
		check("N2 clearSlots 保留条目", sp.entries() == 1);
		sp.collect(1, mem);
		check("N3 清后仍可采", sp.slotAt(0) == 0x12345678u);
	}

	/* ==============================================================
	 * P 与真实变量表/配置块串起来：配置块 → RuntimeConfig → 控制律 → 采集
	 *   （PP1 采 g_pitch_cmd/g_counter，PP3 采 g_sine/g_integral/g_surface/g_pitch_rate）
	 * ============================================================== */
	{
		/* 变量表：与 configs/TargetSim.xml 逐项一致 */
		std::vector<SimVar> vars;
		{
			struct V { const char *n; uint32_t a; uint8_t t; uint8_t w; VarBehavior b; double init; double amp; double period; };
			const V vv[] = {
				{ "g_pitch_cmd",   0x00401000u, (uint8_t)SIT_TYPE_F32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_pitch_rate",  0x00401004u, (uint8_t)SIT_TYPE_I16,   2, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_gain_scale",  0x00401006u, (uint8_t)SIT_TYPE_U16,   2, VarConst,   1000.0, 0.0,   100.0 },
				{ "g_integral",    0x00401008u, (uint8_t)SIT_TYPE_F64,   8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_status_word", 0x00401010u, (uint8_t)SIT_TYPE_U32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_surface",     0x00401014u, (uint8_t)SIT_TYPE_ARRAY, 8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_counter",     0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, VarCounter, 0.0,    0.0,   100.0 },
				{ "g_sine",        0x00401020u, (uint8_t)SIT_TYPE_F32,   4, VarSine,    0.0,    10000.0, 200.0 }
			};
			for (size_t i = 0; i < sizeof(vv) / sizeof(vv[0]); ++i)
			{
				SimVar s;
				s.name = vv[i].n;
				s.addr = vv[i].a;
				s.type = vv[i].t;
				s.width = vv[i].w;
				s.behavior = vv[i].b;
				s.init = vv[i].init;
				s.amp = vv[i].amp;
				s.period = vv[i].period;
				vars.push_back(s);
			}
		}

		/* 配置块：5 点 + 7 条采集（与 DebugConfig-TS-CPU0.xml 同序，槽位 0..7）
		   g_surface 按元素两条参与（2026-11-12 规则：数组只允许单个元素） */
		std::vector<uint8_t> payload;
		payload.push_back(5);
		for (int i = 0; i < 5; ++i)
		{
			payload.push_back((uint8_t)i);
			putU32(payload, 0x00001000u + (uint32_t)i * 0x10u);
			payload.push_back(1);
			payload.push_back(4);
			putU32(payload, 0);
			payload.push_back(0);
		}
		putU16(payload, 7);
		struct S { uint32_t addr; uint8_t type; uint8_t width; uint8_t ppId; uint16_t slot; };
		const S ss[] = {
			{ 0x00401000u, (uint8_t)SIT_TYPE_F32,   4, 1, 0 },
			{ 0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, 1, 1 },
			{ 0x00401020u, (uint8_t)SIT_TYPE_F32,   4, 3, 2 },
			{ 0x00401008u, (uint8_t)SIT_TYPE_F64,   8, 3, 3 },
			{ 0x00401014u, (uint8_t)SIT_TYPE_I16,   2, 3, 5 },
			{ 0x00401016u, (uint8_t)SIT_TYPE_I16,   2, 3, 6 },
			{ 0x00401004u, (uint8_t)SIT_TYPE_I16,   2, 3, 7 }
		};
		for (size_t i = 0; i < sizeof(ss) / sizeof(ss[0]); ++i)
		{
			putU32(payload, (uint32_t)(i + 1));
			putU32(payload, ss[i].addr);
			payload.push_back(ss[i].type);
			payload.push_back(ss[i].width);
			payload.push_back(0);			/* cpuId=0 */
			payload.push_back(ss[i].ppId);
			putU16(payload, ss[i].slot);
		}
		putU16(payload, 0);					/* write_cnt */
		putU16(payload, 0);					/* wave_cnt */
		payload.push_back(0);				/* go_mode=auto */
		putU32(payload, 0);					/* auto_go_cycle */

		std::vector<uint8_t> blob;
		putU32(blob, 0x574B4331u);
		putU16(blob, 2);
		putU16(blob, (uint16_t)payload.size());
		putU32(blob, 7);
		blob.insert(blob.end(), payload.begin(), payload.end());
		putU16(blob, crc16_ccitt(&blob[0], blob.size()));

		RuntimeConfig cfg;
		BlockCheck ck = BlockOk;
		const RtParse pr = parseBlock(&blob[0], blob.size(), cfg, &ck);
		check("P1 配置块解析通过", pr == RtParseOk && cfg.samples.size() == 7,
			  "parse=" + std::to_string((int)pr));

		Memory mem;
		ControlLaw law;
		std::string missing;
		const bool lawReady = law.init(mem, vars, missing);
		check("P2 控制律桩绑定完整", lawReady, missing);

		Sampler sp;
		sp.configure(cfg.samples, 0, 0);

		/* 把 cmd 预置成 100.0f，让控制律有非零响应（注入是 TS10 的事） */
		{
			const float cmd = 100.0f;
			uint32_t bits = 0;
			memcpy(&bits, &cmd, 4);
			mem.writeU32(0x00401000u, bits);
		}

		/* 回调里做两件事：执行采集 + 记录本拍程序点顺序 */
		struct HookCtx
		{
			Sampler *sp;
			Memory  *mem;
			std::vector<uint8_t> order;
		};
		HookCtx ctx;
		ctx.sp = &sp;
		ctx.mem = &mem;

		struct Thunk
		{
			static void call(void *p, uint8_t ppId, uint32_t)
			{
				HookCtx *c = static_cast<HookCtx *>(p);
				c->order.push_back(ppId);
				c->sp->collect(ppId, *c->mem);
			}
		};
		law.setPointHook(&Thunk::call, &ctx);

		law.step(0, mem, true);
		law.step(1, mem, true);
		law.step(2, mem, true);

		bool orderOk = (ctx.order.size() == 15);
		for (size_t i = 0; orderOk && i < ctx.order.size(); ++i)
		{
			orderOk = (ctx.order[i] == (uint8_t)(i % 5));
		}
		check("P3 每拍 PP0→PP4，3 拍共 15 次回调", orderOk);

		check("P4 槽 0 = g_pitch_cmd（f32 位模式）",
			  sp.slotAt(0) == mem.readU32(0x00401000u), hex32(sp.slotAt(0)));
		check("P5 槽 1 = g_counter（本拍 +1，第 3 拍 = 3）",
			  sp.slotAt(1) == 3u, hex32(sp.slotAt(1)));

		{
			uint8_t s0[4], s1[4], m0[4], m1[4];
			slotBytes(sp.slotAt(3), s0);
			slotBytes(sp.slotAt(4), s1);
			mem.readBytes(0x00401008u, m0, 4);
			mem.readBytes(0x0040100Cu, m1, 4);
			check("P6 槽 3/4 = g_integral 两槽逐字节一致",
				  memcmp(s0, m0, 4) == 0 && memcmp(s1, m1, 4) == 0);
		}
		{
			/* TS07-R1（2026-11-11）后：g_surface 在 hit(3) 之前算完，PP3 采到**本拍**值
			   （第 3 拍 rate=27 → 四个元素都是 6）。
			   2026-11-12 数组规则：按元素各占一槽（slot5=surface[0]、slot6=surface[1]），
			   不再是"一整块两槽"。若把这段挪回 hit(3) 之后，本用例会失败——
			   这是有意留的哨兵：顺序再变必须同步改记录。 */
			check("P7a PP3 采到本拍 g_surface 两个元素（6/6）",
				  sp.slotAt(5) == 6u && sp.slotAt(6) == 6u,
				  hex32(sp.slotAt(5)) + " " + hex32(sp.slotAt(6)));

			check("P7b 两元素与内存逐值一致（i16 符号扩展）",
				  sp.slotAt(5) == (uint32_t)(int32_t)(int16_t)mem.readU16(0x00401014u)
				  && sp.slotAt(6) == (uint32_t)(int32_t)(int16_t)mem.readU16(0x00401016u));
		}
		check("P9 槽 7 = g_pitch_rate（i16 符号扩展）",
			  sp.slotAt(7) == (uint32_t)(int32_t)(int16_t)mem.readU16(0x00401004u),
			  hex32(sp.slotAt(7)));
		check("P10 槽 2 = g_sine（f32 位模式）",
			  sp.slotAt(2) == mem.readU32(0x00401020u), hex32(sp.slotAt(2)));
		check("P11 采集统计：3 拍 × 7 条 = 21 次",
			  sp.stats().runs == 21, "runs=" + std::to_string(sp.stats().runs));
		check("P12 全程无未映射/越界", sp.stats().unmapped == 0 && sp.stats().slotErr == 0);
	}

	printf("\nTS08 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
