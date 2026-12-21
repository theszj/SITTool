#include "DebugConfigCompiler.h"

#include <algorithm>

#include "../../../shared/proto/crc16.h"

/* ------------------------------------------------------------------
 * 内部工具
 * ------------------------------------------------------------------ */

static void addErr(std::vector<DcError> &errors, DcGroup group, int index,
				   DcErrorCode code, const char *field)
{
	DcError e;
	e.group = group;
	e.index = index;
	e.code = code;
	e.field = field;
	errors.push_back(e);
}

/* 写入侧：固定大端、无填充。改字节序只改这里。 */
static void putU8(std::vector<uint8_t> &out, uint8_t v)
{
	out.push_back(v);
}

static void putU16(std::vector<uint8_t> &out, uint16_t v)
{
	out.push_back((uint8_t)((v >> 8) & 0xFF));
	out.push_back((uint8_t)(v & 0xFF));
}

static void putU32(std::vector<uint8_t> &out, uint32_t v)
{
	out.push_back((uint8_t)((v >> 24) & 0xFF));
	out.push_back((uint8_t)((v >> 16) & 0xFF));
	out.push_back((uint8_t)((v >> 8) & 0xFF));
	out.push_back((uint8_t)(v & 0xFF));
}

/* 读取侧：越界即置 ok=false，后续字段统一读到 0，最后统一报错，避免逐处判空。 */
struct Reader
{
	const uint8_t *data;
	size_t size;
	size_t off;
	bool ok;

	explicit Reader(const std::vector<uint8_t> &blob)
		: data(blob.empty() ? NULL : &blob[0]), size(blob.size()), off(0), ok(true) {}

	uint8_t u8()
	{
		if (off + 1 > size) { ok = false; return 0; }
		return data[off++];
	}

	uint16_t u16()
	{
		if (off + 2 > size) { ok = false; return 0; }
		uint16_t v = (uint16_t)(((uint16_t)data[off] << 8) | (uint16_t)data[off + 1]);
		off += 2;
		return v;
	}

	uint32_t u32()
	{
		if (off + 4 > size) { ok = false; return 0; }
		uint32_t v = ((uint32_t)data[off] << 24) | ((uint32_t)data[off + 1] << 16) |
					 ((uint32_t)data[off + 2] << 8) | (uint32_t)data[off + 3];
		off += 4;
		return v;
	}
};

/* ------------------------------------------------------------------
 * 槽位分配
 * ------------------------------------------------------------------ */

bool planSlots(const DebugConfig &cfg, SlotPlan &plan, std::vector<DcError> &errors,
			   const SlotPlanOptions &options)
{
	plan = SlotPlan();
	errors.clear();

	int G = options.groupSize;
	if (G <= 0)
	{
		G = (int)SIT_TX_SLOTS_PER_PKT;
	}
	plan.groupSize = (uint16_t)G;

	const size_t n = cfg.samples.size();

	/* 1) 排序：var_id 升序；var_id 相同按原下标（保证确定性，
		  即使上游校验漏掉重复 varId，这里也不会给出随机的顺序） */
	plan.sampleOrder.resize(n);
	for (size_t i = 0; i < n; ++i)
	{
		plan.sampleOrder[i] = (int)i;
	}
	{
		const std::vector<SampleItem> &samples = cfg.samples;
		std::stable_sort(plan.sampleOrder.begin(), plan.sampleOrder.end(),
						 [&samples](int a, int b)
						 {
							 if (samples[a].varId != samples[b].varId)
							 {
								 return samples[a].varId < samples[b].varId;
							 }
							 return a < b;
						 });
	}

	/* 2) 按组分配：装不下就整条跳到下一组开头，空洞留 0 */
	plan.slotOfSample.assign(n, 0);

	int slot = 0;
	int group = 0;
	for (size_t k = 0; k < n; ++k)
	{
		const int idx = plan.sampleOrder[k];
		const SampleItem &s = cfg.samples[idx];

		if (s.width == 0)
		{
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_TYPE_WIDTH_MISMATCH, "width");
			continue;
		}

		const int need = (int)dcSlotNeed(s.width);
		if (need > G)
		{
			/* 单条比一整组还大：永远装不进去，必须报错而不是静默截断 */
			addErr(errors, DC_GROUP_SAMPLES, idx, DC_E_SLOT_ITEM_TOO_LARGE, "width");
			continue;
		}

		while ((slot - group * G) + need > G)
		{
			++group;
			slot = group * G;
		}

		plan.slotOfSample[idx] = (uint16_t)slot;
		slot += need;
		plan.slotsOccupied = (uint16_t)(plan.slotsOccupied + need);
	}

	plan.slotsAllocated = (uint16_t)slot;
	plan.groupCount = (uint16_t)(slot == 0 ? 0 : (slot + G - 1) / G);

	/* 3) 组表：每用到的组一条，firstSlot = groupId*G */
	for (int g = 0; g < (int)plan.groupCount; ++g)
	{
		GroupRange r;
		r.groupId = (uint16_t)g;
		r.firstSlot = (uint16_t)(g * G);
		const int remain = slot - g * G;
		r.count = (uint16_t)(remain > G ? G : remain);
		plan.groups.push_back(r);
	}

	/* 4) writes / waves 各自独立编号 */
	plan.slotOfWrite.resize(cfg.writes.size());
	for (size_t i = 0; i < cfg.writes.size(); ++i)
	{
		plan.slotOfWrite[i] = (uint16_t)i;
	}
	plan.slotOfWave.resize(cfg.waves.size());
	for (size_t i = 0; i < cfg.waves.size(); ++i)
	{
		plan.slotOfWave[i] = (uint16_t)i;
	}

	/* 5) 容量（只在调用方给出容量时检查；用含空洞的地址空间做判据） */
	if (options.slotCapacity > 0 && (int)plan.slotsAllocated > options.slotCapacity)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_SLOT_CAPACITY_EXCEEDED, "samples");
	}

	return errors.empty();
}

int slotUtilizationPercent(const SlotPlan &plan)
{
	if (plan.slotsAllocated == 0)
	{
		return 100;
	}
	return (int)(((long)plan.slotsOccupied * 100L) / (long)plan.slotsAllocated);
}

/* ------------------------------------------------------------------
 * 序列化
 * ------------------------------------------------------------------ */

bool compileDebugConfig(const DebugConfig &cfg, CompiledConfig &out,
						std::vector<DcError> &errors,
						const CompileOptions &options)
{
	out = CompiledConfig();
	errors.clear();

	/* 1) 语义校验：不合格的配置不进入序列化；同步透传 slotCapacity 与 maxWaveFreqHz */
	DcValidateOptions vopt;
	vopt.slotCapacity = options.slot.slotCapacity;
	vopt.maxWaveFreqHz = options.maxWaveFreqHz;
	errors = validateDebugConfig(cfg, vopt);
	if (!errors.empty())
	{
		return false;
	}

	/* 2) 槽位分配：组表与 slot 字段的唯一来源 */
	if (!planSlots(cfg, out.plan, errors, options.slot))
	{
		return false;
	}

	/* 3) 组装负载 */
	std::vector<uint8_t> payload;
	payload.reserve(cfg.points.size() * DC_POINT_BYTES +
					cfg.samples.size() * DC_SAMPLE_BYTES +
					cfg.writes.size() * DC_WRITE_BYTES +
					cfg.waves.size() * DC_WAVE_BYTES + 16);

	putU8(payload, (uint8_t)cfg.points.size());
	for (size_t i = 0; i < cfg.points.size(); ++i)
	{
		const PpItem &p = cfg.points[i];
		putU8(payload, p.ppId);
		putU32(payload, p.addr);
		putU8(payload, p.enable ? 1 : 0);
		putU8(payload, p.prio);
		putU32(payload, p.triggerCycle);
		putU8(payload, p.dutyMask);
	}

	putU16(payload, (uint16_t)cfg.samples.size());
	for (size_t k = 0; k < out.plan.sampleOrder.size(); ++k)
	{
		const int idx = out.plan.sampleOrder[k];
		const SampleItem &s = cfg.samples[idx];
		putU32(payload, s.varId);
		putU32(payload, s.addr);
		putU8(payload, s.type);
		putU8(payload, s.width);
		putU8(payload, s.cpuId);
		putU8(payload, s.ppId);
		putU16(payload, out.plan.slotOfSample[idx]);
	}

	putU16(payload, (uint16_t)cfg.writes.size());
	for (size_t i = 0; i < cfg.writes.size(); ++i)
	{
		const WriteItem &w = cfg.writes[i];
		putU32(payload, w.addr);
		putU8(payload, w.type);
		putU8(payload, w.width);
		putU32(payload, w.targetValue);
		putU32(payload, w.startCycle);
		putU32(payload, w.endCycle);
		putU8(payload, w.ppId);
		putU16(payload, out.plan.slotOfWrite[i]);
	}

	putU16(payload, (uint16_t)cfg.waves.size());
	for (size_t i = 0; i < cfg.waves.size(); ++i)
	{
		const WaveItem &v = cfg.waves[i];
		putU8(payload, v.waveType);
		putU8(payload, v.targetType);
		putU8(payload, v.targetWidth);
		putU32(payload, v.amp);
		putU32(payload, v.freq);
		putU32(payload, v.freqEnd);
		putU32(payload, v.startCycle);
		putU32(payload, v.endCycle);
		putU32(payload, v.targetAddr);
		putU8(payload, v.injectMode);
		putU8(payload, v.ppId);
		putU16(payload, out.plan.slotOfWave[i]);
	}

	putU8(payload, cfg.goMode);
	putU32(payload, cfg.autoGoCycle);

	if (payload.size() > 0xFFFFu)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_TOO_LARGE, "payload_len");
		return false;
	}

	/* 4) 组头 + 负载 + 尾 CRC */
	out.seq = options.seq;
	out.payloadLen = (uint16_t)payload.size();

	std::vector<uint8_t> blob;
	blob.reserve(SIT_CFG_HEAD_LEN + payload.size() + 2);
	putU32(blob, (uint32_t)SIT_CFG_MAGIC);
	putU16(blob, (uint16_t)SIT_CFG_VERSION);
	putU16(blob, out.payloadLen);
	putU32(blob, out.seq);
	blob.insert(blob.end(), payload.begin(), payload.end());

	out.crc = crc16_ccitt(blob.empty() ? NULL : &blob[0], blob.size());
	putU16(blob, out.crc);

	/* 5) 整块上限：超了不产出可下发内容（不静默截断） */
	if (options.maxBlobSize > 0 && (int)blob.size() > options.maxBlobSize)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_TOO_LARGE, "blob");
		return false;
	}

	out.blob.swap(blob);
	return true;
}

bool parseConfigBlob(const std::vector<uint8_t> &blob, DebugConfig &out,
					 std::vector<DcError> &errors)
{
	out = DebugConfig();
	errors.clear();

	const size_t headLen = (size_t)SIT_CFG_HEAD_LEN;
	if (blob.size() < headLen + 2)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_LENGTH, "size");
		return false;
	}

	Reader r(blob);
	const uint32_t magic = r.u32();
	const uint16_t version = r.u16();
	const uint16_t payloadLen = r.u16();
	const uint32_t seq = r.u32();

	if (!r.ok)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_TRUNCATED, "head");
		return false;
	}
	if (magic != (uint32_t)SIT_CFG_MAGIC)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_MAGIC, "magic");
		return false;
	}
	if (version != (uint16_t)SIT_CFG_VERSION)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_VERSION, "version");
		return false;
	}
	if (headLen + (size_t)payloadLen + 2 != blob.size())
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_LENGTH, "payload_len");
		return false;
	}

	/* CRC 覆盖 [0, headLen+payloadLen)，尾 2 字节是 CRC 本身 */
	const size_t crcOff = headLen + (size_t)payloadLen;
	const uint16_t storedCrc = (uint16_t)(((uint16_t)blob[crcOff] << 8) | (uint16_t)blob[crcOff + 1]);
	const uint16_t calcCrc = crc16_ccitt(&blob[0], crcOff);
	if (storedCrc != calcCrc)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_CRC, "crc");
		return false;
	}

	/* 条目区：只读到 crcOff 为止，末尾多出字节视为长度不符 */
	Reader p(blob);
	p.size = crcOff;
	p.off = headLen;

	const uint8_t pointCnt = p.u8();
	if (!p.ok || (int)pointCnt > SIT_CFG_PTS_MAX)
	{
		addErr(errors, DC_GROUP_POINTS, -1, DC_E_CFG_TRUNCATED, "point_cnt");
		return false;
	}
	for (int i = 0; i < (int)pointCnt; ++i)
	{
		PpItem item;
		item.ppId = p.u8();
		item.addr = p.u32();
		item.enable = (p.u8() != 0);
		item.prio = p.u8();
		item.triggerCycle = p.u32();
		item.dutyMask = p.u8();
		if (!p.ok)
		{
			addErr(errors, DC_GROUP_POINTS, i, DC_E_CFG_TRUNCATED, "points");
			return false;
		}
		out.points.push_back(item);
	}

	const uint16_t sampleCnt = p.u16();
	if (!p.ok || (int)sampleCnt > SIT_CFG_SAMPLES_MAX)
	{
		addErr(errors, DC_GROUP_SAMPLES, -1, DC_E_CFG_TRUNCATED, "sample_cnt");
		return false;
	}
	for (int i = 0; i < (int)sampleCnt; ++i)
	{
		SampleItem item;
		item.varId = p.u32();
		item.addr = p.u32();
		item.type = p.u8();
		item.width = p.u8();
		item.cpuId = p.u8();
		item.ppId = p.u8();
		item.slot = p.u16();
		if (!p.ok)
		{
			addErr(errors, DC_GROUP_SAMPLES, i, DC_E_CFG_TRUNCATED, "samples");
			return false;
		}
		out.samples.push_back(item);
	}

	const uint16_t writeCnt = p.u16();
	if (!p.ok || (int)writeCnt > SIT_CFG_WRITES_MAX)
	{
		addErr(errors, DC_GROUP_WRITES, -1, DC_E_CFG_TRUNCATED, "write_cnt");
		return false;
	}
	for (int i = 0; i < (int)writeCnt; ++i)
	{
		WriteItem item;
		item.addr = p.u32();
		item.type = p.u8();
		item.width = p.u8();
		item.targetValue = p.u32();
		item.startCycle = p.u32();
		item.endCycle = p.u32();
		item.ppId = p.u8();
		item.slot = p.u16();
		if (!p.ok)
		{
			addErr(errors, DC_GROUP_WRITES, i, DC_E_CFG_TRUNCATED, "writes");
			return false;
		}
		out.writes.push_back(item);
	}

	const uint16_t waveCnt = p.u16();
	if (!p.ok || (int)waveCnt > SIT_CFG_WAVES_MAX)
	{
		addErr(errors, DC_GROUP_WAVES, -1, DC_E_CFG_TRUNCATED, "wave_cnt");
		return false;
	}
	for (int i = 0; i < (int)waveCnt; ++i)
	{
		WaveItem item;
		item.waveType = p.u8();
		item.targetType = p.u8();
		item.targetWidth = p.u8();
		item.amp = p.u32();
		item.freq = p.u32();
		item.freqEnd = p.u32();
		item.startCycle = p.u32();
		item.endCycle = p.u32();
		item.targetAddr = p.u32();
		item.injectMode = p.u8();
		item.ppId = p.u8();
		item.slot = p.u16();
		if (!p.ok)
		{
			addErr(errors, DC_GROUP_WAVES, i, DC_E_CFG_TRUNCATED, "waves");
			return false;
		}
		out.waves.push_back(item);
	}

	out.goMode = p.u8();
	out.autoGoCycle = p.u32();
	if (!p.ok)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_TRUNCATED, "go_mode");
		return false;
	}
	if (p.off != crcOff)
	{
		/* 负载尾部还有剩余字节：说明长度字段或字段宽度对不上 */
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_CFG_BAD_LENGTH, "payload_tail");
		return false;
	}

	/* cpuId 不进入字节流（逐 CPU 各一份），由调用方按端口回填 */
	out.cpuId = 0;
	(void)seq;
	return true;
}

bool readConfigBlobInfo(const std::vector<uint8_t> &blob, ConfigBlobInfo &info)
{
	info = ConfigBlobInfo();
	const size_t headLen = (size_t)SIT_CFG_HEAD_LEN;
	if (blob.size() < headLen + 1)
	{
		return false;
	}

	Reader r(blob);
	const uint32_t magic = r.u32();
	if (!r.ok || magic != (uint32_t)SIT_CFG_MAGIC)
	{
		return false;
	}
	info.version = r.u16();
	info.payloadLen = r.u16();
	info.seq = r.u32();
	info.pointCount = r.u8();
	if (!r.ok)
	{
		return false;
	}
	/* 跳过 points[]（每条 DC_POINT_BYTES） */
	if (r.off + (size_t)info.pointCount * DC_POINT_BYTES > r.size)
	{
		return false;
	}
	r.off += (size_t)info.pointCount * DC_POINT_BYTES;
	info.sampleCount = r.u16();
	if (!r.ok)
	{
		return false;
	}
	/* 跳过 samples[] */
	if (r.off + (size_t)info.sampleCount * DC_SAMPLE_BYTES > r.size)
	{
		return false;
	}
	r.off += (size_t)info.sampleCount * DC_SAMPLE_BYTES;
	info.writeCount = r.u16();
	if (!r.ok)
	{
		return false;
	}
	if (r.off + (size_t)info.writeCount * DC_WRITE_BYTES > r.size)
	{
		return false;
	}
	r.off += (size_t)info.writeCount * DC_WRITE_BYTES;
	info.waveCount = r.u16();
	return r.ok;
}
