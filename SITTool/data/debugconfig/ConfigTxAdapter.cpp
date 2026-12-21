#include "ConfigTxAdapter.h"

/* ---- 大端读写（U09 口径：禁止 memcpy 结构体）---- */

uint16_t ConfigTxAdapter::readBE16(const uint8_t *p)
{
	return (uint16_t(p[0]) << 8) | uint16_t(p[1]);
}

uint32_t ConfigTxAdapter::readBE32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
	       (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

/* ---- 构造 / 初始化 ---- */

ConfigTxAdapter::ConfigTxAdapter()
	: m_sink(this), m_sendFn(nullptr), m_sendCtx(nullptr), m_cpuId(0)
{
	m_tx.setSink(&m_sink);
}

void ConfigTxAdapter::setSender(RawSendFn fn, void *ctx)
{
	m_sendFn = fn;
	m_sendCtx = ctx;
}

void ConfigTxAdapter::setCpuId(uint8_t cpuId)
{
	m_cpuId = cpuId;
	m_tx.setCpuId(cpuId);
}

void ConfigTxAdapter::setTimeouts(uint32_t fragTimeoutMs, uint32_t commitTimeoutMs)
{
	m_tx.setTimeouts(fragTimeoutMs, commitTimeoutMs);
}

/* ---- ITxSink 桥接 ---- */

void ConfigTxAdapter::handleSendFragment(uint8_t cpuId, uint16_t fragIdx,
                                          const uint8_t *payload, size_t len)
{
	if (m_sendFn)
		m_sendFn(m_sendCtx, cpuId, fragIdx, payload, len);
}

void ConfigTxAdapter::handleLog(const char *category, uint32_t code, uint32_t detail)
{
	/* 日志五元组留 U18；此处仅保留入口，后续接统一日志 Log::（原 LogTool 已随 C-4 删除） */
	(void)category; (void)code; (void)detail;
}

/* ---- 对外 API ---- */

bool ConfigTxAdapter::start(const std::vector<uint8_t> &blob, uint32_t seq, uint32_t nowMs)
{
	return m_tx.start(blob, seq, nowMs);
}

void ConfigTxAdapter::tick(uint32_t nowMs)
{
	m_tx.tick(nowMs);
}

TxState ConfigTxAdapter::state() const
{
	return m_tx.state();
}

TxFailReason ConfigTxAdapter::failReason() const
{
	return m_tx.failReason();
}

bool ConfigTxAdapter::isBusy() const
{
	TxState s = m_tx.state();
	return s == TX_SENDING || s == TX_WAIT_COMMIT;
}

uint16_t ConfigTxAdapter::fragCount() const
{
	return m_tx.fragCount();
}

uint16_t ConfigTxAdapter::currentFragIdx() const
{
	return m_tx.currentFragIdx();
}

/* ---- CfgAck 解析（12 B 大端） ----
 *  布局：ackMagic(2) cpuId(1) result(1) fragIdx(2) seq(4) crc(2)
 *  事件映射见头文件约定 4。
 */
void ConfigTxAdapter::onCfgAck(const uint8_t *payload, size_t len, uint32_t nowMs)
{
	if (payload == nullptr || len < SIT_CFG_ACK_LEN)
		return;

	const uint16_t ackMagic = readBE16(payload);
	if (ackMagic != SIT_CFG_ACK_MAGIC)
		return;

	const uint8_t ackCpuId = payload[2];
	if (ackCpuId != m_cpuId)
		return;

	const uint8_t result  = payload[3];
	const uint16_t fragIdx = readBE16(payload + 4);
	const uint32_t ackSeq = readBE32(payload + 6);
	/* const uint16_t crc  = readBE16(payload + 10); —— 供 U18 诊断 */

	/* H-P0-3：校验回执序号（目标机在早期格式/CRC错分片上允许回 ackSeq==0，故放行 0；
	   非零且与当前会话 m_tx.seq() 不一致则视为旧会话/错序回执，拒绝驱动状态机） */
	if (ackSeq != 0u && m_tx.seq() != 0u && ackSeq != m_tx.seq())
		return;

	/* H-P0-3：必须在单分片推进前拦截 BUSY（RUN/WAIT_GO 门禁拒绝 0x12），避免误重传或误推进 */
	if (result == SIT_CFG_ACK_BUSY)
	{
		m_tx.onBusy(fragIdx, nowMs);
		return;
	}

	const bool isCommit = (fragIdx == SIT_CFG_ACK_FRAG_COMMIT);

	if (!isCommit)
	{
		/* 分片级 */
		if (result == SIT_CFG_ACK_OK)
			m_tx.onFragAck(fragIdx, nowMs);
		else
			m_tx.onNak(fragIdx, false, nowMs);
	}
	else
	{
		/* 单片配置（fragCnt==1）时，设备把"末片确认"与"整包回执"合并成
		   一条 fragIdx=0xFFFF 的回执（核心如此，真机也可能如此）。此时状态机
		   仍停在 TX_SENDING 等末片 ack，若不先推进，onCommitResult 会因
		   state != TX_WAIT_COMMIT 直接 IGNORE —— 现场表现就是
		   "配置其实已生效（boot/seq 都变了），界面却报下发失败"。
		   仅在「当前正是最后一片」时推进，避免设备异常时误发下一片。 */
		if (m_tx.state() == TX_SENDING
			&& (uint32_t)m_tx.currentFragIdx() + 1u == (uint32_t)m_tx.fragCount())
		{
			m_tx.onFragAck(m_tx.currentFragIdx(), nowMs);
		}

		/* 整包级 */
		if (result == SIT_CFG_ACK_OK)
			m_tx.onCommitResult(true, 0, false, nowMs);
		else if (result == SIT_CFG_ACK_CRC)
			m_tx.onCommitResult(false, 0, true, nowMs);		// 从 0 片重来
		else
			m_tx.onCommitResult(false, result, false, nowMs);	// 失败不重发
	}
}
