#pragma once

/*
	Config 下发传输适配器（ITxSink 实现 + CfgAck 解析）

	对应 04 号文 U10b / 03 §3.2.2-3.2.3（停等重传）、§4.3.3（回执帧）。

	设计约定：
	1) **无 Qt、无 Q_OBJECT**：只用 <stdint.h>/<stddef.h>/<vector>/<functional>。
	   可 g++ 独立编译与单元测试。
	2) ITxSink::onSendFragment 收到的是"完整分片"（16 B FragHeader + 载荷），
	   本类通过 RawSendFn 回调交给 MulticastThreadWork 包 0x33AA 命令帧并发送。
	3) CfgAck 解析：12 B 大端手工逐字节读，**禁止 memcpy 结构体**（U09 教训）。
	4) 事件映射（CfgAck → ConfigTransmitter）：
	     fragIdx != 0xFFFF  → 分片级：result=OK→onFragAck；其他→onNak(idx,false)
	     fragIdx == 0xFFFF  → 整包级：OK→onCommitResult(true)
	                              CRC→onCommitResult(false,*,true)（从 0 重来）
	                              其他→onCommitResult(false,code,false)
	5) 单 CPU 一实例（与 ConfigTransmitter 一致）。
	6) 发送回调签名不含 Qt 类型，MulticastThreadWork 侧用静态函数桥接。
*/

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "ConfigTransmitter.h"

class ConfigTxAdapter
{
public:
	ConfigTxAdapter();

	/* 发送回调：参数为**完整分片**（16 B FragHeader + 载荷），
	   回调内自行拷贝（指针在回调返回后失效）。 */
	typedef void (*RawSendFn)(void *ctx, uint8_t cpuId, uint16_t fragIdx,
	                           const uint8_t *data, size_t len);
	void setSender(RawSendFn fn, void *ctx);

	void setCpuId(uint8_t cpuId);

	/* A-5：超时转发给 ConfigTransmitter（默认 200 / 2000 ms）。
	   传 0 表示"这一项不动"。调用点在 MulticastThreadWork::initTxAdapter。 */
	void setTimeouts(uint32_t fragTimeoutMs, uint32_t commitTimeoutMs);

	/* 启动一次配置下发。blob = U6 的 CompiledConfig.blob。 */
	bool start(const std::vector<uint8_t> &blob, uint32_t seq, uint32_t nowMs);

	/* 时间推进（由 QTimer 驱动，50 ms 周期） */
	void tick(uint32_t nowMs);

	/* CfgAck 入口：payload = 0x44AA 帧 cmdType=0x13 的负载（≥12 B 大端） */
	void onCfgAck(const uint8_t *payload, size_t len, uint32_t nowMs);

	/* 观测 */
	TxState state() const;
	TxFailReason failReason() const;
	bool isBusy() const;	// TX_SENDING 或 TX_WAIT_COMMIT

	/* S06：下发进度观测（转发 ConfigTransmitter 的同名接口）
	   fragCount() == 0 表示还没 start 过；currentFragIdx() 是 0 基当前片号。 */
	uint16_t fragCount() const;
	uint16_t currentFragIdx() const;

	/* ITxSink 实现 */
	// 注意：不直接继承 ITxSink，用组合（ConfigTransmitter 需要 ITxSink*）。
	// 下面两个方法由内部 SinkInner 调用。
	void handleSendFragment(uint8_t cpuId, uint16_t fragIdx,
	                        const uint8_t *payload, size_t len);
	void handleLog(const char *category, uint32_t code, uint32_t detail);

	/* 大端读写工具（public 供测试） */
	static uint16_t readBE16(const uint8_t *p);
	static uint32_t readBE32(const uint8_t *p);

private:
	/* 内部 ITxSink 适配（持有 this 指针转发） */
	struct SinkInner : public ITxSink
	{
		ConfigTxAdapter *m_self;
		explicit SinkInner(ConfigTxAdapter *s) : m_self(s) {}
		void onSendFragment(uint8_t cpuId, uint16_t fragIdx,
		                    const uint8_t *payload, size_t len) override
		{ m_self->handleSendFragment(cpuId, fragIdx, payload, len); }
		void onLog(const char *category, uint32_t code, uint32_t detail) override
		{ m_self->handleLog(category, code, detail); }
	};

	ConfigTransmitter m_tx;
	SinkInner m_sink;
	RawSendFn m_sendFn;
	void *m_sendCtx;
	uint8_t m_cpuId;
};
