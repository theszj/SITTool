#pragma once

/*
	DebugStatus —— 0x14 调试状态帧负载解析（U40 提案 v1）

	线上布局（大端，29 B，见 shared/proto/proto_def.h 第 12 节）：
	  magic(2) ver(1) cpuId(1) state(1) flags(1) goState(1) bpUsed(1) bpLimit(1)
	  unregMask(2) missMask(2) bootSeq(4) configSeq(4) cycleCounter(4)
	  txDrop(2) crc(2)

	设计约定：
	1) **纯 C++**：无 Qt、无 Q_OBJECT，可 g++ 独立编译与单元测试。
	2) **禁止 memcpy 结构体**：逐字节大端读（x86 小端会静默反字节序，U09 教训）。
	3) CPU 号做**交叉校验**：负载里的 cpu_id 必须与帧头一致，不一致整帧不认 ——
	   组播环境下一旦错配，界面会把 A 台的状态显示成 B 台的。
	4) CRC 校验可关（`verifyCrc=false`）：联调初期飞控方可能先不实现 CRC，
	   关掉后仍能用其余字段验证链路，不必为此改代码重编。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>

struct DebugStatus
{
	int      cpuId = -1;		// 负载自报的 CPU 号（-1 = 未解析）
	uint8_t  ver = 0;
	uint8_t  state = 0;
	uint8_t  flags = 0;
	uint8_t  goState = 0;
	uint8_t  bpUsed = 0;
	uint8_t  bpLimit = 0;
	uint16_t unregMask = 0;
	uint16_t missMask = 0;
	uint32_t bootSeq = 0;
	uint32_t configSeq = 0;
	uint32_t cycleCounter = 0;
	uint16_t txDrop = 0;
};

enum DbgStatusParseResult
{
	DBG_ST_OK = 0,
	DBG_ST_TOO_SHORT,		// 长度不足 29
	DBG_ST_BAD_MAGIC,		// st_magic != 0x4453
	DBG_ST_BAD_VER,			// ver != 1（未知版本不猜）
	DBG_ST_BAD_CPU,			// 负载 cpu_id 与帧头不符
	DBG_ST_BAD_CRC			// CRC16 不符
};

/* 解析。expectCpuId < 0 表示不做 CPU 交叉校验（仅自测用）。
   成功时 out 被填满并返回 DBG_ST_OK；失败时 out 内容不可用。 */
DbgStatusParseResult dbgStatusParse(const uint8_t *payload, size_t len,
									int expectCpuId, DebugStatus &out,
									bool verifyCrc = true);

/* 解析失败的英文/中文说明（日志用；中文串是执行字符集，Qt 侧用 fromLocal8Bit） */
const char *dbgStatusParseText(DbgStatusParseResult result);

/* state 的中文名（未知值给"未知"） */
const char *dbgStateName(uint8_t state);

/* flags 逐位展开成"配置有效|GO 已放行"这种串；零给"无" */
std::string dbgFlagsText(uint8_t flags);

/* bpLimit/bpUsed 是否适用：0xFF = 不适用（走插桩方式，没有"断点数"概念） */
bool dbgBpApplicable(uint8_t bpLimit);
