#ifndef TS_FAULTS_H
#define TS_FAULTS_H

/*
 * TsFaults.h —— 故障注入开关（TS16，纯 C++，无 Qt）
 *
 * 设计约束（00 §7 TS16）：
 *   · 全部字段是原子量：UI 线程写、实例线程读，周期路径只做 load；
 *   · 关闭时所有字段回到"正常值"，正常路径不得因开关存在而改变时序；
 *   · 开关不持久化：进程重启即回到默认值。
 *
 * 语义（TS16 拍板，见 TS16-故障注入开关.md）：
 *   dropRate        0~100，**只丢 TxFrame（数据帧）**，每帧独立随机；
 *   stopTxAfterSec  0=关；>0 时从"本开关由 0 改为 N"起计时，到点停发数据帧（状态帧照发）；
 *   corruptCfg      0=关 / 1=CRC / 2=版本 / 3=长度，在 commit 校验前破坏内存 blob；
 *   bpLimit         0~16，运行中立即重登记程序点（不动 boot/config seq）；
 *   missPp          位掩码（bit=ppId）：命中回调直接跳过，模拟该点漏命中；
 *   nvmHalfWrite    true 时每次 commit 只写一半即返回 ErrIo（active 不动）；
 *   noAck           0=关；-1=所有 CfgAck 都不回；1..16=只丢第 N 片的 ack **一次**（丢后自动归 0）；
 *   wrongSeq        true 时 CfgAck 的 seq = 正确值 + 1；
 *   ackDelayMs      0=不延迟；>0 时所有 CfgAck 延迟 N ms 发送（允许乱序）。
 */

#include <atomic>
#include <stdint.h>

namespace ts
{

enum
{
	kFaultBpLimitDefault = 5,		/* TS19 §2.13.3：实机 5 通道（原 8 → 5） */
	kFaultBpLimitMax = 16,
	kFaultNoAckAll = -1
};

enum FaultCorruptMode
{
	FaultCorruptOff = 0,
	FaultCorruptCrc = 1,
	FaultCorruptVer = 2,
	FaultCorruptLen = 3
};

struct FaultSwitches
{
	std::atomic<int>      dropRate;
	std::atomic<int>      stopTxAfterSec;
	std::atomic<int>      corruptCfg;		/* FaultCorruptMode */
	std::atomic<int>      bpLimit;			/* 0..16 */
	std::atomic<uint32_t> missPp;			/* bit = ppId */
	std::atomic<bool>     nvmHalfWrite;
	std::atomic<int>      noAck;			/* 0 / -1 / 1..16 */
	std::atomic<bool>     wrongSeq;
	std::atomic<int>      ackDelayMs;

	FaultSwitches();

	/* 回到默认值；bp 默认 5（与 TsInstance 的实机 5 通道口径一致，TS19 §2.13.3） */
	void reset(int bpLimitDefault = kFaultBpLimitDefault);

	/* 整组写（UI 的"应用"用）；逐字段 store，读方可能看到中间态，可接受 */
	void apply(int dropRatePct, int stopTxSec, int corruptMode, int bpLimitVal,
			   uint32_t missMask, bool halfWrite, int noAckMode, bool wrongSeqOn,
			   int ackDelay);

	static int clampBpLimit(int v);
};

} /* namespace ts */

#endif /* TS_FAULTS_H */
