#pragma once

/*
	配置下发传输骨架（分片 + 停等重传，纯逻辑不含 socket）

	对应 04 号文第六节第 11 步、03 号文 §3.2.2（分片头）/ §3.2.3（停等重传）。

	设计约定：
	1) 本文件**不依赖 Qt**、无 Q_OBJECT：只用 <stdint.h>/<stddef.h>/<vector>，
	   便于用 g++ 独立编译与单元测试。
	2) **Q_OBJECT 信号壳留 U10**：本机无 MSVC/QTDIR，现在包等于交付"看起来能编、
	   实则没验过"的代码。对外动作全部走 ITxSink 注入（U10 接 socket，U9 用 mock）。
	3) **单 CPU 一实例**：多 CPU 编排留 U17，由数组持有多个 ConfigTransmitter；
	   每实例自带 cpuId，回调里带出去。
	4) **时间由 tick(nowMs) 注入**，不用 QTimer、不读系统时钟；超时判定用无符号
	   差值，天然处理 32 位毫秒回绕（见 impl 里的 elapsed 计算）。
	5) **不定义线上帧格式**：确认/NAK 的帧由 U10 随 proto_def.h 一起定，本层只用
	   抽象事件（onFragAck/onNak/onCommitResult）表达语义。
	6) **不改 proto_def.h**：分片头直接用既有的 sit_frag_header_t（16 B），
	   字节序按 SIT_PROTO_BIG_ENDIAN（现网大端）手工写入，**不 memcpy 结构体**。
	7) onSendFragment 的 payload 指针**回调返回后即失效**（内部复用缓冲），
	   调用方必须在回调内拷走，不得保存指针。
*/

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "../../../shared/proto/proto_def.h"

/* ------------------------------------------------------------------
 * 传输失败原因（传输层事实，**不进 DcErrorCode**，40 项码表保持不动）
 * ------------------------------------------------------------------ */
enum TxFailReason
{
	TX_FAIL_NONE = 0,
	TX_FAIL_FRAG_TIMEOUT,		// 单片 3 次发送用尽仍无 ack
	TX_FAIL_NAK,				// 对端回 NAK 且已按规则重发完
	TX_FAIL_COMMIT_TIMEOUT,		// 整包回执超时（重发末片后仍无）
	TX_FAIL_COMMIT_NVM,			// 回执带 NVM 写失败
	TX_FAIL_COMMIT_CRC,			// 整包 CRC 错且整包重来轮数用尽（轮数信息走 onLog）
	TX_FAIL_BUSY				// 对端在 RUN/WAIT_GO 门禁拒绝 0x12（SIT_CFG_ACK_BUSY = 5），不重传
};

enum TxState
{
	TX_IDLE = 0,
	TX_SENDING,			// 停等发片中
	TX_WAIT_COMMIT,		// 全部片已发完，等整包回执
	TX_DONE,
	TX_FAILED
};

/* ------------------------------------------------------------------
 * 动作出口：调用方注入（U10 接 socket，U9 用 mock）
 * ------------------------------------------------------------------ */
struct ITxSink
{
	virtual ~ITxSink() {}

	/* 发出一片。**契约（U10 必须照此消费）**：
	   1) payload 指向**完整分片**，布局 = sit_frag_header_t(16 B，**大端字段**，
	      见 proto_def.h 的 SIT_PROTO_BIG_ENDIAN) + 本片载荷；len = 16 + 载荷长。
	      头由传输层生成（fragOff/fragCrc/totalLen 是唯一真相），上层**不得**再拼一次；
	   2) 指针在回调返回后即失效（内部复用缓冲），要保留必须自行拷贝；
	   3) fragIdx 参数只作路由提示，**权威值在头里的 frag_idx**（两者应相等，
	      U10 可断言）。 */
	virtual void onSendFragment(uint8_t cpuId, uint16_t fragIdx,
								const uint8_t *payload, size_t len) = 0;

	/* 可选日志，给 U18 的五元组用；默认空实现即可。
	   category = 稳定 ASCII 类别（如 "tx.ack_ok"）；code = 数值码；detail = 附加值。 */
	virtual void onLog(const char *category, uint32_t code, uint32_t detail)
	{
		(void)category;
		(void)code;
		(void)detail;
	}
};

/* ------------------------------------------------------------------
 * 传输器（单 CPU 一实例）
 * ------------------------------------------------------------------ */
class ConfigTransmitter
{
public:
	ConfigTransmitter();

	void setSink(ITxSink *sink);
	void setCpuId(uint8_t cpuId);

	/* 启动一次下发。blob 为完整配置字节流（U6 的 CompiledConfig.blob）。
	   返回 false 表示入参非法（空 blob、fragCnt==0 或 > SIT_FRAG_MAX_CNT）。 */
	bool start(const std::vector<uint8_t> &blob, uint32_t seq, uint32_t nowMs);

	/* 时间推进（由调用方驱动，U9 自测里手动 tick） */
	void tick(uint32_t nowMs);

	/* 事件注入（对端行为）——语义见实现文件的事件表。
	   nowMs = 事件到达时刻，作为触发的重发/推进的超时基准（**无默认值**：
	   强制调用方显式传，避免再出现"以最近一次发送时刻当事件时刻"的隐式基准）。
	   nowMs 早于 m_lastSendMs（回绕或乱序）时用无符号差判断，不许裸 <。 */
	void onFragAck(uint16_t fragIdx, uint32_t nowMs);
	void onNak(uint16_t fragIdx, bool isCommitStage, uint32_t nowMs);
	void onCommitResult(bool ok, uint32_t nvmCode, bool isCrcError, uint32_t nowMs);
	void onBusy(uint16_t fragIdx, uint32_t nowMs);

	/* 观测 */
	TxState state() const;
	TxFailReason failReason() const;
	uint32_t seq() const;
	uint16_t currentFragIdx() const;
	uint16_t fragCount() const;					// 本次下发的总片数（0 = 未启动）；进度显示 i/N 的 N
	uint32_t sentCountOfCurrentFrag() const;	// 当前片已发次数；停等路径上限 3（首发 1 + 重发 2），
												// 整包回执超时重发末片时可能超过 3（口径 a：不另设计数器）
	uint32_t roundCount() const;				// 整包重来轮数（1..2）
	void reset();

	/* A-5：超时改可配（默认值与历史常量逐字一致：200 / 2000 ms，见 RunParams）。
	   传 0 表示"这一项不动" —— 避免调用方只想改一个值时把另一个清成 0。
	   值域由调用方（rpClamp）保证，本层不再判，保持纯逻辑层不掺策略。 */
	void setTimeouts(uint32_t fragTimeoutMs, uint32_t commitTimeoutMs);
	uint32_t fragTimeoutMs() const;
	uint32_t commitTimeoutMs() const;

private:
	/* 计数量（不是可配参数，改了要动协议口径） */
	enum
	{
		TX_MAX_SEND_PER_FRAG = 3,	// 总发送次数 = 3（首发 1 + 重发 2）
		TX_MAX_ROUNDS = 2			// 整包重来总轮数上限（首发 + 1 次重来）
	};

	/* 无符号差值判超时：nowMs 回绕（0xFFFFFFF0 -> 0x10）时仍正确 */
	static bool timeoutReached(uint32_t nowMs, uint32_t sinceMs, uint32_t timeoutMs)
	{
		return (uint32_t)(nowMs - sinceMs) >= timeoutMs;
	}

	void sendCurrentFragment(uint32_t nowMs);
	void enterFailed(TxFailReason reason);
	void restartFromZero(uint32_t nowMs);	// 整包 CRC 错：从第 0 片重来
	uint16_t lastFragIdx() const;
	void log(const char *category, uint32_t code, uint32_t detail);

	ITxSink *m_sink;
	uint8_t m_cpuId;

	/* 分片上下文 */
	std::vector<uint8_t> m_blob;
	uint32_t m_seq;
	uint16_t m_fragCnt;
	uint16_t m_fragIdx;
	uint32_t m_sentCount;		// 当前片已发次数；停等路径上限 3，整包超时重发末片时可能超过 3（口径 a）
	uint32_t m_roundCount;		// 整包重来轮数（1..2）
	bool m_commitResent;		// 整包回执超时后是否已重发过末片

	TxState m_state;
	TxFailReason m_failReason;

	uint32_t m_lastSendMs;		// 当前片最近一次发送时刻（停等计时基准）
	uint32_t m_waitCommitMs;	// 进入 WAIT_COMMIT 的时刻

	uint32_t m_fragTimeoutMs;	// 单片停等超时（A-5 可配，默认 200）
	uint32_t m_commitTimeoutMs;	// 整包回执超时（A-5 可配，默认 2000）

	/* 发送缓冲（header + 载荷），回调返回后即视为失效 */
	std::vector<uint8_t> m_sendBuf;
};
