#ifndef TS_RUNTIME_CONFIG_H
#define TS_RUNTIME_CONFIG_H

/*
 * TsRuntimeConfig.h —— 配置块 v2 的解析与槽位/组表（TS05 校验 + TS06 解析）
 *
 * 布局唯一依据：00 号文附录 A、上位机 DebugConfigCompiler.cpp:226-306。
 * 本文件纯 C++（无 Qt）：既给 TsInstance 用，也能用 g++ 独立跑。
 * proto_def.h 只在 .cpp 里引用（moc 命令行没有 shared/proto 路径）。
 *
 * 两条"必须与上位机同源"的口径：
 *   1) 槽位需求 need = ceil(width/4)（上位机 dcSlotNeed）；
 *   2) 组表 G = SIT_TX_SLOTS_PER_PKT = 14，groupCount = ceil(maxEnd/G)，
 *      第 g 组 firstSlot = g*G、count = min(G, maxEnd - g*G)。
 *      本程序**不重排槽位**（slot 随块下发），只按上式推组表。
 */

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace ts
{

/* ------------------------------------------------------------------
 * 结构校验（TS05 起用）
 * ------------------------------------------------------------------ */

struct BlockInfo
{
	uint32_t magic;
	uint16_t version;
	uint16_t payloadLen;	/* 不含 12 B 头、不含尾部 CRC */
	uint32_t seq;
	uint16_t crc;			/* 块尾 CRC16 */
	size_t   size;			/* 整块字节数 */

	BlockInfo() : magic(0), version(0), payloadLen(0), seq(0), crc(0), size(0) {}
};

enum BlockCheck
{
	BlockOk = 0,
	BlockTooSmall,		/* 不足 12 B 头 + 2 B CRC */
	BlockBadMagic,		/* 不是 0x574B4331 */
	BlockBadVersion,	/* != 2（本程序只认 v2） */
	BlockBadLength,		/* payload_len 与块长不自洽 / 超过上限 */
	BlockBadCrc			/* 尾部 CRC16 不符（覆盖 [0, 12+payload_len)） */
};

/* 校验顺序：size → magic → version → payload_len → CRC16 */
BlockCheck checkBlock(const uint8_t *data, size_t len, BlockInfo &info);
const char *blockCheckText(BlockCheck r);

/* ------------------------------------------------------------------
 * 解析结果（字段语义，TS06 起用）
 * ------------------------------------------------------------------ */

struct RtPoint
{
	uint8_t  ppId;
	uint32_t addr;
	uint8_t  enable;		/* 0/1 */
	uint8_t  prio;
	uint32_t triggerCycle;	/* 语义未冻结，本期不参与执行 */
	uint8_t  dutyMask;		/* bit0 采集 / bit1 写回 / bit2 注入 */

	RtPoint() : ppId(0), addr(0), enable(0), prio(0), triggerCycle(0), dutyMask(0) {}
};

struct RtSample
{
	uint32_t varId;
	uint32_t addr;
	uint8_t  type;			/* sit_var_type_t */
	uint8_t  width;
	uint8_t  cpuId;
	uint8_t  ppId;
	uint16_t slot;

	RtSample() : varId(0), addr(0), type(0), width(0), cpuId(0), ppId(0), slot(0) {}
};

struct RtWrite
{
	uint32_t addr;
	uint8_t  type;
	uint8_t  width;
	uint32_t targetValue;	/* 整型为数值；f32 为 IEEE754 位模式 */
	uint32_t startCycle;
	uint32_t endCycle;
	uint8_t  ppId;
	uint16_t slot;

	RtWrite() : addr(0), type(0), width(0), targetValue(0), startCycle(0), endCycle(0),
		ppId(0), slot(0) {}
};

struct RtWave
{
	uint8_t  waveType;		/* 1 阶跃 / 2 三角 / 3 扫频 */
	uint8_t  targetType;
	uint8_t  targetWidth;
	uint32_t amp;			/* 有符号 Q16.16 */
	uint32_t freq;
	uint32_t freqEnd;
	uint32_t startCycle;
	uint32_t endCycle;
	uint32_t targetAddr;
	uint8_t  injectMode;	/* 0 替换 / 1 叠加 */
	uint8_t  ppId;
	uint16_t slot;

	RtWave() : waveType(0), targetType(0), targetWidth(0), amp(0), freq(0), freqEnd(0),
		startCycle(0), endCycle(0), targetAddr(0), injectMode(0), ppId(0), slot(0) {}
};

struct RuntimeConfig
{
	uint32_t seq;
	uint8_t  goMode;		/* 0 auto / 1 manual */
	uint32_t autoGoCycle;
	std::vector<RtPoint>  points;
	std::vector<RtSample> samples;
	std::vector<RtWrite>  writes;
	std::vector<RtWave>   waves;

	RuntimeConfig() : seq(0), goMode(0), autoGoCycle(0) {}
	void clear() { *this = RuntimeConfig(); }
};

enum RtParse
{
	RtParseOk = 0,
	RtParseBadHeader,	/* 交给 BlockCheck 细分（magic/ver/len/crc） */
	RtParseBadCount,	/* 条数超过协议上限（SIT_CFG_*_MAX） */
	RtParseTruncated	/* 负载不够读完声明的条数 */
};

/* 解析：先 checkBlock，再按附录 A 逐字段读；
   返回 RtParseBadHeader 时 chk 里是细分原因（可选输出） */
RtParse parseBlock(const uint8_t *data, size_t len, RuntimeConfig &out,
				   BlockCheck *chk = 0);

/* ------------------------------------------------------------------
 * 槽位与组表
 * ------------------------------------------------------------------ */

/* need = ceil(width/4)，与上位机 dcSlotNeed 同式 */
uint16_t slotNeed(uint8_t width);

struct GroupRange
{
	uint16_t groupId;
	uint16_t firstSlot;
	uint16_t count;

	GroupRange() : groupId(0), firstSlot(0), count(0) {}
};

struct SlotPlan
{
	uint16_t groupSize;		/* 固定 14（SIT_TX_SLOTS_PER_PKT） */
	uint32_t maxEnd;		/* 最大占用槽位（不含空洞） */
	uint16_t groupCount;
	std::vector<GroupRange> groups;

	SlotPlan() : groupSize(0), maxEnd(0), groupCount(0) {}
};

/* 按 samples 的 slot/width 推组表；groupSize<=0 时用 14。
   与上位机 planSlots 第 3 步同式（不重排槽位）。 */
SlotPlan buildSlotPlan(const std::vector<RtSample> &samples, int groupSize = 0);

} /* namespace ts */

#endif /* TS_RUNTIME_CONFIG_H */
