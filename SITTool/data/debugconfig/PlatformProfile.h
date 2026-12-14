#pragma once

/*
	平台参数配置文件（PlatformProfile，工程配置）

	对应 03 号文 2.5：把"待飞控方给"的三类信息（断点注册方式 / 程序点地址表 /
	控制周期与时间预算）变成"可回填的占位"，并给出两条启动门禁。

	设计约定：
	1) 本文件**不依赖 Qt**，只用 <stdint.h>/<string>/<vector>，
	   便于用 g++ 独立编译与单元测试；界面侧只做显示（U16/U17）。
	2) 工程配置回答"这套设备与这套飞控怎么接"，运行配置（DebugConfig /
	   NvmConfigBlock）回答"这次试验观测什么"。两者**不合并**（03 号文 2.5.1）。
	3) 所有"拟定值"必须有显式标记：`Timing/@provisional`、`Points/Point/@addrSource`
	   三态。缺省一律按**最不信任**处理（provisional=true、addrSource=UNKNOWN），
	   这是两条门禁能拦住"拟定值被当成真值用"的前提（03 号文 2.5.4）。
	4) 未知元素 / 未知属性一律忽略（向前兼容），与 U7 的 MiniXml 策略一致。
	5) 本层只做"读 + 判"，不做任何修正：值非法就报错，绝不悄悄改成默认值。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "DebugConfig.h"
#include "DebugConfigValidator.h"

/* ------------------------------------------------------------------
 * 枚举：地址来源三态 + 运行模式
 * ------------------------------------------------------------------ */

/* 地址来源可信度（03 号文 2.5.4：把"给了地址"与"核对过地址"分开）。
   0 必须是 UNKNOWN：缺省即"未确认"，从严。 */
enum DcAddrSource
{
	DC_ADDR_SRC_UNKNOWN = 0,		// 未声明 / 声明非法（缺省值）
	DC_ADDR_SRC_PLACEHOLDER = 1,	// XML "placeholder"：占位地址，绝不可用于实机登记断点
	DC_ADDR_SRC_FROM_VENDOR = 2,	// XML "from-vendor"：飞控方已给，尚未现场核对
	DC_ADDR_SRC_VERIFIED = 3		// XML "verified"：已现场核对（含指令长度 / PC 语义）
};

/* 运行模式：门禁入参。默认按实机（从严）处理。 */
enum DcRunMode
{
	DC_RUN_OFFLINE = 0,		// PC 桩 / 脱机：不设断点，地址门禁与时间预算不适用
	DC_RUN_ON_TARGET = 1	// 实机：两条门禁全部生效
};

/* ------------------------------------------------------------------
 * 配置内容
 * ------------------------------------------------------------------ */

/* 程序点（Points/Point） */
struct ProfilePoint
{
	uint8_t ppId = 0;
	bool enable = false;							// 缺省 false（从严）
	uint32_t addr = 0;								// 0 = 未确认
	DcAddrSource addrSource = DC_ADDR_SRC_UNKNOWN;	// 缺省 UNKNOWN（从严）
	uint8_t prio = 0;
	std::string role;			// inject / write / sample / observe
	std::string insnKind;		// nop_anchor / business_insn
	std::string desc;
};

/* 时间预算（Timing）：只拟"比例关系 + 单一基准"，绝对值不可信 */
struct ProfileTiming
{
	uint32_t cycleUs = 0;		// 控制周期（基准）
	bool provisional = true;	// 缺省 true：未声明即视为拟定
	double hookRatio = 0.0;		// HookBudget/@ratioOfCycle
	double preRatio = 0.0;		// PreSegment/@ratioOfCycle
	double postRatio = 0.0;		// PostSegment/@ratioOfCycle
	uint32_t bootBudgetUs = 0;	// BootBudgetUs/@value，0 = 未测定
	bool bootProvisional = true;
};

/* 断点异常注册方式（能力，不是参数） */
struct ProfileHookInstall
{
	std::string mode;			// os_api / vector_patch / trampoline / unresolved
};

/* 断点恢复策略 */
struct ProfileResume
{
	std::string mode;			// nop_skip / single_step_rearm / os_managed / unresolved
	bool provisional = false;
};

/* 波形编码 */
struct ProfileWaveEnc
{
	std::string mode;			// fixed_q / soft_float / offline_table
	std::string qFormat;		// 如 Q16.16
	bool provisional = false;
};

/* GO 门控 */
struct ProfileGo
{
	std::string mode;			// auto / manual
	uint32_t autoGoCycle = 0;	// 0 = 立即放行
	bool provisional = false;
};

/* 周期心跳点 */
struct ProfileHeartbeat
{
	std::string mode;			// auto（按已登记点取最小/最大）/ manual
	int entryPpId = -1;			// -1 = 未给出
	int exitPpId = -1;
};

/* 硬件断点数量 */
struct ProfileBreakpoint
{
	uint32_t limit = 0;			// 0 = 未测定
	bool provisional = false;
};

/* 整份平台配置 */
struct PlatformProfile
{
	/* loaded=false 表示文件缺失 / 解析失败：门禁一律按"全部未确认"处理。
	   注意：即使 loaded=false，下面已解析成功的字段**仍然保留**，
	   便于界面显示"解析到一半"的信息（见 PlatformProfile.cpp 规则 12）。 */
	bool loaded = false;
	std::string sourceNote;			// 失败原因的可读说明（parseXml 错误带行号）

	int schemaVersion = 0;
	std::string status;				// draft 等，仅供参考显示

	ProfileTiming timing;
	ProfileHookInstall hookInstall;
	ProfileResume resume;
	ProfileWaveEnc waveEncoding;
	ProfileGo go;
	ProfileHeartbeat heartbeat;
	ProfileBreakpoint breakpoint;

	std::vector<ProfilePoint> points;
	uint16_t declaredPointCount = 0;	// Points/@count（0 = 未声明）
	bool pointsProvisional = false;		// Points/@provisional

	/* 非阻断提示（解析期记录，门禁时并入 DcGateResult.warnings） */
	std::vector<DcError> warnings;
};

/* ------------------------------------------------------------------
 * 读
 * ------------------------------------------------------------------ */

/* 解析平台配置文本。
   返回 out.loaded（= errors 为空且结构齐全）。
   ├─ 语法错 / 根标签错 / 版本不符 / 缺必需字段 → errors 非空，loaded=false
   └─ 可选元素（Breakpoint/Go/WaveEncoding/HookInstall/ResumeStrategy/CycleHeartbeat）
      缺失属常态（"待飞控方给"），不报错，用默认值。
   注意：errors 非空时 out 里已解析成功的字段仍保留（不做零值回滚）。 */
bool parsePlatformProfile(const std::string &xmlText, PlatformProfile &out,
						  std::vector<DcError> &errors);

/* 按 ppId 查程序点；找不到返回 NULL。提供 const / 非 const 两个版本。 */
ProfilePoint *findProfilePoint(PlatformProfile &p, uint8_t ppId);
const ProfilePoint *findProfilePoint(const PlatformProfile &p, uint8_t ppId);

/* ------------------------------------------------------------------
 * 比例 -> 微秒换算（03 号文 2.5.3：绝对微秒数不可信，一律由 cycleUs 乘比例得出）
 * cycleUs=0（未测定）时三者都返回 0，不做除法、不崩。
 * ------------------------------------------------------------------ */

uint32_t profileHookBudgetUs(const PlatformProfile &p);	// cycleUs * hookRatio
uint32_t profilePreSegmentUs(const PlatformProfile &p);	// cycleUs * preRatio
uint32_t profilePostSegmentUs(const PlatformProfile &p);// cycleUs * postRatio

/* addrSource 的稳定 ASCII 名（日志 / 测试用，**不要翻译**）：
   UNKNOWN / placeholder / from-vendor / verified */
const char *dcAddrSourceName(DcAddrSource s);

/* addrSource 的中文显示文本（界面用，走 fromLocal8Bit 显示） */
const char *dcAddrSourceText(DcAddrSource s);

/* ------------------------------------------------------------------
 * 程序点地址可用性（**两个界面的标红判据，唯一口径**）
 *
 * 为什么抽出来：调试配置页的"选择程序点"对话框与 Ribbon 的"编辑程序点表"
 * 曾经各写一套判据，结果一个标红一个不标红，用户看到两个界面说法不一致。
 * 现在两边都调这两个函数，改口径只改一处。
 * ------------------------------------------------------------------ */

/* 地址能否用于实机：addr != 0 且 addrSource == verified。
   注意这是"能不能用"的判断，**不是"地址对不对"**——工具无法验证地址真伪，
   只信 addrSource 这个人工标记。 */
bool dcPointAddrUsable(const ProfilePoint &p);

/* 不可用时的中文原因；可用时返回空串。两个原因可能同时成立，用"；"连接。
   返回的是窄字符串字面量（GBK），界面用 QString::fromLocal8Bit。 */
std::string dcPointAddrIssue(const ProfilePoint &p);

/* ------------------------------------------------------------------
 * 两条启动门禁（03 号文 2.5.4）
 * ------------------------------------------------------------------ */

/* 门禁结果。
   errors 为**阻断项**，warnings 为**提示项**；
   地址门禁只看"本次运行配置里 enable==true 的程序点"——
   profile 里未启用的点参与记录但不阻断。

   ---- 下游（U16/U17/日志）必须知道的 5 条约定，不要靠猜 ----
   1) errors 只装"地址门禁阻断项"：errors 非空 **当且仅当** addrGateBlocked == true
      （含 loaded==false 的分支：那里会补一条 DC_E_PROFILE_PARSE，同样伴随 blocked=true）。
      所以判"能不能编配置"只看 canBuildConfig()，不要单独判 errors 或 flag 之一。
   2) DC_E_ADDR_GATE_UNVERIFIED 的 field **恒为 "addrSource"**（地址来源没确认）；
      DC_E_ADDR_GATE_ZERO_ADDR 的 field **恒为 "addr"**（来源声称已验证，但地址是 0，
      自相矛盾）。两者的现场处置动作不同，界面/日志要按 field 区分。
   3) unverifiedPpIds 同时收纳上述**两类**点（"未确认" 与 "已确认但地址为 0"）——
      对下游来说都等于"地址不可用"，不要再按错误码二次拆分。
   4) notInProfilePpIds 收纳"未登记"与"登记了但平台侧 enable=false"两类，同码
      DC_E_PP_NOT_IN_PROFILE，理由同上：对运行配置来说都是"不能用"。
   5) warnings 里的 DC_E_TIMING_PROVISIONAL / DC_E_PP_ADDR_MISMATCH /
      DC_E_GATE_SKIPPED_OFFLINE / DC_E_PROFILE_BAD_VALUE(field="Timing/@cycleUs")
      **全部不阻断**，只做顶部提示条与日志留痕；不得据此拒绝生成配置。
   另：struct 本身不存 cycleUs，摘要文本也不带具体周期值（要显示请用
   profileHookBudgetUs() 等换算函数或在 U16/U17 自行拼装）。 */
struct DcGateResult
{
	bool addrGateBlocked = false;			// 地址门禁是否阻断
	bool timingProvisional = false;			// 时序是否为拟定值（提示，不阻断）
	std::vector<DcError> errors;			// 阻断项
	std::vector<DcError> warnings;			// 提示项
	std::vector<uint8_t> unverifiedPpIds;	// 未确认的已启用点（有序、去重）
	std::vector<uint8_t> notInProfilePpIds;	// 未登记 / 未启用的已启用点（有序、去重）

	/* 能否生成运行配置：地址门禁通过且无阻断项 */
	bool canBuildConfig() const { return !addrGateBlocked && errors.empty(); }
};

/* 评估两条门禁。
   mode 默认 DC_RUN_ON_TARGET（从严）：脱机模式下地址门禁与时间预算不适用，
   只记一条"已跳过"提示。函数**不修改入参**，多次调用结果一致。 */
DcGateResult evaluatePlatformGates(const PlatformProfile &profile,
								   const DebugConfig &cfg,
								   DcRunMode mode = DC_RUN_ON_TARGET);

/* 一行中文摘要，供 U16/U17 直接显示在顶部提示条 */
std::string dcGateSummaryText(const DcGateResult &g);
