#pragma once

/*
	DiscreteOutputManager —— 离散量输出管理器（U15）

	对应 03 §3.3.2 / 04 号文 U15。

	职责：
	1. 常驻 DAQ Task（4 个端口各一条，Dev1/port4~port7），不再每次点击重建
	2. 通道级置位 setChannel(ch, active) / 掩码级 applyMask(mask)
	3. 读回校验 readback()（03 §3.7 "读回不一致"分支）
	4. 极性抽象 setActiveLevel(highIsActive)（04 号文默认高有效，配置可切）

	纯逻辑层：无 Qt、无 Q_OBJECT。DAQ 操作通过 IDaqOut 注入，便于 mock 测试。

	通道映射见 DiscreteMap.h：
	  通道号 = 设备序号 × 8 + 信号索引
	  FCC1→port4(0~4), FCC2→port5(8~12), FCC3→port6(16~20), BFCC→port7(24~28)
*/

#include <stdint.h>
#include <stddef.h>

/* DAQ 输出抽象（真实实现调 ArtDAQ_XXX，mock 用于测试） */
struct IDaqOut
{
	virtual ~IDaqOut() {}
	/* 创建/启动常驻 Task（按端口），返回 0=成功 */
	virtual int openPort(int portNum) = 0;
	/* 写 8 位端口（data 为 8 路电平，已按极性转换） */
	virtual int writePort(int portNum, uint8_t data) = 0;
	/* 读回 8 位端口 */
	virtual int readPort(int portNum, uint8_t &data) = 0;
	/* 关闭 */
	virtual void closePort(int portNum) = 0;
};

class DiscreteOutputManager
{
public:
	DiscreteOutputManager();

	/* DAQ 注入（真实驱动或 mock） */
	void setDaq(IDaqOut *daq);

	/* 极性：true = 高电平有效（默认），false = 低电平有效 */
	void setActiveLevel(bool highIsActive);
	bool activeLevelHigh() const;

	/* 初始化 4 个常驻 Task（openPort × 4）。返回 0=全部成功 */
	int init();

	/* 释放全部 Task */
	void shutdown();

	/* ---- 通道级操作 ---- */

	/* 置位单通道（ch = 0..19，active = true→有效电平） */
	bool setChannel(int ch, bool active);

	/* 一次写 20 路掩码（bit0=ch0 … bit19=ch19；1=有效） */
	bool applyMask(uint32_t mask);

	/* 读回校验：返回 0=一致；>0=不一致通道号+1；<0=读失败 */
	int readback(uint32_t expectedMask);

	/* 读回当前 20 路掩码（bit=1 表示有效） */
	uint32_t readMask();

	/* S08：**上位机侧认为的**当前 20 路状态（来自 m_currentData，不读硬件）。
	   读回校验以它为期望着 —— 用 readMask() 当期望值就成了"拿实际值校验实际值"，永远通过。 */
	uint32_t currentMask() const;

	/* ---- 观测 ---- */
	bool isInitialized() const;
	int  lastError() const;		// 0=OK, 负=DAQ 错误码

private:
	void maskToPorts(uint32_t mask, uint8_t portData[4]) const;
	uint32_t portsToMask(const uint8_t portData[4]) const;

	IDaqOut *mp_daq;
	bool m_activeHigh;
	bool m_initialized;
	int  m_lastError;
	uint8_t m_currentData[4];	// 每端口当前 8 位（已按极性转换）
};
