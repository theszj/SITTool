/*
 * sitdbg_cfg.h -- 解析后的配置镜像、分发表、组表
 *                 （TS19 v2.8 2.10.9 / 2.10.11 / 2.12）
 *
 * 这里不描述线上格式：cfg_parse.c 按 00 附录 A 与
 * DebugConfigCompiler.cpp:226-306 固定的顺序逐字节读
 * blob。本头文件只承载内存镜像，字段可为了紧凑而
 * 重排（尺寸均有断言，2.12 的静态预算仍然
 * 成立）。
 *
 * 容量常量只来自 proto_def.h（SIT_CFG_*_MAX、
 * SIT_PP_MAX、SIT_R2_CAP ...）。下面不出现魔数。
 */

#ifndef SITDBG_CFG_H
#define SITDBG_CFG_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 配置条目的内存镜像（一个线上条目对应一个）
 * ------------------------------------------------------------------ */

typedef struct {                /* 线上 12 B，内存 12 B */
    uint8_t  pp_id;
    uint8_t  enable;
    uint8_t  prio;
    uint8_t  duty_mask;         /* bit0 采样 / bit1 写入 / bit2 注入 */
    uint32_t addr;              /* 指令地址（断点） */
    uint32_t trigger_cycle;     /* 0 或 1 表示每周期都触发（Q-46） */
} sitdbg_pp_t;

typedef struct {                /* 线上 14 B，内存 16 B */
    uint32_t var_id;
    uint32_t addr;              /* 数据地址 */
    uint16_t slot;
    uint8_t  pp_id;
    uint8_t  type;              /* sit_var_type_t */
    uint8_t  width;             /* 字节数 */
    uint8_t  cpu_id;
} sitdbg_sample_t;

typedef struct {                /* 线上 21 B，内存 24 B */
    uint32_t addr;
    uint32_t target;            /* 整数值或 f32 位型 */
    uint32_t start_cycle;
    uint32_t end_cycle;
    uint16_t slot;
    uint8_t  pp_id;
    uint8_t  type;
    uint8_t  width;
    uint8_t  reserved;
} sitdbg_write_t;

typedef struct {                /* 线上 31 B，内存 32 B */
    uint32_t target_addr;
    uint32_t amp;               /* 有符号 Q16.16，负值表示反相 */
    uint32_t freq;
    uint32_t freq_end;
    uint32_t start_cycle;
    uint32_t end_cycle;
    uint16_t slot;
    uint8_t  pp_id;
    uint8_t  wave_type;         /* 1 阶跃 / 2 三角 / 3 扫频 */
    uint8_t  target_type;
    uint8_t  target_width;
    uint8_t  inject_mode;       /* 0 替换 / 1 叠加 */
    uint8_t  reserved;
} sitdbg_wave_t;

typedef struct {
    uint32_t seq;
    uint32_t auto_go_cycle;
    uint16_t point_cnt;
    uint16_t sample_cnt;        /* 按 cpu_id 过滤后保留的条目数 */
    uint16_t write_cnt;
    uint16_t wave_cnt;
    uint16_t sample_rejected;   /* cpuId 不等于本机，已过滤（不算错误） */
    uint8_t  go_mode;           /* 0 自动 / 1 手动（仅 0x01，兼容） */
    uint8_t  loaded;
    uint8_t  valid;
    uint8_t  reserved;

    sitdbg_pp_t     points[SIT_PP_MAX];
    sitdbg_sample_t samples[SIT_CFG_SAMPLES_MAX];
    sitdbg_write_t  writes[SIT_CFG_WRITES_MAX];
    sitdbg_wave_t   waves[SIT_CFG_WAVES_MAX];
} sitdbg_cfg_t;

/* ------------------------------------------------------------------
 * 分发表。三张扁平动作表，再加每个 pp_id 一条表项。
 * 动作描述为 8 B；各表通过 PpEntry 的区间索引，因此
 * run_actions() 在钩子路径中无需扫描整份配置。
 * ------------------------------------------------------------------ */

enum { ACT_SAMPLE = 0, ACT_WRITE = 1, ACT_INJECT = 2, ACT_KIND_CNT = 3 };

typedef struct {
    uint16_t idx;               /* cfg.samples/writes/waves 的下标 */
    uint16_t slot;              /* R2/R3/R4 槽号 */
    uint8_t  width;             /* 访问宽度（字节） */
    uint8_t  type;              /* sit_var_type_t */
    uint8_t  pp_id;
    uint8_t  reserved;
} sitdbg_act_t;

typedef struct {
    uint16_t first[ACT_KIND_CNT];
    uint16_t count[ACT_KIND_CNT];
    uint8_t  registered;
    uint8_t  duty_mask;
    uint8_t  pp_id;
    uint8_t  reserved;
} sitdbg_pp_entry_t;

typedef struct {
    uint16_t first_slot;
    uint16_t count;
} sitdbg_group_range_t;

typedef struct {
    sitdbg_pp_entry_t pp[SIT_PP_MAX];

    sitdbg_act_t sample_act[SIT_CFG_SAMPLES_MAX];
    sitdbg_act_t write_act[SIT_CFG_WRITES_MAX];
    sitdbg_act_t inject_act[SIT_CFG_WAVES_MAX];
    uint16_t sample_act_cnt;
    uint16_t write_act_cnt;
    uint16_t inject_act_cnt;

    sitdbg_group_range_t groups[SIT_GROUP_MAX];
    uint16_t group_cnt;
    uint16_t group_size;        /* SIT_GROUP_WORDS_MAX */
    uint16_t max_end;           /* 最高占用槽号 + 1 */
    uint16_t registered_mask;
    uint16_t unreg_mask;
    uint8_t  entry_pp;
    uint8_t  exit_pp;
    int8_t   ch_of_pp[SIT_PP_MAX];  /* 每个点的调试通道号，-1 = 无 */

    /* slot -> samples[] 下标，-1 表示空槽；仅 [0, max_end) 有意义 */
    int16_t  slot_map[SIT_R2_CAP];
} sitdbg_disp_t;

SITDBG_SA(cfg_pp_len, sizeof(sitdbg_pp_t) == 12);
SITDBG_SA(cfg_sample_len, sizeof(sitdbg_sample_t) == 16);
SITDBG_SA(cfg_write_len, sizeof(sitdbg_write_t) == 24);
SITDBG_SA(cfg_wave_len, sizeof(sitdbg_wave_t) == 32);
SITDBG_SA(act_desc_len, sizeof(sitdbg_act_t) == 8);
SITDBG_SA(pp_entry_len, sizeof(sitdbg_pp_entry_t) == 16);
SITDBG_SA(group_range_len, sizeof(sitdbg_group_range_t) == 4);

/* ------------------------------------------------------------------
 * API（cfg_parse.c）
 * ------------------------------------------------------------------ */

/* 解包 + 完整校验 + cpu_id 过滤。任何格式错误都整块
 * 拒绝：ctx->cfg 保持无效，调用方必须进入 SAFE_MODE
 * （Q-20，不做部分接受）。归属（cpuId 不等于本机）只做
 * 过滤并计数，绝不当作错误。
 * 即使块仅因头部 CRC / 版本被拒，ctx->cfg.seq 依然可用，
 * 以便状态帧仍能上报它。 */
sitdbg_cfg_err_t cfg_parse_blob(sitdbg_ctx_t *ctx, const uint8_t *blob,
                                uint32_t len);

/* 对已解析的镜像做完整格式校验（不需要 ctx，
 * 因此可以单独做单元测试）。 */
sitdbg_cfg_err_t cfg_validate_all(const sitdbg_cfg_t *cfg);

/* 构建 PpEntry 和三张扁平动作表，然后执行 2.7 的
 * 三步骤注册（先登记入口 / 出口意图，再按 prio 降序）。 */
int cfg_build_dispatch_table(sitdbg_ctx_t *ctx);

/* 由保留的采样项推导 group_cnt / GroupRange[] / slot_map / max_end
 * （协议表 10 不携带组表，Q-44）。 */
int cfg_build_group_table(sitdbg_ctx_t *ctx);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_CFG_H */
