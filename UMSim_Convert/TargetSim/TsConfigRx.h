#ifndef TS_CONFIG_RX_H
#define TS_CONFIG_RX_H

/*
 * TsConfigRx.h —— 配置接收状态机（TS05，纯 C++，无 Qt、无 socket）
 *
 * 职责边界：
 *   · 只做「片 → 整块 → 落盘」与「该回什么 ack」；
 *   · 不组帧（CfgAck 的 0x44AA 帧由 TsInstance 用 buildCfgAck 组）；
 *   · 不解析业务字段（points/samples/... 在 TS06 的 TsRuntimeConfig 里）。
 *
 * 两个必须照做的时序（00 号文 §7 TS05 审查点）：
 *   1) **末片先回分片 ack，再回整包 commit ack**：调用方必须先发 onFragment()
 *      返回的 ack，再调 commit() 拿整包 ack。顺序反了上位机还在 TX_SENDING，
 *      会把 commit 当乱序丢弃。
 *   2) commit ack 丢失 → 上位机重发末片 → 再调 commit() 必须能**重发上次的
 *      整包 ack**（本类把结果缓存下来，重复末片不会二次写盘）。
 */

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "TsNvm.h"
#include "TsRuntimeConfig.h"

namespace ts
{

/* 一条待发的 CfgAck（12 B 负载的语义，帧由调用方组） */
struct CfgAckEvent
{
	uint8_t  cpuId;
	uint8_t  result;	/* 0 OK / 1 CRC / 2 VER / 3 NVM_WRITE / 4 TOO_LARGE / 5 BUSY */
	uint16_t fragIdx;	/* 分片号；整包回执 = 0xFFFF */
	uint32_t seq;

	CfgAckEvent() : cpuId(0), result(0), fragIdx(0), seq(0) {}
};

class ConfigRx
{
public:
	ConfigRx();

	bool open(const std::string &nvmDir, std::string &err);
	void setCpuId(uint8_t cpuId) { m_cpuId = cpuId; }

	/* 收一片。返回**必须立刻**回的分片 ack 条数（0 或 1），写进 out[0]。
	   坏帧头/不足 16 B 无法定位分片号 → 返回 0（上位机会超时重发）。 */
	int onFragment(const uint8_t *payload, size_t len, CfgAckEvent *out, int cap);

	/* 收齐后调用：整包校验 → 写另一槽 → 回读 → 提交 active。
	   未收齐返回 0；已提交过则原样重发上次整包 ack（不重复写盘）。 */
	int commit(CfgAckEvent *out, int cap);

	/* 清 NVM（界面「清 NVM」按钮 → 实例线程调用） */
	bool clearNvm(std::string &err);

	bool isComplete() const;
	bool commitDone() const { return m_committed; }

	uint16_t fragCnt() const { return m_fragCnt; }
	uint16_t fragRecvCount() const;
	uint32_t pendingSeq() const { return m_pendingSeq; }
	uint32_t nvmActiveSeq() const { return m_nvm.activeSeq(); }
	char     nvmActiveSlot() const { return m_nvm.activeSlot(); }
	uint8_t  lastResult() const { return m_lastResult; }
	uint32_t commitCount() const { return m_commitCount; }
	uint32_t commitTries() const { return m_commitTries; }
	uint32_t dupFragCount() const { return m_dupFrag; }
	uint32_t badFragCount() const { return m_badFrag; }
	uint32_t resetCount() const { return m_resetCount; }

	/* 半写注入（TS16）：透传到 Nvm */
	void setAbortAfterBytes(int n) { m_nvm.setAbortAfterBytes(n); }

	/* TS16 故障注入：提交前破坏内存 blob（不污染 NVM）。
	   0=关闭 / 1=CRC（翻负载字节）/ 2=版本（翻 version 低字节）/ 3=长度（翻 payload_len 低字节）。 */
	void setCorruptMode(int mode) { m_corruptMode = mode; }

	/* TS16：每次提交只写一半即返回 ErrIo（active.txt 不动，重启读旧块） */
	void setHalfWrite(bool on) { m_halfWrite = on; }

	/* 诊断：最近一次 commit 的 BlockCheck（0=Ok，其余见 TsRuntimeConfig.h） */
	uint8_t lastBlockCheck() const { return m_lastBlockCheck; }
	uint32_t corruptCount() const { return m_corruptCount; }
	uint32_t halfWriteCount() const { return m_halfWriteCount; }

	/* 上电（TsRuntime）需要读槽与 boot.seq：两者在同一实例线程内使用，不加锁 */
	Nvm &nvm() { return m_nvm; }
	const Nvm &nvm() const { return m_nvm; }

private:
	void clearState();
	void startAssembly(uint32_t totalLen, uint16_t fragCnt);
	CfgAckEvent makeAck(uint8_t result, uint16_t fragIdx, uint32_t seq) const;
	void corruptBlob();			/* TS16：按 m_corruptMode 改内存 blob */

	Nvm m_nvm;
	uint8_t m_cpuId;

	std::vector<uint8_t> m_blob;
	uint32_t m_mask;		/* fragCnt <= 16，每片一位 */
	uint16_t m_fragCnt;
	uint32_t m_totalLen;
	uint32_t m_seq;			/* 从块头读到的 seq（frag0 到达后才有） */

	bool m_committed;
	CfgAckEvent m_lastCommit;
	uint8_t m_lastResult;
	uint32_t m_pendingSeq;

	uint32_t m_commitCount;	/* 成功提交次数 */
	uint32_t m_commitTries;	/* 提交尝试次数（含失败） */
	uint32_t m_dupFrag;
	uint32_t m_badFrag;
	uint32_t m_resetCount;

	/* TS16 故障注入 */
	int      m_corruptMode;
	bool     m_halfWrite;
	uint8_t  m_lastBlockCheck;
	uint32_t m_corruptCount;
	uint32_t m_halfWriteCount;
};

} /* namespace ts */

#endif /* TS_CONFIG_RX_H */
