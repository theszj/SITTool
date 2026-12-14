#include "TsConfigRx.h"
#include "TsFaults.h"

#include "../../shared/proto/proto_def.h"
#include "../../shared/proto/crc16.h"

#include "TsProtocol.h"

#include <string.h>

namespace ts
{

namespace
{

int popcount32(uint32_t v)
{
	int n = 0;
	while (v != 0)
	{
		v &= (v - 1u);
		++n;
	}
	return n;
}

} /* namespace */

ConfigRx::ConfigRx()
	: m_cpuId(0)
	, m_mask(0)
	, m_fragCnt(0)
	, m_totalLen(0)
	, m_seq(0)
	, m_committed(false)
	, m_lastResult(0)
	, m_pendingSeq(0)
	, m_commitCount(0)
	, m_commitTries(0)
	, m_dupFrag(0)
	, m_badFrag(0)
	, m_resetCount(0)
	, m_corruptMode(0)
	, m_halfWrite(false)
	, m_lastBlockCheck(0)
	, m_corruptCount(0)
	, m_halfWriteCount(0)
{
}

bool ConfigRx::open(const std::string &nvmDir, std::string &err)
{
	return m_nvm.open(nvmDir, err) == Ok;
}

CfgAckEvent ConfigRx::makeAck(uint8_t result, uint16_t fragIdx, uint32_t seq) const
{
	CfgAckEvent e;
	e.cpuId = m_cpuId;
	e.result = result;
	e.fragIdx = fragIdx;
	e.seq = seq;
	return e;
}

bool ConfigRx::isComplete() const
{
	if (m_fragCnt == 0 || m_blob.size() != (size_t)m_totalLen)
	{
		return false;
	}
	return popcount32(m_mask) == (int)m_fragCnt;
}

uint16_t ConfigRx::fragRecvCount() const
{
	return (uint16_t)popcount32(m_mask);
}

void ConfigRx::clearState()
{
	m_blob.clear();
	m_mask = 0;
	m_fragCnt = 0;
	m_totalLen = 0;
	m_seq = 0;
	m_committed = false;
	m_lastCommit = CfgAckEvent();
}

void ConfigRx::startAssembly(uint32_t totalLen, uint16_t fragCnt)
{
	m_blob.assign((size_t)totalLen, 0);
	m_totalLen = totalLen;
	m_fragCnt = fragCnt;
	m_mask = 0;
	m_seq = 0;
	m_committed = false;
}

/* ------------------------------------------------------------------
 * 收一片
 * ------------------------------------------------------------------ */

int ConfigRx::onFragment(const uint8_t *payload, size_t len, CfgAckEvent *out, int cap)
{
	if (out == NULL || cap < 1 || payload == NULL)
	{
		return 0;
	}

	FragHeader fh;
	if (parseFragHeader(payload, len, fh) != ParseOk)
	{
		++m_badFrag;
		return 0;		/* 分片头都不成，无从知道该回哪个分片号 */
	}

	const size_t dataLen = len - (size_t)kFragHeaderLen;
	const uint8_t *data = payload + (size_t)kFragHeaderLen;

	bool ok = true;
	bool tooLarge = false;

	if (fh.fragCnt == 0 || fh.fragCnt > (uint16_t)SIT_FRAG_MAX_CNT)
	{
		ok = false;
	}
	if (fh.fragIdx >= fh.fragCnt)
	{
		ok = false;
	}
	if (fh.totalLen == 0)
	{
		ok = false;
	}
	else if (fh.totalLen > (uint32_t)SIT_CFG_MAX_LEN)
	{
		ok = false;
		tooLarge = true;
	}
	if (dataLen > (size_t)SIT_FRAG_PAYLOAD_MAX)
	{
		ok = false;
	}
	/* 越界用减法判：先保证 dataLen <= totalLen，再看 off <= totalLen - dataLen */
	if (dataLen > (size_t)fh.totalLen || fh.fragOff > fh.totalLen - (uint32_t)dataLen)
	{
		ok = false;
	}

	if (!ok)
	{
		++m_badFrag;
		out[0] = makeAck(tooLarge ? (uint8_t)SIT_CFG_ACK_TOO_LARGE : (uint8_t)SIT_CFG_ACK_CRC,
						 fh.fragIdx, m_seq);
		return 1;
	}

	/* 长度或总片数变了 = 新一次下发（含"整包 CRC 错后从 0 片重来"）。
	   必须在 CRC 校验**之前**清，否则上一块已 commit 的完整状态会残留，
	   下一片坏 CRC 时会误把旧的 commit ack 再发一次。 */
	const bool hadState = (m_totalLen != 0);
	if (m_totalLen != fh.totalLen || m_fragCnt != fh.fragCnt)
	{
		clearState();
		startAssembly(fh.totalLen, fh.fragCnt);
		if (hadState)
		{
			++m_resetCount;
		}
	}

	if (crc16_ccitt(data, dataLen) != fh.fragCrc)
	{
		++m_badFrag;
		out[0] = makeAck((uint8_t)SIT_CFG_ACK_CRC, fh.fragIdx, m_seq);
		return 1;
	}

	/* 同长度也可能是新一次下发（配置结构不变、只改了 seq 或参数，非常常见）：
	   同位置字节完全相等才算"真重传"，否则按新块重来 */
	const uint32_t bit = (uint32_t)1u << fh.fragIdx;
	if ((m_mask & bit) != 0 && dataLen > 0
		&& memcmp(&m_blob[(size_t)fh.fragOff], data, dataLen) != 0)
	{
		clearState();
		startAssembly(fh.totalLen, fh.fragCnt);
		++m_resetCount;
	}

	if ((m_mask & bit) != 0)
	{
		++m_dupFrag;		/* 重复片：幂等，不覆盖已校验的数据 */
	}
	else
	{
		if (dataLen > 0)
		{
			memcpy(&m_blob[(size_t)fh.fragOff], data, dataLen);
		}
		m_mask |= bit;
	}

	/* frag0 到手后，seq 才能从块头读出来（分片头里没有 seq） */
	if ((m_mask & 1u) != 0 && m_blob.size() >= (size_t)SIT_CFG_HEAD_LEN)
	{
		m_seq = readBE32(&m_blob[SIT_CFG_OFF_SEQ]);
	}

	out[0] = makeAck((uint8_t)SIT_CFG_ACK_OK, fh.fragIdx, m_seq);
	return 1;
}

/* ------------------------------------------------------------------
 * 收齐后：整包校验 + 落盘 + 回执
 * ------------------------------------------------------------------ */

int ConfigRx::commit(CfgAckEvent *out, int cap)
{
	if (out == NULL || cap < 1 || !isComplete())
	{
		return 0;
	}

	/* 已提交过：原样重发上次结果（commit ack 丢失 → 上位机重发末片走这里） */
	if (m_committed)
	{
		out[0] = m_lastCommit;
		return 1;
	}

	/* TS16：只改内存 blob，不碰 NVM；失败后 clearState 会丢弃这次装配 */
	if (m_corruptMode != 0 && !m_blob.empty())
	{
		corruptBlob();
		++m_corruptCount;
	}

	BlockInfo info;
	const BlockCheck chk = checkBlock(&m_blob[0], m_blob.size(), info);
	m_lastBlockCheck = (uint8_t)chk;
	++m_commitTries;

	CfgAckEvent ack = makeAck((uint8_t)SIT_CFG_ACK_CRC, (uint16_t)SIT_CFG_ACK_FRAG_COMMIT, m_seq);

	if (chk != BlockOk)
	{
		ack.result = (chk == BlockBadVersion) ? (uint8_t)SIT_CFG_ACK_VER
											  : (uint8_t)SIT_CFG_ACK_CRC;
		m_lastResult = ack.result;
		out[0] = ack;
		clearState();		/* 结构性/CRC 错：上位机会从 0 片重来，先清干净 */
		return 1;
	}

	/* TS16：半写 = 只落一半就返回 ErrIo；active.txt 不动，重启仍读旧块 */
	if (m_halfWrite)
	{
		const size_t half = m_blob.size() / 2u;
		m_nvm.setAbortAfterBytes((int)half);
		++m_halfWriteCount;
	}
	else
	{
		m_nvm.setAbortAfterBytes(-1);
	}

	std::string err;
	const Result r = m_nvm.commit(&m_blob[0], m_blob.size(), info.seq, info.crc, err);

	ack.seq = info.seq;
	if (r == Ok)
	{
		ack.result = (uint8_t)SIT_CFG_ACK_OK;
		m_pendingSeq = info.seq;
		++m_commitCount;
	}
	else
	{
		ack.result = (uint8_t)SIT_CFG_ACK_NVM_WRITE;
	}

	m_lastCommit = ack;
	m_lastResult = ack.result;
	m_committed = true;
	out[0] = ack;
	return 1;
}

bool ConfigRx::clearNvm(std::string &err)
{
	const Result r = m_nvm.clearAll(err);
	clearState();
	m_pendingSeq = 0;
	m_lastResult = 0;
	return r == Ok;
}

/* ------------------------------------------------------------------
 * TS16：故障注入（只改内存装配副本，NVM 里不会留下坏块）
 * ------------------------------------------------------------------ */
void ConfigRx::corruptBlob()
{
	const size_t head = (size_t)SIT_CFG_HEAD_LEN;

	switch (m_corruptMode)
	{
	case (int)FaultCorruptCrc:
		/* 翻负载第一个字节；没有负载就翻 CRC 低字节 */
		if (m_blob.size() > head + 2u)
		{
			m_blob[head] = (uint8_t)(m_blob[head] ^ 0xFFu);
		}
		else if (m_blob.size() > head)
		{
			m_blob[head] = (uint8_t)(m_blob[head] ^ 0xFFu);
		}
		break;

	case (int)FaultCorruptVer:
		/* 版本是大端 u16：翻低字节，2 → 3 */
		if (m_blob.size() > (size_t)SIT_CFG_OFF_VERSION + 1u)
		{
			m_blob[(size_t)SIT_CFG_OFF_VERSION + 1u] =
				(uint8_t)(m_blob[(size_t)SIT_CFG_OFF_VERSION + 1u] ^ 0x01u);
		}
		break;

	case (int)FaultCorruptLen:
		/* payload_len 是大端 u16：翻低字节，长度立即不自洽（BlockBadLength） */
		if (m_blob.size() > (size_t)SIT_CFG_OFF_PAYLOAD_LEN + 1u)
		{
			m_blob[(size_t)SIT_CFG_OFF_PAYLOAD_LEN + 1u] =
				(uint8_t)(m_blob[(size_t)SIT_CFG_OFF_PAYLOAD_LEN + 1u] ^ 0x01u);
		}
		break;

	default:
		break;
	}
}

} /* namespace ts */
