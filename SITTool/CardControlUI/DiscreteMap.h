#pragma once

/*
	离散量通道映射常量（U15）

	对应 03 §3.3.2：四台设备 × 五路信号 = 20 路
	通道号 = 设备序号 × 8 + 信号索引

	端口映射（PCI2374，已核实）：
	  FCC1 → Dev1/port4（P4.0~P4.4，通道 0~4）
	  FCC2 → Dev1/port5（P5.0~P5.4，通道 8~12）
	  FCC3 → Dev1/port6（P6.0~P6.4，通道 16~20）
	  BFCC → Dev1/port7（P7.0~P7.4，通道 24~28）
*/

/* 设备序号 */
#define DISC_FCC1   0
#define DISC_FCC2   1
#define DISC_FCC3   2
#define DISC_BFCC   3
#define DISC_DEV_COUNT  4

/* 信号索引（每台固定顺序） */
#define SIG_GSE             0   /* 地面支持使能 */
#define SIG_RESET           1   /* 复位 (DIF_RESET) */
#define SIG_ATT             2   /* 停止/中断 (DIF_ATT) */
#define SIG_FAIL_RESET      3   /* 故障复位 (DIF_FAIL_RESET) */
#define SIG_FLASH_WR_EN     4   /* 固化写使能 (DIF_FLASH_WR_EN) */
#define SIG_COUNT           5

/* 通道号 = 设备序号 × 8 + 信号索引 */
#define DISC_CH(fcc, sig)   ((fcc) * 8 + (sig))

/* 活跃通道数（4 × 5 = 20） */
#define DISC_TOTAL_CHANNELS (DISC_DEV_COUNT * SIG_COUNT)

/* 通道号最大值（BFCC 的 FLASH_WR_EN = 3*8+4 = 28） */
#define DISC_MAX_CH         (DISC_DEV_COUNT * 8 - 1)   /* = 31，含未用位 */

/* 每台的 DAQ 端口号（Dev1/portN） */
#define DISC_DAQ_PORT(fcc)  ((fcc) + 4)   /* FCC1→port4, …, BFCC→port7 */

/* 有效电平（04 号文默认：高有效；配置可切） */
#define DISC_ACTIVE_HIGH_DEFAULT  1
