/*
 * sitdbg_ctx.h -- 顶层实例上下文（TS19 v2.8 2.10.2）
 *
 * 每个 CPU 一个上下文。目标机上是 .bss 中的静态 sitdbg_ctx_t
 * （不用 malloc）。PC 上每个 TsInstance 一个（单进程 6 个，Q-17）。
 * 全部为 POD 且内嵌 —— 无堆、无容器、除 init.plat_user（平台句柄）
 * 之外结构体不持有任何指针。
 *
 * 成员的排布顺序与协议无关；与协议相关的是交换区 R0..R5
 * （见 sitdbg_exchange.h）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#ifndef SITDBG_CTX_H
#define SITDBG_CTX_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"
#include "sitdbg_exchange.h"
#include "sitdbg_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 协议不承载的本地诊断量（2.10.2）。
 * pre_err / hook_err / missed_cycles 位于 R1 —— 此处不要
 * 重复定义。
 * ------------------------------------------------------------------ */
typedef struct {
    uint32_t blocked_hits;      /* GO 门未开，动作链被跳过 */
    uint32_t skipped;           /* 心跳被跳过（k > self + 1） */
    uint32_t slot_ovf;          /* slot 索引越界 */
    uint32_t seqlock_drop;      /* 读方撞上写入窗口 */
    uint32_t tx_drop;           /* 平台发送失败 */
    uint32_t addr_mismatch;     /* 使能点的 addr 与本地表不一致 */
    uint32_t point_reg;         /* 已注册的点（上次上电结果） */
    uint32_t point_unreg;       /* 已使能但未注册成功 */
    uint32_t dbgreg_fail;       /* 设置 / 使能 / 回读失败 */
    uint32_t cfg_reject;        /* cfg_parse_blob 的拒绝次数 */
    uint32_t cfg_err_code;      /* 最近一次 sitdbg_cfg_err_t */

    /* 动作链计数器（19a-2）。 */
    uint32_t sample_bad_type;   /* ARRAY/STRUCT 或 width 为 0，已跳过 */
    uint32_t sample_unmapped;   /* 采样源未映射 */
    uint32_t write_unmapped;    /* 写入目标未映射 */
    uint32_t wave_unmapped;     /* 注入目标未映射 */
    uint32_t incomplete;        /* post_segment 发现有点未命中 */
    uint32_t rx_bad;           /* 命令帧格式非法 */
    uint32_t rx_other_cpu;     /* 帧发往了别的 CPU */
    uint32_t rx_unknown;       /* 未知命令 */
    uint32_t rx_passthrough;   /* 0x08/0x09/0x10/0x11 已交给上位机 */

    /* 验收表所需的证据计数器（TS19 第 6 节）。 */
    uint32_t pre_calls;
    uint32_t post_calls;
    uint32_t act_write;
    uint32_t act_inject;
    uint32_t act_sample;
    uint32_t hook_calls[SIT_PP_MAX];

    uint8_t  state;             /* sitdbg_state_t */
    uint8_t  nvm_pick;          /* 0 无 / 1 A 槽 / 2 B 槽 */
    uint8_t  nvm_gen_todo;      /* 0 = 已使用 nvm_gen（19a-3） */
    uint8_t  bp_limit_eff;      /* 上电生效的断点通道上限（init.bp_limit==0 时取平台值） */
    uint32_t boot_seq;          /* 0x14 状态帧需要它（19a-3） */
    uint32_t nvm_gen;           /* 当前 / 下次生效槽的世代号 */
    uint32_t log_mask;          /* trace_log_throttled：每个 key 只输出一行 */
} ctx_diag_t;

/* ------------------------------------------------------------------
 * 任务私有运行状态。它必须放在这里（Q-40）：sitdbg_task_poll
 * 会被 19a 单元测试和同线程上位机模式直接调用，所以任何东西都
 * 不能放在 task_main 的栈上。
 * task_init() 绝不能对它 memset：early_init 已经清零，并写入了
 * expected_cycle = 1（Q-51）。
 * ------------------------------------------------------------------ */
typedef struct {
    uint32_t self_cycle;
    uint32_t expected_cycle;
    uint32_t last_beat_us;
    uint32_t last_status_us;
    uint16_t pkt_seq;
    uint16_t frame_group;       /* post_segment 选定的组（19a-3） */
    uint8_t  status_mode;       /* 0 = 不周期上报状态，1 = 每 1000 ms */
    uint8_t  frame_flags;       /* post_segment 为本拍记下的附加标志（INCOMPLETE/SEQLOCK_DROP） */

    /* 每组最后一帧的镜像。心跳被跳过时使用：
     * 本应命中却未命中的槽位从这里补数。 */
    uint32_t group_mirror[SIT_GROUP_MAX][SIT_GROUP_WORDS_MAX];
    uint8_t  group_mirror_valid[SIT_GROUP_MAX];
    uint8_t  miss_cnt[SIT_PP_MAX];   /* 每个点连续漏心跳的次数 */

    struct {
        uint8_t  active;
        uint16_t total_len;
        uint16_t frag_cnt;
        uint16_t recv_mask;          /* 16 个分片位（Q-51） */
        uint32_t last_frag_us;
        uint32_t seq;                /* 本次在途下载的配置序号（不覆盖 ack_cache） */
        uint8_t  buf[SIT_CFG_MAX_LEN];
    } frag_rx;

    struct {
        uint16_t len;
        uint16_t crc;
        uint32_t seq;
        uint8_t  result;
        uint8_t  valid;
    } ack_cache;
} sitdbg_task_t;

/* NVM 暂存缓冲区大小：[16 B 槽头][blob]。
 * SITDBG_NVM_HDR_LEN 定义在 sitdbg_nvm.h，而该头文件又包含本头文件，
 * 所以这里把 16 直接写成字面量；nvm.c 会在编译期断言二者一致
 * （不允许头文件循环包含）。 */
#define SITDBG_CTX_NVM_STAGE  (16u + (uint32_t)SIT_CFG_MAX_LEN)

struct sitdbg_ctx {
    /* 静态参数整体内嵌，使各模块可直接使用
     * ctx->init.*，无需再传第二份参数（Q-51）。 */
    sitdbg_init_cfg_t init;

    /* 只读配置与表（内嵌，无悬垂指针）。 */
    sitdbg_cfg_t  cfg;
    sitdbg_disp_t disp;

    /* 交换区，按协议布局。 */
    sitdbg_r0_t   r0;
    sitdbg_r1_t   r1;
    uint32_t      r2[SIT_R2_CAP];
    write_slot_t  r3[SIT_R3_CAP];
    wave_slot_t   r4[SIT_R4_CAP];
    sitdbg_r5_t   r5;

    /* 任务私有状态（Q-40）。 */
    sitdbg_task_t task;

    /* 本地计数器与证据。 */
    ctx_diag_t    diag;

    /* 帧暂存缓冲；容量覆盖 TxFrame / 0x13 / 0x14 回复。 */
    uint8_t       txbuf[SIT_TX_BUF_MAX];

    /* 每实例工作缓冲。这些绝不能做成文件作用域静态变量：
     * PC 上位机在一个进程内跑 6 个实例（19b，2.13.1），一旦每个
     * CPU 拥有自己的轮询线程，0x12 提交就会真正并发执行，共享
     * 缓冲会把一个 CPU 的配置悄悄写进另一个 CPU 的 NVM 槽
     * （TS19b-3b 8.2，2026-12-01 现场）。
     * 代价：每上下文 2 x 8208 + 23768 = 40184 B。 */
    uint8_t       nvm_stage[SITDBG_CTX_NVM_STAGE];  /* [头][blob] 暂存 */
    uint8_t       nvm_check[SITDBG_CTX_NVM_STAGE];  /* 提交前回读校验 */
    sitdbg_cfg_t  cfg_backup;                       /* 0x12：保存 / 恢复运行中的配置 */

    uint8_t       stop_req;
};

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_CTX_H */
