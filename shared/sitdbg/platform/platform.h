/*
 * platform.h -- 唯一允许出现平台差异的地方
 *               （TS19 v2.8 2.1 规则 2 / 2.3）
 *
 * 业务文件里绝不能出现 #ifdef SITDBG_PLATFORM_*；它们只调用
 * 这些函数，不碰别的。
 *
 * 约定（Q-42）：
 *   - 每个 plat_* 的第一个参数都是 void *plat_user，由
 *     sitdbg_init_cfg_t.plat_user 提供（PC：TsInstance*；TM：NULL）；
 *   - plat_mem_read/write 返回“主机原生”整数值；字节序
 *     转换属于本层，而网络 / 配置边界的大端处理在
 *     proto 编解码里做；
 *   - plat_time_us 是必需的（Q-13），但绝不用于触发。
 *
 * 对 2.3 的一处偏离，记录在 TS19a-1 文档：plat_hook_install 接收
 * (u, fn, ctx) 而不是 (u, fn)。回调必须能回指到自己的实例
 * ctx，而平台层又不能知道内核类型。
 * 与新增 plat_user 的理由相同（Q-42）。
 */

#ifndef SITDBG_PLATFORM_H
#define SITDBG_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

/* 平台选择：本头文件是唯一入口，
 * 而该宏只在这里和 platform/pc/plat_pc.c 中被判断。 */
#if !defined(SITDBG_PLATFORM_PC) && !defined(SITDBG_PLATFORM_TIANMAI)
#  define SITDBG_PLATFORM_PC 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 钩子回调与故障码
 * ------------------------------------------------------------------ */

typedef void (*plat_hook_fn)(void *ctx, void *frame);

#define SITDBG_FAULT_UNKNOWN_HIT   0x0001u   /* pp_from_pc() 返回 -1 */
#define SITDBG_FAULT_DBGREG        0x0002u   /* 调试寄存器写 / 回读 */

/* ------------------------------------------------------------------
 * 内存桥（钩子路径中不分配）
 * ------------------------------------------------------------------ */

/* width = 1..4 字节。成功返回 0，未映射返回非 0。 */
int plat_mem_read(void *u, uint32_t addr, uint8_t width, uint32_t *out);
int plat_mem_write(void *u, uint32_t addr, uint8_t width, uint32_t val);

/* 预映射整个 [addr, addr+width) 区间，包括该区间
 * 只部分触及的页（Q-15）。仅在上电时调用。 */
int plat_mem_premap_range(void *u, uint32_t addr, uint32_t width);

/* ------------------------------------------------------------------
 * 断点通道
 * ------------------------------------------------------------------ */
uint8_t plat_dbgreg_count(void *u);
int     plat_dbgreg_set_addr(void *u, uint8_t ch, uint32_t addr);
int     plat_dbgreg_enable(void *u, uint8_t ch);
int     plat_dbgreg_readback(void *u, uint8_t ch, uint32_t *out);
void    plat_hook_disable_all(void *u);

/* 注册断点异常入口。成功返回 0。 */
int plat_hook_install(void *u, plat_hook_fn fn, void *ctx);

/* 离开出错指令，避免再次触发；ch 为硬件断点通道号（disp.ch_of_pp[pp]）。 */
void plat_hook_advance_beyond_bp(void *u, void *frame, uint8_t ch);

/* 从异常帧取出出错的 PC。PC 构建不使用它。 */
uint32_t plat_exc_get_pc(void *frame);

/* 不可恢复故障锁存（pp<0 路径，Q-29）。 */
void plat_fault_latch(void *u, uint16_t code);

/* ------------------------------------------------------------------
 * 时间 / 屏障 / 临界区
 * ------------------------------------------------------------------ */
uint32_t plat_time_us(void *u);          /* 单调递增，必需 */
void     plat_wait_short(void *u, uint16_t ms);
void     plat_dmb(void);                 /* 数据内存屏障 */
void     plat_isb(void);                 /* 指令同步屏障 */
void     plat_enter_critical(void *u);
void     plat_exit_critical(void *u);

/* ------------------------------------------------------------------
 * NVM A/B 槽（slot：0 = A，1 = B）
 * ------------------------------------------------------------------ */
int plat_nvm_read_slot(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
                       uint32_t *out_len);
int plat_nvm_erase_slot(void *u, uint8_t slot);
int plat_nvm_write_slot(void *u, uint8_t slot, const uint8_t *buf, uint32_t len);
int plat_nvm_commit_slot(void *u, uint8_t slot);
int plat_nvm_inc_boot_seq(void *u, uint32_t *out);

/* ------------------------------------------------------------------
 * 网络（非阻塞，绝不从钩子路径调用）
 * ------------------------------------------------------------------ */
int plat_udp_send(void *u, const uint8_t *buf, uint32_t len);
int plat_udp_recv(void *u, uint8_t *buf, uint32_t cap);   /* 0 = 没有帧 */

/* ------------------------------------------------------------------
 * 杂项
 * ------------------------------------------------------------------ */
int  plat_di_gse(void *u);               /* GSE 与门：恒为 1（2.6.1） */
void plat_hook_trace_enter(void *u);     /* 违禁调用检测器（PC） */
void plat_hook_trace_exit(void *u);
void plat_test_pre_delay(void *u);       /* --pre-delay-us 注入点 */
void plat_log(void *u, uint8_t level, const char *msg);   /* 仅任务上下文 */
void plat_panic(void *u, const char *msg);

#define SITDBG_LOG_ERR   0
#define SITDBG_LOG_WARN  1
#define SITDBG_LOG_INFO  2

#if defined(SITDBG_PLATFORM_PC)

/* ------------------------------------------------------------------
 * PC 上位机桥（19b-2，2.13.1）
 *
 * 一个实例（TsInstance）在上电时注册一次，之后所有副作用
 * 都转向上位机，而不是内置的测试替身：
 * 钩子路径必须触碰控制律真正使用的内存，
 * 用副本会让整套验证自欺欺人。
 *
 * 以 plat_user 为索引，正是 Q-42 的要求。测试槽
 * （plat_user == NULL）保持 19a 的行为，因此离线测试
 * 完全无需改动。
 *
 * 每个回调都可以是 NULL：此时内存访问按未映射失败，NVM 回退
 * 到内存槽，UDP 回退到捕获缓冲，日志回退到
 * 计数器。已绑定槽若 mem_read == NULL，属于接线错误，
 * 会按未映射访问上报，绝不悄悄满足。
 * ------------------------------------------------------------------ */

typedef struct plat_pc_host_s {
    int  (*mem_read)(void *user, uint32_t addr, uint8_t width, uint32_t *out);
    int  (*mem_write)(void *user, uint32_t addr, uint8_t width, uint32_t val);
    int  (*mem_premap)(void *user, uint32_t addr, uint32_t width);

    /* 字节透明：内核写进槽里的内容原样
     * 返回（16 B 槽头归内核所有）。 */
    int  (*nvm_read)(void *user, uint8_t slot, uint8_t *buf, uint32_t cap,
                     uint32_t *out_len);
    int  (*nvm_erase)(void *user, uint8_t slot);
    int  (*nvm_write)(void *user, uint8_t slot, const uint8_t *buf, uint32_t len);
    int  (*nvm_commit)(void *user, uint8_t slot);
    int  (*nvm_boot_seq)(void *user, uint32_t *out);

    /* 非阻塞；队列为空时 udp_recv 返回 0 */
    int  (*udp_send)(void *user, const uint8_t *buf, uint32_t len);
    int  (*udp_recv)(void *user, uint8_t *buf, uint32_t cap);

    void (*log)(void *user, uint8_t level, const char *msg);
    void (*fault_latch)(void *user, uint16_t code);
    void (*test_pre_delay)(void *user);   /* --pre-delay-us，Q-45 */
    int  (*di_gse)(void *user);           /* U3：虚拟 DI GSE 总门（NULL = 1） */
} plat_pc_host_t;

/* 绑定 / 解绑一个实例。plat_user == NULL 是保留的测试槽，
 * 会被拒绝。成功返回 0，表满返回 -1。 */
int      plat_pc_bind(void *u, const plat_pc_host_t *ops);
int      plat_pc_unbind(void *u);

/* 已绑定实例槽的数量（诊断 / 测试用）。 */
uint32_t plat_pc_slot_used(void);

/* 每实例的断点通道数（故障注入：bpLimit）。 */
int      plat_pc_set_dbgreg_count_ex(void *u, uint8_t n);

/* 查询指定 PC 地址在当前实例槽中是否处于硬件断点使能态
 * （hook 已安装且存在使能通道匹配 addr；供仿真宿主门控回调）。 */
int      plat_pc_is_addr_enabled(void *u, uint32_t addr);

/* ------------------------------------------------------------------
 * PC 专用测试接缝（19a-1）
 *
 * 测试槽是 0 号槽：下面所有辅助函数只作用于它，
 * 这正是槽位拆分后 19a 单元测试无需改动的原因。
 * 实例槽则通过 plat_pc_bind() 驱动。
 * ------------------------------------------------------------------ */

void     plat_pc_reset_all(void);
void     plat_pc_set_dbgreg_count(uint8_t n);
uint32_t plat_pc_dbgreg_written(void);        /* 已接受的 set_addr 调用数 */
uint32_t plat_pc_dbgreg_enabled(void);        /* 已接受的 enable 调用数 */

/* 注入一个 NVM 槽的内容（0 = A，1 = B）；len = 0 表示清空。 */
int  plat_pc_set_nvm(uint8_t slot, const uint8_t *buf, uint32_t len);
void plat_pc_clear_nvm(void);

uint32_t plat_pc_log_count(void);
uint32_t plat_pc_last_tx(uint8_t *out, uint32_t cap);
uint32_t plat_pc_premap_fail(void);
uint32_t plat_pc_hook_violations(void);
uint32_t plat_pc_hook_violations_ex(void *u);

#endif /* SITDBG_PLATFORM_PC */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_PLATFORM_H */
