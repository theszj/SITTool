/*
 * sitdbg_types.h -- sitdbg 内核基础类型 / 初始化参数 / 状态（TS19 19a-1）
 *
 * 规则（TS19 v2.8 2.1）：
 *   - 只依赖 <stdint.h> <stddef.h> 与 shared/proto/proto_def.h；
 *   - 禁用 Qt / STL / malloc / printf / OS API；
 *   - 源码为 UTF-8、不带 BOM；交叉编译器默认字符集非 UTF-8 时加 -finput-charset=UTF-8。
 *
 * 凡是上位机也要用到的常量都来自 proto_def.h，此处不重复定义
 * 任何协议数值。
 */

#ifndef SITDBG_TYPES_H
#define SITDBG_TYPES_H

#include <stdint.h>
#include <stddef.h>

#include "proto_def.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 返回码（int）。0 = 成功，负值 = 失败。
 * ------------------------------------------------------------------ */
#define SITDBG_OK             0
#define SITDBG_E_PARAM      (-1)   /* 参数非法（ctx 为 NULL 等） */
#define SITDBG_E_STATE      (-2)   /* 状态不匹配，当前不允许该调用 */
#define SITDBG_E_IO         (-3)   /* 平台读 / 写失败 */
#define SITDBG_E_NOCFG      (-4)   /* 无有效配置 -> SAFE_MODE */
#define SITDBG_E_TIMEOUT    (-5)   /* 心跳预算超时（没有新的心跳） */
#define SITDBG_E_BUSY       (-6)   /* 资源忙（正在下载配置等） */

/* ------------------------------------------------------------------
 * 易失访问辅助宏。
 *
 * R0..R5 的字段全部声明为 volatile，因此普通读写本身就是一次
 * volatile 访问，不会被重排到 plat_dmb() 之外。
 * 这两个宏的唯一作用是让“单写者”意图在代码中可见；它们刻意
 * 没有做成编译器内建（C99 子集与 MSVC v140 都必须能编译，
 * 见 TS19 2.1）。
 * ------------------------------------------------------------------ */
#define SITDBG_RD(x)      (x)
#define SITDBG_WR(x, v)   ((x) = (v))

/* ------------------------------------------------------------------
 * 带调用方唯一标识的编译期断言。
 * proto_def.h 的 SIT_STATIC_ASSERT 用 __LINE__ 推导 typedef 名，
 * 两个头文件在同一行号断言就会重名冲突
 * （-Wpedantic 报 “redefinition of typedef”）。这里改为显式命名。
 * ------------------------------------------------------------------ */
#define SITDBG_SA(name, cond) \
    typedef char SITDBG_JOIN_(sitdbg_sa_, name)[(cond) ? 1 : -1]
#define SITDBG_JOIN_(a, b) SITDBG_JOIN2_(a, b)
#define SITDBG_JOIN2_(a, b) a##b

/* ------------------------------------------------------------------
 * 顶层上下文（定义在 sitdbg_ctx.h 中）。此处前置 typedef，使各模块
 * 头都能把 “sitdbg_ctx_t *ctx” 作为第一个参数
 * （TS19 2.10.2 / Q-17），而不产生头文件循环包含。
 * ------------------------------------------------------------------ */
typedef struct sitdbg_ctx sitdbg_ctx_t;

/* ------------------------------------------------------------------
 * 本地程序点表（PlatformProfile）。
 *
 * 目标机知道自己各锚点的地址；配置里只携带
 * pp_id + addr。只有两者一致时注册才会接受该点
 * （TS19 2.7 的 addrSource 闸门）。此处直接内嵌进 init_cfg 而不
 * 用指针，6 个实例就不存在生命周期问题。
 * ------------------------------------------------------------------ */
typedef struct {
    uint8_t  pp_id;
    uint32_t addr;
} sitdbg_local_point_t;

/* ------------------------------------------------------------------
 * 运行状态（TS19 2.10.6）。到协议 SIT_DBG_STATE_* 的映射由
 * status_build_payload()（19a-3）完成；WAIT_GO 上报为 READY。
 * ------------------------------------------------------------------ */
typedef enum {
    SITDBG_ST_BOOT = 0,
    SITDBG_ST_SAFE_MODE,
    SITDBG_ST_WAIT_GO,
    SITDBG_ST_RUN,
    SITDBG_ST_STOP,
    SITDBG_ST_FAULT
} sitdbg_state_t;

/* ------------------------------------------------------------------
 * 配置解析 / 校验错误码（TS19 2.10.9 Q-20）。
 *
 * 分类规则（2026-11-30 商定）：
 *   - 格式错误  -> 整块拒绝，设备进入
 *     SAFE_MODE（不做部分接受）；
 *   - 归属      -> cpuId 不等于本机的采样项被过滤并计数，
 *     绝不当作错误（一份 blob 供 6 个 CPU 使用，
 *     DebugConfigCompiler.cpp:247 按采样写 cpuId）。
 * ------------------------------------------------------------------ */
typedef enum {
    SITDBG_CFG_OK = 0,
    SITDBG_CFG_E_ARG,          /* 空指针 / 长度为零 */
    SITDBG_CFG_E_TOO_SMALL,    /* 短于 12 B 头 + 2 B 校验 */
    SITDBG_CFG_E_MAGIC,        /* 不等于 SIT_CFG_MAGIC */
    SITDBG_CFG_E_VERSION,      /* 不等于 SIT_CFG_VERSION */
    SITDBG_CFG_E_LENGTH,       /* payload_len 不一致 / 超过上限 */
    SITDBG_CFG_E_CRC,          /* 块尾 CRC16 不匹配 */
    SITDBG_CFG_E_COUNT,        /* 条目数超过协议上限 */
    SITDBG_CFG_E_TRUNCATED,    /* payload 在某个条目内部提前结束 */
    SITDBG_CFG_E_SLOT,         /* slot + need > SIT_R2_CAP / slot 冲突 */
    SITDBG_CFG_E_GROUP,        /* 多字条目跨越组边界 */
    SITDBG_CFG_E_TYPE,         /* type > STRUCT / width 为 0 / width 与 type 不符 */
    SITDBG_CFG_E_ADDR,         /* addr == 0 */
    SITDBG_CFG_E_PPID,         /* ppId >= SIT_PP_MAX */
    SITDBG_CFG_E_TRIGGER,      /* trigger_cycle > SIT_DBG_TRIGGER_MAX */
    SITDBG_CFG_E_DUP_ADDR,     /* 两个使能点共用同一个 addr */
    SITDBG_CFG_E_DUP_PPID,     /* 两个使能点共用同一个 pp_id */
    SITDBG_CFG_E_ACTION_PP,    /* 动作引用了未使能的点 */
    SITDBG_CFG_E_RANGE,        /* start_cycle > end_cycle */
    SITDBG_CFG_E_AMP,          /* 波形幅值为 0 */
    SITDBG_CFG_E_GO            /* goMode 不在 {0,1} 之内 */
} sitdbg_cfg_err_t;

const char *sitdbg_cfg_err_text(sitdbg_cfg_err_t e);

/* ------------------------------------------------------------------
 * 初始化参数（TS19 2.10.2：内嵌于 ctx，即 ctx->init）。
 *
 * plat_user       : 平台私有句柄（PC：TsInstance*；TM：NULL）
 * cpu_id          : 协议 CPU 编号 0..5
 * bp_limit        : 调试通道上限；0 = 询问 plat_dbgreg_count()
 * spin_ms         : task_poll() 报告“无新心跳”时的休眠毫秒数
 * wait_budget_ms  : 心跳超时预算（建议取控制周期的 2 倍）
 * cycle_us        : 控制周期（微秒；配置块里没有这个字段，
 *                   波形步长换算需要它，TS19 2.10.10）
 * allow_cfg_in_run: 0 = 严格 Q-06（真机默认，RUN/WAIT_GO 回 BUSY）；
 *                   1 = 仿真便捷（允许 RUN/WAIT_GO 写非活跃槽，仍需重上电生效）
 * ------------------------------------------------------------------ */
typedef struct {
    void    *plat_user;
    uint8_t  cpu_id;
    uint8_t  bp_limit;
    uint16_t spin_ms;
    uint16_t wait_budget_ms;
    uint32_t cycle_us;

    uint8_t  local_point_cnt;
    uint8_t  allow_cfg_in_run;
    sitdbg_local_point_t local_points[SIT_PP_MAX];
} sitdbg_init_cfg_t;

/* ------------------------------------------------------------------
 * 只读快照（TS19 2.2 / 2.6 验收证据）。
 * 由 trace.c 中的 sitdbg_get_snapshot() 填充（19a-3）；结构体在此
 * 声明，因为它属于对外契约的一部分。
 * ------------------------------------------------------------------ */
#define SITDBG_BUILD_TAG_LEN 32

typedef struct {
    uint32_t pre_calls;
    uint32_t post_calls;
    uint32_t hook_calls[SIT_PP_MAX];
    uint32_t act_write;
    uint32_t act_inject;
    uint32_t act_sample;
    uint32_t blocked;
    uint32_t skipped;
    uint32_t missed;
    uint32_t addr_mismatch;
    uint16_t pre_err;
    uint16_t hook_err;
    uint16_t registered_mask;
    uint16_t unreg_mask;
    uint32_t cycle;
    uint8_t  go_released;
    uint8_t  config_loaded;
    uint8_t  state;
    uint8_t  entry_pp;
    uint8_t  exit_pp;
    char     build_tag[SITDBG_BUILD_TAG_LEN];
} sitdbg_snapshot_t;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_TYPES_H */
