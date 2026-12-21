#include "ConfigTransmitter.h"

#include "../../../shared/proto/crc16.h"

/* ------------------------------------------------------------------
 * 日志类别（稳定 ASCII，给 U18 的五元组用）
 * ------------------------------------------------------------------ */
static const char *const LOG_ACK_OK = "tx.ack_ok";
static const char *const LOG_ACK_STALE = "tx.ack_stale";
static const char *const LOG_NAK_FRAG = "tx.nak_frag";
static const char *const LOG_NAK_COMMIT = "tx.nak_commit";
static const char *const LOG_COMMIT_OK = "tx.commit_ok";
static const char *const LOG_COMMIT_NVM = "tx.commit_nvm";
static const char *const LOG_COMMIT_CRC = "tx.commit_crc";
static const char *const LOG_TIMEOUT_FRAG = "tx.timeout_frag";
static const char *const LOG_TIMEOUT_COMMIT = "tx.timeout_commit";
static const char *const LOG_ROUND_LIMIT = "tx.round_limit";
static const char *const LOG_IGNORE = "tx.ignore";
static const char *const LOG_BUSY = "tx.busy";

/* ------------------------------------------------------------------
 * 头写入：固定大端、无填充（proto_def.h 的 SIT_PROTO_BIG_ENDIAN，现网大端）。
 * 与 U6 DebugConfigCompiler 的 putU16/putU32 同口径：改字节序只改这里，
 * **不 memcpy 结构体**（x86 是小端，memcpy 会把线上字节序写反）。
 * ------------------------------------------------------------------ */

static void putU16(std::vector<uint8_t> &out, uint16_t v)
{
	out.push_back((uint8_t)((v >> 8) & 0xFFu));
	out.push_back((uint8_t)(v & 0xFFu));
}

static void putU32(std::vector<uint8_t> &out, uint32_t v)
{
	out.push_back((uint8_t)((v >> 24) & 0xFFu));
	out.push_back((uint8_t)((v >> 16) & 0xFFu));
	out.push_back((uint8_t)((v >> 8) & 0xFFu));
	out.push_back((uint8_t)(v & 0xFFu));
}

/* ------------------------------------------------------------------
 * 构造 / 基本设置
 * ------------------------------------------------------------------ */

ConfigTransmitter::ConfigTransmitter()
	: m_sink(NULL)
	, m_cpuId(0)
	, m_seq(0)
	, m_fragCnt(0)
	, m_fragIdx(0)
	, m_sentCount(0)
	, m_roundCount(0)
	, m_commitResent(false)
	, m_state(TX_IDLE)
	, m_failReason(TX_FAIL_NONE)
	, m_lastSendMs(0)
	, m_waitCommitMs(0)
	, m_fragTimeoutMs(200)
	, m_commitTimeoutMs(2000)
{
}

void ConfigTransmitter::setTimeouts(uint32_t fragTimeoutMs, uint32_t commitTimeoutMs)
{
	/* 0 = "这一项不动"：只改一半的调用方不会把另一项清掉 */
	if (fragTimeoutMs > 0)
	{
		m_fragTimeoutMs = fragTimeoutMs;
	}
	if (commitTimeoutMs > 0)
	{
		m_commitTimeoutMs = commitTimeoutMs;
	}
}

uint32_t ConfigTransmitter::fragTimeoutMs() const
{
	return m_fragTimeoutMs;
}

uint32_t ConfigTransmitter::commitTimeoutMs() const
{
	return m_commitTimeoutMs;
}

void ConfigTransmitter::setSink(ITxSink *sink)
{
	m_sink = sink;
}

void ConfigTransmitter::setCpuId(uint8_t cpuId)
{
	m_cpuId = cpuId;
}

void ConfigTransmitter::log(const char *category, uint32_t code, uint32_t detail)
{
	if (m_sink != NULL)
	{
		m_sink->onLog(category, code, detail);
	}
}

void ConfigTransmitter::reset()
{
	m_blob.clear();
	m_sendBuf.clear();
	m_seq = 0;
	m_fragCnt = 0;
	m_fragIdx = 0;
	m_sentCount = 0;
	m_roundCount = 0;
	m_commitResent = false;
	m_state = TX_IDLE;
	m_failReason = TX_FAIL_NONE;
	m_lastSendMs = 0;
	m_waitCommitMs = 0;
}

/* ------------------------------------------------------------------
 * 分片与发送
 * ------------------------------------------------------------------ */

uint16_t ConfigTransmitter::lastFragIdx() const
{
	return (m_fragCnt == 0) ? 0 : (uint16_t)(m_fragCnt - 1);
}

void ConfigTransmitter::sendCurrentFragment(uint32_t nowMs)
{
	if (m_sink == NULL || m_fragCnt == 0 || m_fragIdx >= m_fragCnt)
	{
		return;
	}

	const size_t off = (size_t)m_fragIdx * (size_t)SIT_FRAG_PAYLOAD_MAX;
	size_t len = (size_t)SIT_FRAG_PAYLOAD_MAX;
	if (off + len > m_blob.size())
	{
		len = m_blob.size() - off;
	}

	const uint16_t fragCrc = crc16_ccitt(m_blob.empty() ? NULL : &m_blob[off], len);

	/* 组装 16 B FragHeader（**大端**）+ 载荷，放进内部缓冲
	   （回调返回后即失效，调用方须拷贝）。字段序按 proto_def.h 第 6 节。 */
	m_sendBuf.clear();
	m_sendBuf.reserve(sizeof(sit_frag_header_t) + len);
	putU16(m_sendBuf, (uint16_t)SIT_FRAG_MAGIC);	/* frag_magic */
	putU32(m_sendBuf, (uint32_t)m_blob.size());		/* total_len   */
	putU16(m_sendBuf, m_fragIdx);					/* frag_idx    */
	putU16(m_sendBuf, m_fragCnt);					/* frag_cnt    */
	putU32(m_sendBuf, (uint32_t)off);				/* frag_off    */
	putU16(m_sendBuf, fragCrc);						/* frag_crc    */
	if (len > 0)
	{
		m_sendBuf.insert(m_sendBuf.end(), m_blob.begin() + (size_t)off,
						 m_blob.begin() + (size_t)off + len);
	}

	m_sink->onSendFragment(m_cpuId, m_fragIdx, &m_sendBuf[0], m_sendBuf.size());

	++m_sentCount;
	m_lastSendMs = nowMs;
}

void ConfigTransmitter::enterFailed(TxFailReason reason)
{
	m_state = TX_FAILED;
	m_failReason = reason;
}

void ConfigTransmitter::restartFromZero(uint32_t nowMs)
{
	/* 整包 CRC 错：不续传，从第 0 片整包重来 */
	m_fragIdx = 0;
	m_sentCount = 0;
	m_commitResent = false;
	m_state = TX_SENDING;
	sendCurrentFragment(nowMs);
}

bool ConfigTransmitter::start(const std::vector<uint8_t> &blob, uint32_t seq, uint32_t nowMs)
{
	/* 无出口就不启传输：sink==NULL 时早退，否则 sendCurrentFragment 会静默空转、
	   m_lastSendMs 停在 0，补上 sink 后 tick 会立刻误判超时。 */
	if (m_sink == NULL)
	{
		return false;
	}
	if (blob.empty())
	{
		return false;
	}
	const uint32_t cnt = (uint32_t)((blob.size() + SIT_FRAG_PAYLOAD_MAX - 1) / SIT_FRAG_PAYLOAD_MAX);
	if (cnt == 0 || cnt > (uint32_t)SIT_FRAG_MAX_CNT)
	{
		return false;
	}

	m_blob = blob;
	m_seq = seq;
	m_fragCnt = (uint16_t)cnt;
	m_fragIdx = 0;
	m_sentCount = 0;
	m_roundCount = 1;		/* 首发即第 1 轮 */
	m_commitResent = false;
	m_failReason = TX_FAIL_NONE;
	m_state = TX_SENDING;
	m_waitCommitMs = nowMs;

	sendCurrentFragment(nowMs);
	return true;
}

/* ------------------------------------------------------------------
 * 事件：时间推进
 * ------------------------------------------------------------------ */

void ConfigTransmitter::tick(uint32_t nowMs)
{
	if (m_state == TX_SENDING)
	{
		if (!timeoutReached(nowMs, m_lastSendMs, m_fragTimeoutMs))
		{
			return;
		}
		if (m_sentCount >= (uint32_t)TX_MAX_SEND_PER_FRAG)
		{
			/* 3 次发送用尽：不再发第 4 次 */
			log(LOG_TIMEOUT_FRAG, 1, m_fragIdx);
			enterFailed(TX_FAIL_FRAG_TIMEOUT);
			return;
		}
		log(LOG_TIMEOUT_FRAG, 2, m_fragIdx);
		sendCurrentFragment(nowMs);
		return;
	}

	if (m_state == TX_WAIT_COMMIT)
	{
		if (!timeoutReached(nowMs, m_waitCommitMs, m_commitTimeoutMs))
		{
			return;
		}
		if (m_commitResent)
		{
			/* 已重发过末片一次，仍无回执 */
			log(LOG_TIMEOUT_COMMIT, 2, m_fragIdx);
			enterFailed(TX_FAIL_COMMIT_TIMEOUT);
			return;
		}
		/* 整包回执超时：重发末片 1 次 */
		log(LOG_TIMEOUT_COMMIT, 1, m_fragIdx);
		m_commitResent = true;
		m_fragIdx = lastFragIdx();
		sendCurrentFragment(nowMs);
		m_waitCommitMs = nowMs;
		return;
	}

	/* IDLE / DONE / FAILED：忽略 + 计数 */
	log(LOG_IGNORE, 1, nowMs);
}

/* ------------------------------------------------------------------
 * 事件：片确认（停等推进）
 * ------------------------------------------------------------------ */

void ConfigTransmitter::onFragAck(uint16_t fragIdx, uint32_t nowMs)
{
	if (m_state != TX_SENDING)
	{
		log(LOG_IGNORE, 2, fragIdx);
		return;
	}
	if (fragIdx != m_fragIdx)
	{
		/* 乱序/迟到/重复 ack：忽略，不推进、不计重发 */
		log(LOG_ACK_STALE, 1, fragIdx);
		return;
	}

	log(LOG_ACK_OK, 1, fragIdx);

	/* 推进到下一片。事件时刻 = nowMs，作为新一片的停等基准
	   （迟到的 ack 不吃下一片的超时窗口）。 */
	if ((uint32_t)m_fragIdx + 1u < (uint32_t)m_fragCnt)
	{
		++m_fragIdx;
		m_sentCount = 0;
		sendCurrentFragment(nowMs);
		return;
	}

	/* 末片已确认：等整包回执，起 2 s 计时（以事件时刻为基准） */
	m_state = TX_WAIT_COMMIT;
	m_waitCommitMs = nowMs;
	m_lastSendMs = nowMs;
	m_commitResent = false;
}

/* ------------------------------------------------------------------
 * 事件：NAK
 * ------------------------------------------------------------------ */

void ConfigTransmitter::onNak(uint16_t fragIdx, bool isCommitStage, uint32_t nowMs)
{
	if (isCommitStage)
	{
		/* 整包 CRC 错：从第 0 片重来，轮数 +1；轮数用尽 -> FAILED(COMMIT_CRC) */
		if (m_state != TX_WAIT_COMMIT)
		{
			log(LOG_IGNORE, 3, fragIdx);
			return;
		}
		log(LOG_NAK_COMMIT, 1, fragIdx);
		if (m_roundCount >= (uint32_t)TX_MAX_ROUNDS)
		{
			/* 轮数信息走日志："轮数用尽"是处置过程，不是失败原因 */
			log(LOG_ROUND_LIMIT, m_roundCount, fragIdx);
			enterFailed(TX_FAIL_COMMIT_CRC);
			return;
		}
		++m_roundCount;
		restartFromZero(nowMs);
		return;
	}

	/* 单片 NAK：立即重发当前片（不等超时），以事件时刻为基准 */
	if (m_state != TX_SENDING || fragIdx != m_fragIdx)
	{
		log(LOG_ACK_STALE, 2, fragIdx);
		return;
	}
	log(LOG_NAK_FRAG, 1, fragIdx);
	if (m_sentCount >= (uint32_t)TX_MAX_SEND_PER_FRAG)
	{
		enterFailed(TX_FAIL_NAK);
		return;
	}
	sendCurrentFragment(nowMs);
}

/* ------------------------------------------------------------------
 * 事件：整包回执
 * ------------------------------------------------------------------ */

void ConfigTransmitter::onCommitResult(bool ok, uint32_t nvmCode, bool isCrcError, uint32_t nowMs)
{
	if (m_state != TX_WAIT_COMMIT)
	{
		log(LOG_IGNORE, 4, ok ? 1u : 0u);
		return;
	}

	if (ok)
	{
		log(LOG_COMMIT_OK, 1, nvmCode);
		m_state = TX_DONE;
		m_failReason = TX_FAIL_NONE;
		return;
	}

	if (isCrcError)
	{
		/* 与 onNak(*, true) 同路（03 §3.2.3：整包 CRC 错 -> 从第 0 片重发，不续传） */
		log(LOG_COMMIT_CRC, 1, nvmCode);
		if (m_roundCount >= (uint32_t)TX_MAX_ROUNDS)
		{
			log(LOG_ROUND_LIMIT, m_roundCount, m_fragIdx);
			enterFailed(TX_FAIL_COMMIT_CRC);
			return;
		}
		++m_roundCount;
		restartFromZero(nowMs);
		return;
	}

	/* NVM 写失败：重发无意义，直接失败 */
	log(LOG_COMMIT_NVM, 1, nvmCode);
	enterFailed(TX_FAIL_COMMIT_NVM);
}

void ConfigTransmitter::onBusy(uint16_t fragIdx, uint32_t nowMs)
{
	(void)nowMs;
	/* H-P0-3：对端在 RUN/WAIT_GO 门禁返回 SIT_CFG_ACK_BUSY，立即中止不重传 */
	if (m_state != TX_SENDING && m_state != TX_WAIT_COMMIT)
	{
		log(LOG_IGNORE, 5, fragIdx);
		return;
	}
	log(LOG_BUSY, 1, fragIdx);
	enterFailed(TX_FAIL_BUSY);
}

/* ------------------------------------------------------------------
 * 观测
 * ------------------------------------------------------------------ */

TxState ConfigTransmitter::state() const
{
	return m_state;
}

TxFailReason ConfigTransmitter::failReason() const
{
	return m_failReason;
}

uint32_t ConfigTransmitter::seq() const
{
	return m_seq;
}

uint16_t ConfigTransmitter::currentFragIdx() const
{
	return m_fragIdx;
}

uint16_t ConfigTransmitter::fragCount() const
{
	return m_fragCnt;
}

uint32_t ConfigTransmitter::sentCountOfCurrentFrag() const
{
	return m_sentCount;
}

uint32_t ConfigTransmitter::roundCount() const
{
	return m_roundCount;
}
