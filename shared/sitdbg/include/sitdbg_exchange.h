/*
 * sitdbg_exchange.h -- R0..R5 交换区、精确偏移、seqlock
 *                      （TS19 v2.8 2.10.2 / 2.10.10，协议表 23、29）
 *
 * 硬性规则：
 *   - 偏移属于协议的一部分（厂商内部约定，协议
 *     表 29 D-06）；
 *     绝不可重排字段，也不可用 sizeof(field) 推导偏移；
 *   - R1 由多个上下文写入，每个字段有且只有一个写者
 *     （见下表）；违反这条属于竞态，而不是风格
 *     问题（Q-47）；
 *   - R4 共 48 B，三个 int64 放在最前面，保证 phase 永不
 *     落在偏移 4 上（SPARC/PowerPC 非对齐访问会陷入，P-01）；
 *   - 源码为 UTF-8，不带 BOM。
 *
 * R1 单写者表（TS19 2.10.2）：
 *   cycle_counter      入口钩子      | cycle_done=0  入口钩子
 *   hit_bitmap=0       入口钩子      | hit_bitmap|=b 动作钩子
 *   cycle_done=1       退出钩子      | expected_mask/pre_err  pre_segment
 *   go_released        任务          | missed_cycles/last_post  任务
 *   hook_err           钩子（只计数）| flags          仅任务（Q-47）
 *   entry_pp/exit_pp   early_init    | seq_lock       钩子（R2 多字写）
 */

#ifndef SITDBG_EXCHANGE_H
#define SITDBG_EXCHANGE_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================================================================
 * R0：布局标记（自有约定，D-06 允许）
 * ================================================================== */
#define SITDBG_R0_MAGIC     0x53444247u   /* 'S','D','B','G' */
#define SITDBG_LAYOUT_VER   1u

typedef struct {
    volatile uint32_t magic;
    volatile uint16_t layout_ver;
    volatile uint16_t len;          /* sizeof(sitdbg_r0_t) */
} sitdbg_r0_t;

/* ==================================================================
 * R1：心跳 / 位图 / 标志，32 B，协议表 23。
 * 下面的字段顺序就是协议偏移顺序，不要重排。
 * ================================================================== */
typedef struct {
    volatile uint32_t cycle_counter;    /*  0 入口钩子推进的进度 */
    volatile uint8_t  cycle_done;       /*  4 退出钩子置 1，入口清零 */
    volatile uint8_t  go_released;      /*  5 仅由任务写入 */
    volatile uint16_t hit_bitmap;       /*  6 入口清零，动作钩子置位 */
    volatile uint16_t expected_mask;    /*  8 pre_segment */
    volatile uint16_t seq_lock;         /*  10 R2 多字写者 */
    volatile uint16_t flags;            /*  12 仅任务，派生量（Q-47） */
    volatile uint8_t  entry_pp;         /*  14 early_init，0xFF = 无 */
    volatile uint8_t  exit_pp;          /*  15 early_init，0xFF = 无 */
    volatile uint32_t missed_cycles;    /*  16 任务 */
    volatile uint16_t pre_err;          /*  20 pre_segment */
    volatile uint16_t hook_err;         /*  22 钩子，只计数 */
    volatile uint32_t last_post_cycle;  /*  24 post_segment */
    volatile uint32_t reserved;         /*  28 保留 */
} sitdbg_r1_t;

/* flags 各 bit 的含义（由任务派生，钩子绝不直接置位）。
 * 0x14 里的协议标志是 SIT_DBG_FLAG_*；这里是同一组条件的
 * R1 副本，与 proto_def.h 的位值保持 1:1。 */
#define SITDBG_FLAG_PRE_ERR     SIT_DBG_FLAG_PRE_ERR     /* 0x10 */
#define SITDBG_FLAG_HOOK_ERR    SIT_DBG_FLAG_HOOK_ERR    /* 0x20 */
#define SITDBG_FLAG_TX_DROP     0x0100u                  /* local, not in 0x14 */

/* ==================================================================
 * R3：回写槽，4 个状态（Q-03）。每槽 12 B。
 * WR_DONE 是终态：恢复完成后该槽不得再次激活，
 * 否则 “k >= start && state == WR_IDLE” 会在之后
 * 每个周期重复写该变量。
 * ================================================================== */
enum {
    WR_IDLE = 0,
    WR_ACTIVE = 1,
    WR_RESTORE_PENDING = 2,
    WR_DONE = 3
};

typedef struct {
    volatile uint32_t target;      /*  0 目标值（f32 = IEEE754 位型） */
    volatile uint32_t shadow;      /*  4 恢复用的原值 */
    volatile uint8_t  state;       /*  8 WR_* */
    uint8_t           reserved[3]; /*  9..11 补齐到 12 B */
} write_slot_t;

/* ==================================================================
 * R4：波形槽，48 B（P-01）。int64 在前，按 8 字节对齐。
 * ================================================================== */
typedef struct {
    int64_t  step_q16;       /*  0 当前相位步长，Q16 扩展 */
    int64_t  step_end_q16;   /*  8 扫频终止步长 */
    int64_t  accel_q16;      /*  16 每周期步长增量 */
    uint32_t phase;          /*  24 Q32：0..2^32 对应 0..2*pi */
    int32_t  tri_value_q16;  /*  28 三角波当前值 */
    int32_t  tri_step_q16;   /*  32 三角波步长 */
    int32_t  dir_q16;        /*  36 +-65536 */
    uint8_t  inited;         /*  40 */
    uint8_t  reserved[7];    /*  41..47 补齐到 48 B */
} wave_slot_t;

/* ==================================================================
 * R5：命令 / 诊断区，32 B，协议 5.4（11 个字段）。
 *
 * 尚未逐字段建模：本仓库里没有 5.4 原始表，
 * 凭空设计宽度和偏移比先等着更糟。19a-1 只负责
 * 清零这一区域；带类型的布局将在 19a-3 与
 * proto_codec.c / tx.c 一起、核对协议文本
 * 之后再补。这里对尺寸做了断言，保证交换区仍是 32 B。
 * ================================================================== */
typedef struct {
    uint8_t bytes[SIT_R5_LEN];
} sitdbg_r5_t;

/* ==================================================================
 * 布局断言（C99：MSVC v140 没有 _Static_assert）
 * ================================================================== */
SITDBG_SA(r0_len, sizeof(sitdbg_r0_t) == SIT_R0_LEN);
SITDBG_SA(r1_len, sizeof(sitdbg_r1_t) == SIT_R1_LEN);
SITDBG_SA(r3_slot_len, sizeof(write_slot_t) == 12);
SITDBG_SA(r4_slot_len, sizeof(wave_slot_t) == SIT_R4_SLOT_LEN);
SITDBG_SA(r5_len, sizeof(sitdbg_r5_t) == SIT_R5_LEN);

SITDBG_SA(r1_off_counter, offsetof(sitdbg_r1_t, cycle_counter) == 0);
SITDBG_SA(r1_off_done, offsetof(sitdbg_r1_t, cycle_done) == 4);
SITDBG_SA(r1_off_go, offsetof(sitdbg_r1_t, go_released) == 5);
SITDBG_SA(r1_off_hit, offsetof(sitdbg_r1_t, hit_bitmap) == 6);
SITDBG_SA(r1_off_expected, offsetof(sitdbg_r1_t, expected_mask) == 8);
SITDBG_SA(r1_off_seqlock, offsetof(sitdbg_r1_t, seq_lock) == 10);
SITDBG_SA(r1_off_flags, offsetof(sitdbg_r1_t, flags) == 12);
SITDBG_SA(r1_off_entry, offsetof(sitdbg_r1_t, entry_pp) == 14);
SITDBG_SA(r1_off_exit, offsetof(sitdbg_r1_t, exit_pp) == 15);
SITDBG_SA(r1_off_missed, offsetof(sitdbg_r1_t, missed_cycles) == 16);
SITDBG_SA(r1_off_pre_err, offsetof(sitdbg_r1_t, pre_err) == 20);
SITDBG_SA(r1_off_hook_err, offsetof(sitdbg_r1_t, hook_err) == 22);
SITDBG_SA(r1_off_last_post, offsetof(sitdbg_r1_t, last_post_cycle) == 24);
SITDBG_SA(r1_off_reserved, offsetof(sitdbg_r1_t, reserved) == 28);

SITDBG_SA(r4_off_step, offsetof(wave_slot_t, step_q16) == 0);
SITDBG_SA(r4_off_step_end, offsetof(wave_slot_t, step_end_q16) == 8);
SITDBG_SA(r4_off_accel, offsetof(wave_slot_t, accel_q16) == 16);
SITDBG_SA(r4_off_phase, offsetof(wave_slot_t, phase) == 24);
SITDBG_SA(r4_off_tri_value, offsetof(wave_slot_t, tri_value_q16) == 28);
SITDBG_SA(r4_off_tri_step, offsetof(wave_slot_t, tri_step_q16) == 32);
SITDBG_SA(r4_off_dir, offsetof(wave_slot_t, dir_q16) == 36);
SITDBG_SA(r4_off_inited, offsetof(wave_slot_t, inited) == 40);

/* ==================================================================
 * 交换区辅助 API（exchange.c）
 * ================================================================== */

/* 清零 R0..R5 与本地诊断量，R0 = magic + 布局版本，
 * R1 entry_pp = exit_pp = 0xFF（Q-21 哨兵值）。 */
void ex_init_area(sitdbg_ctx_t *ctx);

/* 单个字写入 R2[slot]（对齐单字，无需 seqlock）。 */
void ex_write_slot(sitdbg_ctx_t *ctx, uint16_t slot, uint32_t value);

/* 多字采样：从目标内存拷贝 ceil(width/4) 个字到
 * R2[first_slot..]。占用 seqlock 的奇数窗口；各字直接逐个
 * 拷入 R2 —— 异常栈上不允许临时数组（Q-30）。
 * “type”用于 I8/I16/I32 的余字符号扩展
 * （TsSampling.cpp:26-43）；2.12 固定的是函数名，
 * 不是参数表。
 * 成功返回 0，源字节未映射时返回 SITDBG_E_IO。 */
int ex_write_multi(sitdbg_ctx_t *ctx, uint16_t first_slot, uint32_t addr,
                   uint8_t width, uint8_t type);

/* 读侧：从 first_slot 起从 R2 拷出 count 个字。
 * 成功返回 0，写者正处于窗口内时返回 1（需重试），调用方据此
 * 把该帧标记为 SIT_TXF_SEQLOCK_DROP。 */
int ex_read_multi(const sitdbg_ctx_t *ctx, uint16_t first_slot, uint16_t count,
                  uint32_t *out);

/* 饱和处理辅助函数（19a-2 中由 action/wave 使用）。 */
int32_t  ex_sat_i64_to_i32(int64_t v);
uint32_t ex_sat_i64_to_u32(int64_t v);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_EXCHANGE_H */
