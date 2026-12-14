#ifndef TS_DISCRETE_H
#define TS_DISCRETE_H

/*
 * TsDiscrete.h —— 虚拟离散量输入（DI）的位定义、GSE 总门与动作判定（TS15，纯 C++，无 Qt）
 *
 * 映射唯一出处：SITTool/CardControlUI/DiscreteMap.h（本文件直接 include，不复制通道号）
 *   设备：FCC1=0 / FCC2=1 / FCC3=2 / BFCC=3（DISC_DEV_COUNT）
 *   信号：GSE=0 / DIF_RESET=1 / DIF_ATT=2 / DIF_FAIL_RESET=3 / DIF_FLASH_WR_EN=4
 *   通道号：DISC_CH(dev, sig) = dev * 8 + sig（每设备占 8 位，只用前 5 位）
 *
 * 三条仿真约定（TS15 拍板，见 TS15-停止复位运行与虚拟DI.md）：
 *   1) **高电平 = 有效**：对齐 DiscreteMap.h 的 DISC_ACTIVE_HIGH_DEFAULT=1 与上位机
 *      DiscreteOutputManager::setChannel(ch, true)。地开信号的实机极性仍待飞控方，仿真只跟 true 走。
 *   2) **GSE 是离散量侧总门**：GSE 低时其余 4 路一律忽略（电平仍记录，面板可显示"被屏蔽"）；
 *      它**不拦** 0x01/0x09 等以太网命令（0x09 另有 FLASH_WR_EN 门禁）。
 *   3) **RESET / ATT / FAIL_RESET 上升沿触发一次**（按住不重复复位，否则周期永远跑不起来）；
 *      GSE / FLASH_WR_EN 按电平，写使能有效值 = GSE && FLASH_WR_EN。
 *
 * GSE 低期间按下的开关**不补发**：GSE 恢复时若开关仍闭合，不产生动作（需重新拨一次）。
 * 这是"忽略"的字面实现，避免操作员在 GSE 低时误碰开关、恢复瞬间突然复位。
 *
 * 初始电平（拍板）：GSE=高、FLASH_WR_EN=高、RESET/ATT/FAIL_RESET=低。
 *   写使能初始为高的原因：无板卡时上位机 setChannel 失败只告警不阻断，
 *   若默认低，"一键固化"会全失败，破坏 TS14 已有的走查路径。
 */

#include <stddef.h>
#include <stdint.h>

#include "../../SITTool/CardControlUI/DiscreteMap.h"

namespace ts
{

enum
{
	kDiDeviceCount = DISC_DEV_COUNT,
	kDiSignalCount = SIG_COUNT,
	kDiBitMask = (1u << SIG_COUNT) - 1u
};

/* 由一次电平变化产生的动作。一次 setLevel 最多一个；setMask 可能多个 */
enum DiAction
{
	DiActionNone = 0,
	DiActionReset = 1,				/* 同 0x03：cycle=0、变量回初值、GO 保持 */
	DiActionStop = 2,				/* 同 0x02：停控制律（GO 撤，见 TS15 口径 Q4） */
	DiActionFailReset = 3,			/* 清 FAULT（运行期故障源在 TS16） */
	DiActionFlashWrEnChanged = 4	/* 写使能有效值变化，见 DiEvent::effective */
};

struct DiEvent
{
	uint8_t device;
	uint8_t signal;
	uint8_t action;
	bool    masked;		/* true = 被 GSE 屏蔽，未产生动作（仅用于日志/面板） */
	bool    effective;	/* 变化后的有效电平（GSE/写使能关心） */

	DiEvent();
};

/*
 * 4 台设备的 DI 电平与边沿判定。
 *
 * 只在**一个线程**里用（TS15b 起由 UI 主线程持有：面板是唯一输入源，
 * 判定完把动作投递给各实例线程）。本类不加锁，也不要跨线程共用。
 */
class DiscreteBank
{
public:
	DiscreteBank();

	/* 回到初始电平：GSE=高、WR_EN=高、其余低。不产生事件；
	   调用方要自己把 writeEnabled() 同步给实例（初始都是 true）。 */
	void reset();

	bool valid(uint8_t device, uint8_t signal) const;

	/* 写一路电平。返回 true = 电平确实变了；false = 未变（非法入参也返回 false）。
	   ev 非空时写本次事件：无动作时 action=None，可能带 masked=true。
	   电平未变时**不写** ev，调用方不必先清。 */
	bool setLevel(uint8_t device, uint8_t signal, bool level, DiEvent *ev = NULL);

	/* 整设备写 5 位（bit = 信号索引）。按 GSE → RESET → ATT → FAIL_RESET → WR_EN
	   的顺序处理：GSE 先落定，再判其余 4 路，所以"同一批里 GSE 由低变高 + RESET 由低变高"
	   会先放行再复位。事件按发生顺序追加。返回 true = 至少一位变了。 */
	bool setMask(uint8_t device, uint8_t mask, DiEvent *events = NULL, size_t maxEvents = 0);

	bool level(uint8_t device, uint8_t signal) const;
	bool effective(uint8_t device, uint8_t signal) const;	/* GSE 门之后的有效电平 */
	bool gse(uint8_t device) const;
	bool writeEnabled(uint8_t device) const;				/* = GSE && FLASH_WR_EN */
	uint8_t mask(uint8_t device) const;

	/* 面板/日志用（纯 ASCII：目标机应答文本不得含中文） */
	static const char *deviceName(uint8_t device);	/* "FCC1" … "BFCC" */
	static const char *signalName(uint8_t signal);	/* "GSE" … "DIF_FLASH_WR_EN" */
	static const char *actionName(uint8_t action);	/* "none"/"reset"/"stop"/… */
	static int channel(uint8_t device, uint8_t signal);	/* DISC_CH，非法入参返回 -1 */

private:
	static uint8_t actionForSignal(uint8_t signal);

private:
	uint8_t m_bits[kDiDeviceCount];
};

} /* namespace ts */

#endif /* TS_DISCRETE_H */
