#pragma once

/*
	多 CPU 配置扇出（DcCpuFanout）

	背景（00 台账第 5 步 / D-05）：
	  调试配置逐 CPU 存盘，一台一台填太慢。需要「把当前这台的配置应用到同组其他 CPU」。
	  但**不做合并视图、不做任意多选**：CPU1 与 CPU2 跑的是控制律的不同部分，
	  跨 CPU 序号复制必然出错。所以目标只能是"同 CPU 序号的那几台"。

	CPU 号编排（configs/Multicast_Configs.xml 实测，id 0~7）：

	  | id | FCCName | DataType | 完整名    |
	  |----|---------|----------|-----------|
	  | 0  | FCC1    | CPU1     | FCC1CPU1  |
	  | 1  | FCC1    | CPU2     | FCC1CPU2  |
	  | 2  | FCC2    | CPU1     | FCC2CPU1  |
	  | 3  | FCC2    | CPU2     | FCC2CPU2  |
	  | 4  | FCC3    | CPU1     | FCC3CPU1  |
	  | 5  | FCC3    | CPU2     | FCC3CPU2  |
	  | 6  | BFCC    | CPU1     | BFCCCPU1  |  <- 6/7 为 BFCC 预留，调试配置暂不放开
	  | 7  | BFCC    | CPU2     | BFCCCPU2  |

	于是 "CPU1 组" = {0, 2, 4}、"CPU2 组" = {1, 3, 5}。
	分组**从完整名解析**，不写死 id 列表：BFCC 后期放开时不需要改代码。

	三条口径：

	1) **不复制 points[]**。points 由各台自己的三类条目 + 心跳推导（DcPointDerive），
	   复制过去等于把别的机器的执行位置带过来。扇出只复制条目与 GO 参数。
	2) **samples[].cpuId 必须改写成目标 CPU**。这个字段决定回传数据回填到哪台，
	   原样复制会让目标机把数据填到源 CPU 的槽位上（U22 里"锁死 cpuId"要防的就是这个）。
	3) **差异比较不看 slot 与 cpuId**。slot 是编译期逐台独立分配的，
	   cpuId 本来就应该不同；把它们算进差异会导致"永远显示有差异"。
*/

#include <string>
#include <vector>

#include "DebugConfig.h"

/* 两台配置的条目差异统计。
   比较口径：按行序逐条对齐（第 i 行 vs 第 i 行），超出的部分算"仅某一侧有"。
   不比较 slot / samples[].cpuId（见文件头第 3 条）。 */
struct DcConfigDiff
{
	int sampleOnlySrc = 0;
	int sampleOnlyDst = 0;
	int sampleChanged = 0;
	int writeOnlySrc = 0;
	int writeOnlyDst = 0;
	int writeChanged = 0;
	int waveOnlySrc = 0;
	int waveOnlyDst = 0;
	int waveChanged = 0;
	bool goDiffers = false;			// goMode 或 autoGoCycle 不同

	bool hasDifference() const;
	/* 汇总差异条数：三类条目的差异 + GO 参数算 1。0 表示完全一致。 */
	int totalDifference() const;
	/* 一行中文摘要（供对话框/状态栏直接显示），如
	   "采集 3 条不同、写回 1 条仅本台有"。无差异返回空串。 */
	std::string summaryText() const;
};

/* 比较两台配置的条目与 GO 参数（不含 points）。纯函数。 */
DcConfigDiff dcDiffConfig(const DebugConfig &src, const DebugConfig &dst);

/* 把 src 的条目与 GO 参数扇出到 dst（dstCpuId 用于改写 samples[].cpuId）。
   **dst.points 保持原值不动**，由调用方随后用 DcPointDerive 重推。 */
void dcFanoutConfig(const DebugConfig &src, int dstCpuId, DebugConfig &dst);

/* 从 "FCC1CPU1" / "BFCCCPU2" 这种完整名里取 CPU 序号（末尾 CPU 之后的数字）。
   解析失败（没有 CPU 字样 / 后面不是数字）返回 -1。 */
int dcCpuIndexFromName(const std::string &fullName);
