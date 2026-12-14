/*
 * tm_port.h -- 天脉（ACoreOS）目标机的移植契约
 *              （TS19 19c；方案 2.3 / 2.5；D-2 已答复选项 C：暂无文档）
 *
 * 这里没有任何一条得到飞控方确认。这些名字是“我们”的
 * 契约，不是 OS API：无论 OS 实际提供哪种调用，都在
 * 移植文件内部适配，使这份清单成为内核看到的唯一接口面。
 * 下面的每个符号最终都会成为 plat_tm.o 里的未定义符号 ——
 * 那正是设计好的交接清单（见 PORT_REQUIREMENTS.md；
 * 共 24 个符号，build/Makefile 的 check-port 目标会统计它们）。
 *
 * 规则：
 *   - 这里不 #include 任何 OS 头文件：内核必须能在没有它们的情况下
 *     编译（判据是 -DSITDBG_PLATFORM_TIANMAI -fsyntax-only）；
 *   - 不分配、不用 Qt/STL，源码为 UTF-8 无 BOM；
 *   - 地址是配置镜像携带的 32 位值；
 *   - 目标机只跑一个实例（方案 2.5），所以这里任何东西都
 *     不以 plat_user 为键 —— 不要照搬 PC 桥的按实例设计；
 *   - 除注释另有说明外，成功返回 0。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#ifndef SITDBG_TM_PORT_H
#define SITDBG_TM_PORT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * 1. 时间 / 调度          （未确认：tick 源、分辨率）
 * ------------------------------------------------------------------ */

/* 单调递增的微秒。一次试验运行期间不得回绕；内核只
 * 使用差值（2.3 / Q-13）。 */
uint32_t tm_time_us(void);

/* 延时或让出；只在调试任务循环中调用，绝不从钩子调用。 */
void tm_sleep_ms(uint32_t ms);

/* ------------------------------------------------------------------
 * 2. 临界区     （未确认：关中断还是调度器锁）
 * ------------------------------------------------------------------ */

/* 必须保护 R1/R2 的多字写入不被控制律
 * 上下文打断。不预期嵌套使用。 */
void tm_critical_enter(void);
void tm_critical_exit(void);

/* ------------------------------------------------------------------
 * 3. 屏障               （未确认：各核的指令名）
 * ------------------------------------------------------------------ */

void tm_barrier_dmb(void);          /* 数据内存屏障 */
void tm_barrier_isb(void);          /* 指令同步 */

/* ------------------------------------------------------------------
 * 4. NVM A/B 槽   （未确认：基地址、擦除粒度）
 * ------------------------------------------------------------------ */

/* 读取整个槽。len 0 = 槽为空 -> 返回非 0。 */
int tm_nvm_read(uint8_t slot, uint8_t *buf, uint32_t cap, uint32_t *out_len);
int tm_nvm_erase(uint8_t slot);
int tm_nvm_write(uint8_t slot, const uint8_t *buf, uint32_t len);

/* 在写入并校验通过后调用；内核从不重写活动槽。 */
int tm_nvm_commit(uint8_t slot);

/* 持久化上电计数：上电时把原值 + 1 写回 *out。 */
int tm_nvm_boot_seq(uint32_t *out);

/* ------------------------------------------------------------------
 * 5. UDP            （未确认：协议栈 API、组播加入、非阻塞）
 * ------------------------------------------------------------------ */

/* 发送一帧。非阻塞；不得从钩子中调用。 */
int tm_udp_send(const uint8_t *buf, uint32_t len);

/* 非阻塞接收：>0 = 字节数，0 = 队列为空，<0 = 错误。 */
int tm_udp_recv(uint8_t *buf, uint32_t cap);

/* ------------------------------------------------------------------
 * 6. 调试寄存器  （未确认：写入顺序、是否支持回读）
 * ------------------------------------------------------------------ */

uint8_t tm_dbg_channel_count(void);
int     tm_dbg_set_addr(uint8_t ch, uint32_t addr);
int     tm_dbg_enable(uint8_t ch);
int     tm_dbg_readback(uint8_t ch, uint32_t *out);
void    tm_dbg_disable_all(void);

/* 异常入口注册。移植层应在断点处理中调用
 * fn(ctx, frame)。 */
typedef void (*tm_hook_fn)(void *ctx, void *frame);
int tm_dbg_install(tm_hook_fn fn, void *ctx);

/* 离开出错指令（nop_skip / 单步重装）。 */
void tm_dbg_advance_beyond_bp(void *frame, uint8_t ch);

/* 从异常帧取出出错的 PC（帧布局未确认）。 */
uint32_t tm_exc_get_pc(void *frame);

/* ------------------------------------------------------------------
 * 7. 不可恢复故障
 * ------------------------------------------------------------------ */

/* 锁存并停机：由 pp<0 路径和 plat_panic 调用。 */
void tm_halt(uint16_t code);

/* ------------------------------------------------------------------
 * 8. 控制台日志       （未确认：哪个控制台 / 调试通道）
 * ------------------------------------------------------------------ */

/* 仅任务上下文。错误级别为 0（见 SITDBG_LOG_ERR）。 */
void tm_log(uint8_t level, const char *msg);
void tm_panic(const char *msg);

#ifdef __cplusplus
}
#endif

#endif /* SITDBG_TM_PORT_H */
