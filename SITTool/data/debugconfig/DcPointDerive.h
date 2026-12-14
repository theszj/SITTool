#pragma once

/*
	程序点自动推导（DcPointDerive）

	背景（00 台账 D-01）：
	  程序点原先在调试配置页有一张手工表，6 个字段里 5 个可由其它信息推出，
	  用户认为与「平台表编辑器」重复。改为：**界面不再提供程序点表**，
	  points[] 在编译/保存前由本模块统一推导。

	推导口径（台账第 3 步）：

	  | 字段          | 来源                                                     |
	  |---------------|----------------------------------------------------------|
	  | pp_id         | samples/writes/waves 引用到的 ppId 去重，并上心跳 entry/exit |
	  | addr          | 平台表 <Point id=ppId addr>；未登记则为 0（交给地址门禁）   |
	  | enable        | 恒 true（进了集合即启用）                                  |
	  | prio          | 平台表 <Point prio> 继承                                   |
	  | trigger_cycle | 恒 0（见 DebugConfig.h 的 DC_TRIGGER_CYCLE_DISABLED）      |
	  | duty_mask     | 反推：有 sample -> bit0、write -> bit1、wave -> bit2        |

	三条必须知道的口径：

	1) **输出顺序 = 平台表登记顺序**（未登记的点追加在末尾、按 ppId 升序）。
	   之所以不用 ppId 升序：旧的手工表是按「导入程序点」的 profile 顺序排的，
	   按登记顺序输出才能让「同一份输入」推导出的字节流与旧配置逐字节一致
	   （points[] 段的顺序会进字节流，见 DebugConfigCompiler.h 第 3 条）。

	2) **不读 cfg.points**。推导完全由三类条目 + 心跳决定，输入里带的旧 points
	   一律忽略。这样删掉界面表之后，"界面上残留的旧行"不会再影响结果，
	   DC_E_PP_NOT_ENABLED / DC_E_DUTY_MASK_MISMATCH / DC_E_PP_ID_DUPLICATE
	   三条错误从源头不再可能触发。

	3) **duty_mask 允许为 0**。心跳点若没有被三类表引用，反推得到 0，
	   语义是「回调在该点只推进周期计数，不采不写不注入」。
	   为此 DebugConfigValidator 的 DC_E_DUTY_MASK_INVALID 判据已放宽为
	   「只用低 3 位」（见 00 台账 D-08），0 不再视为非法。

	本文件不依赖 Qt，可用 g++ 独立编译与单元测试。
*/

#include <stdint.h>
#include <string>
#include <vector>

#include "DebugConfig.h"
#include "DebugConfigValidator.h"
#include "PlatformProfile.h"

/* 单个程序点的引用统计 + 推导结果（只读预览面板直接显示这份） */
struct DcPpUsage
{
	uint8_t ppId = 0;
	int sampleCount = 0;			// 引用该点的采集条目数
	int writeCount = 0;				// 引用该点的写回条目数
	int waveCount = 0;				// 引用该点的波形条目数
	bool fromHeartbeat = false;		// 是否被 CycleHeartbeat 的 entry/exit 点到
	bool inProfile = false;			// 平台表里是否登记（false = 地址必然为 0）
	uint32_t addr = 0;				// 平台表地址；未登记为 0
	uint8_t prio = 0;				// 平台表优先级
	uint8_t dutyMask = 0;			// 反推结果（0 = 仅心跳）
	DcAddrSource addrSource = DC_ADDR_SRC_UNKNOWN;	// 地址来源三态（预览里标"未确认"用）
};

/* 统计三类条目 + 心跳点引用到的 ppId。
   顺序：平台表登记顺序在前，未登记的点追加在后（按 ppId 升序）。
   纯函数，不修改入参。 */
std::vector<DcPpUsage> dcCollectPpUsage(const DebugConfig &cfg, const PlatformProfile &profile);

/* 推导 points[]。
   errors 里目前只有一种：引用到的点数超过平台表 <Breakpoint limit>（limit=0 不检查，
   与 slotCapacity=0 同口径）。地址为 0 / 未登记不在这里报错——那是地址门禁的职责。
   返回 errors.empty()。 */
bool dcDerivePoints(const DebugConfig &cfg, const PlatformProfile &profile,
					std::vector<PpItem> &points, std::vector<DcError> &errors);

/* 就地替换 cfg.points（= dcDerivePoints 的写入版）。
   推导失败时 cfg.points 仍是「能算出来的那部分」，errors 非空表示不该继续下发。 */
void dcApplyDerivedPoints(DebugConfig &cfg, const PlatformProfile &profile,
						  std::vector<DcError> &errors);

/* 功能位的中文描述："采集 / 写回 / 注入" 用 + 连接；0 返回 "仅心跳"。
   界面显示用，必须按 fromLocal8Bit 转 QString（本函数返回窄字符串）。 */
std::string dcDutyMaskText(uint8_t dutyMask);
