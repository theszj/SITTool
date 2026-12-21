#pragma once

/*
	调试配置编译器

	两块职责，分两步落地：
		U5：samples[] 按 var_id 升序、按组分配 4 字节槽位，产出组表与占用率；
		U6：把模型序列化成 NvmConfigBlock 字节流（含 CRC16），以及反序列化回读。

	字节流布局（照抄 02 号文 5.1～5.5 的字段序，大端，**不加任何填充**）：

		+0   magic          u32   0x574B4331 ("WKC1")
		+4   version        u16   = SIT_CFG_VERSION (2)
		+6   payload_len    u16   负载字节数（point_cnt 起到 auto_go_cycle 止）
		+8   seq            u32   配置序号（单调递增，A/B 择优用）
		+12  [payload]
		       point_cnt    u8
		       points[]     12B/条：pp_id u8, addr u32, enable u8, prio u8, trigger_cycle u32, duty_mask u8
		       sample_cnt   u16
		       samples[]    14B/条：var_id u32, addr u32, type u8, width u8, cpu_id u8, pp_id u8, slot u16
		       write_cnt    u16
		       writes[]     21B/条：addr u32, type u8, width u8, target_value u32,
		                            start_cycle u32, end_cycle u32, pp_id u8, slot u16
		       wave_cnt     u16
		       waves[]      31B/条：wave_type u8, target_type u8, target_width u8, amp u32,
		                            freq u32, freq_end u32, start_cycle u32, end_cycle u32,
		                            target_addr u32, inject_mode u8, pp_id u8, slot u16
		       go_mode      u8
		       auto_go_cycle u32
		+12+payload_len  crc16 u16   覆盖 [0, 12+payload_len) 全部字节

	三处必须知道的口径：
	1) **crc 放在尾部**：03 号文 3.1.4 的伪代码明确在写完负载后追加 crc；而 02 号文 5.1 的
	   表把 crc 列在 seq 之后。两者不一致，本实现取 03（尾置），并在 U6 记录里列为待回修项。
	2) **samples[] 按 var_id 升序写入**（与槽位分配同序）。好处：UI 里拖动行顺序不会改变
	   字节流，字节流可复现；代价：反序列化出来的顺序是该升序，不是编辑时的行序。
	   points/writes/waves 按原顺序写（它们的 slot 就是下标，换序即换语义）。
	3) 字节序固定大端（与命令帧一致）。要改序只动 put/read 两组 helper，不要散落到各处。
*/

#include <vector>

#include "DebugConfig.h"
#include "DebugConfigValidator.h"

/* 一组在回传帧里的位置：从 firstSlot 起连续 count 个槽位 */
struct GroupRange
{
	uint16_t groupId = 0;
	uint16_t firstSlot = 0;
	uint16_t count = 0;
};

/* 槽位分配结果 */
struct SlotPlan
{
	uint16_t groupSize = 0;			// G = 每包可容纳的槽位数
	uint16_t groupCount = 0;		// 实际用到的组数
	uint16_t slotsAllocated = 0;	// 占用的槽位地址空间（含组尾空洞）
	uint16_t slotsOccupied = 0;		// 真正承载变量的槽位数（= Σ ceil(width/4)）

	std::vector<GroupRange> groups;			// 每用到的组一条，按 groupId 升序
	std::vector<int> sampleOrder;			// var_id 升序后的原下标序列
	std::vector<uint16_t> slotOfSample;		// 与原 samples 下标对齐
	std::vector<uint16_t> slotOfWrite;		// 与原 writes 下标对齐（独立编号）
	std::vector<uint16_t> slotOfWave;		// 与原 waves 下标对齐
};

/* 分配选项 */
struct SlotPlanOptions
{
	int groupSize = SIT_TX_SLOTS_PER_PKT;	// G，默认 14（= 56B 载荷 / 4）
	int slotCapacity = SIT_R2_CAP;			// H1：默认对齐目标机 R2 容量（512）；传 0 可显式不查
};

/* 纯函数：不修改 cfg，不改动任何全局状态；可重复调用、结果与调用次数无关。
   失败时仍会把能算的部分算完，errors 非空表示不可用于后续序列化。 */
bool planSlots(const DebugConfig &cfg, SlotPlan &plan, std::vector<DcError> &errors,
			   const SlotPlanOptions &options = SlotPlanOptions());

/* 槽位利用率（百分比，向下取整）；allocated 为 0 时返回 100 */
int slotUtilizationPercent(const SlotPlan &plan);

/* ------------------------------------------------------------------
 * 序列化
 * ------------------------------------------------------------------ */

/* 每条目的字节数：与 02 号文 5.2～5.5 的字段宽度一一对应，改字段必须同步改这里 */
enum
{
	DC_POINT_BYTES = 12,
	DC_SAMPLE_BYTES = 14,
	DC_WRITE_BYTES = 21,
	DC_WAVE_BYTES = 31
};

/* 编译结果 */
struct CompiledConfig
{
	std::vector<uint8_t> blob;		// 完整字节流（含头与尾 CRC）
	uint32_t seq = 0;
	uint16_t payloadLen = 0;
	uint16_t crc = 0;
	SlotPlan plan;					// 与 blob 同源的槽位分配（回填要用这份）
};

/* 编译选项 */
struct CompileOptions
{
	SlotPlanOptions slot;					// 槽位分配选项
	uint32_t seq = 0;						// 配置序号
	int maxBlobSize = SIT_CFG_MAX_LEN;		// 整块上限，超了拒绝下发
	uint32_t maxWaveFreqHz = 50u;			// H-P2-2：透传给校验器的奈奎斯特频率上限（0 = 不限）
};

/* 编译：先校验（validateDebugConfig），再分配槽位，再序列化。
   任一步失败返回 false，errors 带原因；失败时不产出可下发的 blob。 */
bool compileDebugConfig(const DebugConfig &cfg, CompiledConfig &out,
						std::vector<DcError> &errors,
						const CompileOptions &options = CompileOptions());

/* 反序列化：只做结构完整性检查（魔数/版本/长度/CRC/条目越界），不做语义校验。
   成功时 out 的 slot 字段按文件里的值填好；samples 顺序 = varId 升序。 */
bool parseConfigBlob(const std::vector<uint8_t> &blob, DebugConfig &out,
					 std::vector<DcError> &errors);

/* blob 头部关键字段（日志/界面显示用，不校验 CRC） */
struct ConfigBlobInfo
{
	uint32_t seq = 0;
	uint16_t version = 0;
	uint16_t payloadLen = 0;
	uint16_t pointCount = 0;
	uint16_t sampleCount = 0;
	uint16_t writeCount = 0;
	uint16_t waveCount = 0;
};
bool readConfigBlobInfo(const std::vector<uint8_t> &blob, ConfigBlobInfo &info);
