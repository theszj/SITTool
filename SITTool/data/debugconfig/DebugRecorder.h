#pragma once

/*
	DebugRecorder —— 存盘与回放（U19）

	对应 04 号文 U19 / 03 §3.5。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	格式：
	  主格式  二进制：每条 pktSeq(2B) + slot(2B) + value(4B) = 8B（大端，无精度损失）
	  交换格式 CSV：变量名, 周期, 值
	  元数据  .meta.json：配置 seq、程序点表、变量表、软件版本、采集时间

	判据：存→重载→逐点一致（浮点按位比较）。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

/* 单条录制记录 */
struct RecordEntry
{
	uint16_t pktSeq;
	uint16_t slot;
	uint32_t value;		// 原始 4 字节（f32 按位模式）
};

/* 录制配置快照中的槽位变量定义（record.json v2 的 varDefs / 回放绑定构建用） */
struct DeployedVarDef
{
	uint16_t slot = 0;			// 起始槽位号（与 compiled.plan.slotOfSample[k] 一致）
	std::string varName;		// 变量全名（UTF-8）
	uint8_t type = 0;			// sit_var_type_t 枚举值
	uint8_t width = 0;			// 字节宽度（1/2/4/8；f64 占 2 槽）
	uint32_t addr = 0;			// ELF 符号地址（手工地址时为填写地址）
	uint8_t ppId = 0;			// 所属程序点 ID
};

/* 元数据 */
struct RecordMeta
{
	uint32_t configSeq = 0;
	std::string softwareVersion;
	std::string recordTime;
	std::string note;
};

class DebugRecorder
{
public:
	DebugRecorder();

	/* ---- 录制 ---- */
	void append(uint16_t pktSeq, uint16_t slot, uint32_t value);
	void setMeta(const RecordMeta &meta);
	const RecordMeta &meta() const;
	size_t count() const;
	const std::vector<RecordEntry> &entries() const;
	void clear();

	/* ---- 二进制序列化（主格式） ---- */
	std::vector<uint8_t> toBinary() const;
	bool fromBinary(const uint8_t *data, size_t len);

	/* ---- CSV 导出（交换格式） ---- */
	std::string toCsv(const std::vector<std::string> &varNames) const;
	bool fromCsv(const std::string &csv);

	/* ---- 元数据 JSON ---- */
	std::string metaToJson() const;
	bool metaFromJson(const std::string &json);

	/* ---- 点对点比较（判据：存→重载→逐点一致） ---- */
	bool equals(const DebugRecorder &other) const;

	/* 大端工具（public 供测试） */
	static void writeBE16(uint8_t *p, uint16_t v);
	static void writeBE32(uint8_t *p, uint32_t v);
	static uint16_t readBE16(const uint8_t *p);
	static uint32_t readBE32(const uint8_t *p);

private:
	std::vector<RecordEntry> m_entries;
	RecordMeta m_meta;
};
