/*
 * sitdbg.h -- sitdbg 内核对外入口（TS19 v2.8 2.2 / 2.12）
 *
 * 纯 C99 子集。所有函数都以 sitdbg_ctx_t *ctx 作为第一个参数
 * （Q-17：一个进程内 6 个实例）。
 *
 * 实现里程碑 —— 只有声明而没有定义属于预期状态，直到对应
 * 里程碑落地；它并非假装可用的空壳：
 *
 *   19a-1 : sitdbg_early_init（七步骨架）+ cfg/exchange
 *   19a-2 : 钩子、动作、波形、pre/post 段
 *   19a-3 : task_poll / status / nvm / trace（快照、构建标记）
 *   19a-4 : 命令分流（on_udp_rx / is_core_cmd / cmd_*）
 */

#ifndef SITDBG_H
#define SITDBG_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"
#include "sitdbg_exchange.h"
#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 生命周期
 * ------------------------------------------------------------------ */

/* 镜像入口，在任何控制律任务创建之前执行（TS19 2.5）。
 * 共七步，顺序固定不可调整（Q-38）：
 *   1 读 NVM A/B 并择优选槽   2 清 R0..R5 + diag
 *   3 注册（三步）            4 建分发表 + 组表 + 波形常量
 *   5 初始放行                6 pre_segment(1)
 *   7 dmb -> install -> enable -> isb
 * 返回 SITDBG_OK；无有效配置时返回 SITDBG_E_NOCFG ——
 * 该情况下 R0..R5 仍会被清零、状态为 SAFE_MODE，但不会写入任何
 * 调试寄存器，也不会使能任何断点。 */
int sitdbg_early_init(sitdbg_ctx_t *ctx, const sitdbg_init_cfg_t *init_cfg);

/* 调试任务入口。19a-3。 */
void sitdbg_task_init(sitdbg_ctx_t *ctx);
void sitdbg_task_main(sitdbg_ctx_t *ctx);
int  sitdbg_task_poll(sitdbg_ctx_t *ctx);
void sitdbg_task_request_stop(sitdbg_ctx_t *ctx);

/* 钩子入口。19a-2。 */
void sitdbg_hook_entry_pc(sitdbg_ctx_t *ctx, uint8_t pp_id);
void sitdbg_hook_entry_exc(sitdbg_ctx_t *ctx, void *frame);

/* ------------------------------------------------------------------
 * 上位机边界
 * ------------------------------------------------------------------ */

/* 仅同线程模式使用；独立线程模式改由 udp_pump 消费 RX
 * 队列（Q-50）。19a-4。 */
int sitdbg_on_udp_rx(sitdbg_ctx_t *ctx, const uint8_t *frame, uint32_t len);

/* 无状态只读分类器，可在 Qt 线程中安全调用（Q-50）。
 * 1 = 本内核负责的调试命令，0 = 上位机命令（0x08/0x09/0x10/
 * 0x11 原样放行），<0 = 帧格式非法。19a-4。 */
int sitdbg_is_core_cmd(const uint8_t *frame, uint32_t len);

/* 兼容分支：0x01 GO（上位机不会下发），
 * 0x02/0x03 软停止/软复位仅用于仿真。19a-3/19a-4。 */
int sitdbg_cmd_go(sitdbg_ctx_t *ctx);
int sitdbg_cmd_soft_stop(sitdbg_ctx_t *ctx);
int sitdbg_cmd_soft_reset(sitdbg_ctx_t *ctx);

/* 供界面 / 单元测试读取的只读快照。19a-3。 */
int sitdbg_get_snapshot(const sitdbg_ctx_t *ctx, sitdbg_snapshot_t *out);

/* 内核版本 + 构建时间，用于证明内核不是空壳。19a-3。 */
const char *sitdbg_build_tag(void);

/* ------------------------------------------------------------------
 * 内核内部链接 —— 不属于上位机 API。
 *
 * 设计树（2.1）没有私有头文件，而这些函数需要跨模块调用
 * （task -> pre/post、hook -> actions）。放在这里声明是为了不新增
 * 第九个头文件；19b 绝不可直接调用，只能调用上面的
 * sitdbg_task_* / sitdbg_hook_*。
 * ------------------------------------------------------------------ */
uint16_t calc_expected_mask(const sitdbg_ctx_t *ctx, uint32_t k);
void pre_segment(sitdbg_ctx_t *ctx, uint32_t k, int next_go);
int  post_segment(sitdbg_ctx_t *ctx, uint32_t k);   /* 0 正常 / 1 不完整 */
int  run_actions(sitdbg_ctx_t *ctx, uint8_t pp_id, uint32_t k);

/* task 内部函数，供跨模块调用与单元测试使用 */
int  udp_pump(sitdbg_ctx_t *ctx, uint32_t max_frames);
void degrade_on_missed(sitdbg_ctx_t *ctx);
void update_miss_and_degrade(sitdbg_ctx_t *ctx, uint16_t hit, uint16_t expected);
void status_periodic_tick(sitdbg_ctx_t *ctx);
int  task_safe_idle_step(sitdbg_ctx_t *ctx);

/* tx 内部函数 */
uint32_t tx_build_frame(sitdbg_ctx_t *ctx, uint8_t *out, uint32_t cap);
int      tx_send_raw(sitdbg_ctx_t *ctx, const uint8_t *buf, uint32_t len);

/* 命令分流与 0x12 分片重组的内部函数 */
int  cmd_dispatch(sitdbg_ctx_t *ctx, const uint8_t *frame, uint32_t len);
int  cfg_on_fragment(sitdbg_ctx_t *ctx, const uint8_t *p, uint32_t len,
                     sit_cfg_ack_t *ack);
void cfg_recv_reset(sitdbg_ctx_t *ctx);

/* 日志内部函数（仅任务上下文或上电阶段调用） */
void trace_log_throttled(sitdbg_ctx_t *ctx, uint16_t key, const char *msg);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_H */
