#pragma once

/*
	ArtDaqOut —— IDaqOut 的 Art_DAQ 实现（S08）

	为什么需要这个文件：
	  `DiscreteOutputManager`（U15）通过 `IDaqOut` 抽象做板卡输出，但**全工程既没有实现类、
	  也没有任何地方 new 过管理器** —— 于是 `SynchroDebugManagerUI::mp_discreteOut` 恒为 nullptr，
	  "停止/复位改离散量"实际一直是空转（`applyDiscreteToSelected` 每台都 continue）。
	  S08 把这两块一起补上，否则 readback 校验也无从谈起。

	任务模型：
	  · 每台 FCC 一个 DO 端口（Dev1/port4~7，8 位全用），一个常驻软件定时 DO Task；
	  · 读回另建一个 DI Task（同端口）—— DO Task 读不回自己的输出；
	  · 若接线/卡型不允许同端口同时做 DI 与 DO，readPort 返回负值，
	    上层 `readback()` 返回 -1，记"读回不可用"，**不会误报"读回不一致"**。

	返回值口径（与 IDaqOut 注释一致，也和 NI/ArtDAQ 惯例对齐）：
	  **成功返回 0；失败返回负的错误码**。ArtDAQ 的正值是 warning，不能当失败。

	本文件不写日志：错误码交给调用方，避免适配层和界面层各打一遍。
*/

#include "DiscreteOutputManager.h"

class ArtDaqOut : public IDaqOut
{
public:
	ArtDaqOut();
	~ArtDaqOut() override;

	int openPort(int portNum) override;
	int writePort(int portNum, uint8_t data) override;
	int readPort(int portNum, uint8_t &data) override;
	void closePort(int portNum) override;

private:
	static const int kFirstPort = 4;	// Dev1/port4 ~ Dev1/port7
	static const int kPortCount = 4;

	int indexOf(int portNum) const;		// 非法端口返回 -1

	/* TaskHandle 在 Art_DAQ.h 里就是 void*；这里不引那个头，
	   免得它的几千行宏污染所有包含本文件的地方 */
	void *m_doTask[kPortCount];
	void *m_diTask[kPortCount];
	bool  m_doOpen[kPortCount];
	bool  m_diFailed[kPortCount];		// 建 DI 失败过就不再每拍重试（会刷爆日志）
};
