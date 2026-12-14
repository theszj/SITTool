# 天脉端口需求清单（19c 交付物）

> 依据：`TS19-设计评审-真实调试任务与回调.md` v2.13 §2.3 / §2.5 / §4.1-D2（**天脉资料没有，先交接口与 `#error`**）
> 结论先说：**19c 不承诺"可编译物"**。能编过的是"语法层"（`-fsyntax-only`），链接必须有端口实现；因此本文件就是交接单——把下面 24 行填完，`libsitdbg.a` 才能上机。

---

## 一、边界

| 项 | 状态 |
|---|---|
| 核心（`src/*.c` + `include/*.h`） | 已完整，纯 C，只依赖 `<stdint.h> <stddef.h> <string.h>` + `proto_def.h` |
| 天脉适配层（`platform/tianmai/plat_tm.c`） | 已写完 31 个 `plat_*`，**不含任何 OS 头**；需要外部事实的地方全部转成 `tm_*` 调用 |
| 端口（`tm_*` 24 个符号） | **空**。这就是本文件的 24 行，需飞控方/移植方实现 |
| 构建 | `build/Makefile`：`syntax` / `check-port` / `scan` / `lib` 四个目标，工具链可覆盖 |

一句话：**适配层是"骨架 + 清单"，不是"实现"**。上机第一天只需盯着 `nm -u plat_tm.o` 那 24 个符号，函数体里写什么由飞控方的 OS 决定。

---

## 二、24 个符号 = 24 条待确认

| # | 符号 | 组 | 需要飞控方给的事实 | 我方建议默认 | 卡住什么 |
|---:|---|---|---|---|---|
| 1 | `tm_time_us` | 时间 | 单调微秒的时基来源、分辨率、回绕周期 | OS 单调时钟；1 µs、≥60 s 不回绕 | 心跳预算、5 s 摘要、`pre_err` 判定 |
| 2 | `tm_sleep_ms` | 时间 | 调试任务的延时/让出接口 | 任务延时 1 ms | 调试任务不空转；`stop_req` 1 ms 内生效 |
| 3 | `tm_critical_enter` | 临界区 | 关中断还是关调度、能否嵌套 | 关调度（保护 R1/R2 多字写） | 交换区一致性（Q-31） |
| 4 | `tm_critical_exit` | 临界区 | 与 enter 的配对语义 | 与 enter 配对、不支持嵌套 | 同上 |
| 5 | `tm_barrier_dmb` | 屏障 | 数据内存屏障的指令/内建（按核） | 先编译器屏障 + 架构屏障 | 心跳写序（Q-33）、开闸顺序（Q-48） |
| 6 | `tm_barrier_isb` | 屏障 | 指令同步屏障（写调试寄存器后必须） | 同 5 | 断点使能后首条指令的可见性 |
| 7 | `tm_nvm_read` | NVM | A/B 区基址、容量、地址算法、空槽怎么表示 | 2 × 8 KB；空槽返回非 0 | 上电择优（0x12 落盘的重载） |
| 8 | `tm_nvm_erase` | NVM | 擦除粒度（页/扇区/整片）与耗时上限 | 按扇区擦 | 0x12 落盘 |
| 9 | `tm_nvm_write` | NVM | 写粒度（字/页）、是否需要解锁 | 按页写 | 同上 |
| 10 | `tm_nvm_commit` | NVM | 提交语义（独立提交？元数据？写即生效？） | 写即生效，返回 0 | 「只认已提交槽」的择优口径 |
| 11 | `tm_nvm_boot_seq` | NVM | 掉电保持的上电计数放哪（独立区/备份寄存器） | 独立 4 B 区 | 上位机「检测到重新上电」判定 |
| 12 | `tm_udp_send` | 网络 | 协议栈发送接口、组播地址/端口绑定方式、阻塞与否 | 非阻塞；组播 `225.0.1.7` + 端口 20001+cpu | 0x13 / 0x14 / 周期回传 |
| 13 | `tm_udp_recv` | 网络 | 收包接口、是否需显式 join、单帧上限 | 非阻塞轮询，`cap >= 1442` | 0x12 / 0x14 收 |
| 14 | `tm_dbg_channel_count` | 断点 | 硬件断点通道数 | 5（与 19b 一致） | 登记数量、状态帧 `bpLimit` |
| 15 | `tm_dbg_set_addr` | 断点 | 地址寄存器的寄存器名与写序 | 先地址、后使能 | 断点登记 |
| 16 | `tm_dbg_enable` | 断点 | 使能位写序、是否需 `isb` | 写后 `isb` | 断点生效 |
| 17 | `tm_dbg_readback` | 断点 | **未使能时能否回读地址** | 支持回读 | 决定 `early_init` ③ 走哪种实现（§2.5 两条路径） |
| 18 | `tm_dbg_disable_all` | 断点 | 紧急全关的写法 | 逐通道清使能 | `pp<0` 路径锁 FAULT 后不再无限重入 |
| 19 | `tm_dbg_install` | 断点 | 异常入口注册方式（OS API / 改向量表）、`frame` 形态 | OS API 优先 | **T-5**：回调能否被调用，整个方案的前提 |
| 20 | `tm_dbg_advance_beyond_bp` | 断点 | 越指令方式（`nop_skip` / 单步重武装 / OS 托管） | 单步重武装 | 命中后能否继续执行（不越指令会死循环） |
| 21 | `tm_exc_get_pc` | 断点 | 异常现场里 PC 的字段与偏移 | 待定义 | 异常入口反查 `pp_id`（PC 入口不用） |
| 22 | `tm_halt` | 故障 | 停机还是复位、是否保留现场 | 停机并保留现场 | Q-29 的 FAULT 落地 |
| 23 | `tm_log` | 日志 | 控制台/调试通道的打印接口 | 串口或调试台 | 现场可观测性（限流已在核心里做） |
| 24 | `tm_panic` | 日志 | 断言失败行为 | 打印 + `tm_halt` | 不可恢复错误的可诊断性 |

> **与方案的偏差说明**：§2.5 写「`platform/tianmai/plat_tm.c` 9 个函数」，那是早期估算（只按 §2.3「不可空」列数了 9 项）。按 `platform.h` 的实际接口，适配层要写 **31 个 `plat_*`**，其中需要外部事实的是 **24 个 `tm_*`**——本表取代那个「9」。
> 已经实现、不需要确认的 7 个：`plat_mem_read/write/premap_range`、`plat_di_gse`、`plat_hook_trace_enter/exit`、`plat_test_pre_delay`。

---

## 三、上机第一天的动作顺序

1. 在端口文件里实现 24 个 `tm_*`（可以先全部返回失败，逐个填）。
2. 去掉 `-DSITDBG_TM_STRICT_PORT`（保留它编译会**故意** `#error`，防止空端口被链进映像）。
3. `mingw32-make -C shared/sitdbg/build check-port` → 符号数应变为 0。
4. 先只跑 `early_init`：不使能断点，验证 NVM 读、`cfg` 解析、`boot_seq`。
5. 再开 `plat_dbgreg_*`，验证「写地址 → 回读 → 使能」这条链。
6. 最后接 `tm_dbg_install`，用 `PP_HIT(0)` 单点验证回调确实被调用（这一步不过，后面都不必谈）。
7. `SITDBG_TM_STRICT_PORT` 重新加回去之前，先在 CI/构建脚本里保留 `syntax` 与 `scan` 两个目标。

---

## 四、可编译的最小端口模板（复制后逐条填）

```c
/* tm_port_impl.c -- 由飞控方实现；只在链接天脉映像时加入工程 */
#include "tm_port.h"
#include "<os-header>.h"          /* 待确认：OS 头文件名 */

uint32_t tm_time_us(void)                 { return 0u; }   /* TODO 1  */
void     tm_sleep_ms(uint32_t ms)         { (void)ms; }    /* TODO 2  */
void     tm_critical_enter(void)          { }              /* TODO 3  */
void     tm_critical_exit(void)           { }              /* TODO 4  */
void     tm_barrier_dmb(void)             { }              /* TODO 5  */
void     tm_barrier_isb(void)             { }              /* TODO 6  */
int      tm_nvm_read(uint8_t s, uint8_t *b, uint32_t c, uint32_t *o)
                                          { (void)s;(void)b;(void)c;(void)o; return -1; }
int      tm_nvm_erase(uint8_t s)          { (void)s; return -1; }
int      tm_nvm_write(uint8_t s, const uint8_t *b, uint32_t l)
                                          { (void)s;(void)b;(void)l; return -1; }
int      tm_nvm_commit(uint8_t s)         { (void)s; return -1; }
int      tm_nvm_boot_seq(uint32_t *o)     { if (o) { *o = 1u; } return -1; }
int      tm_udp_send(const uint8_t *b, uint32_t l) { (void)b;(void)l; return -1; }
int      tm_udp_recv(uint8_t *b, uint32_t c)       { (void)b;(void)c; return 0; }
uint8_t  tm_dbg_channel_count(void)       { return 5u; }
int      tm_dbg_set_addr(uint8_t c, uint32_t a)    { (void)c;(void)a; return -1; }
int      tm_dbg_enable(uint8_t c)         { (void)c; return -1; }
int      tm_dbg_readback(uint8_t c, uint32_t *o)   { (void)c;(void)o; return -1; }
void     tm_dbg_disable_all(void)         { }
int      tm_dbg_install(tm_hook_fn fn, void *ctx)  { (void)fn;(void)ctx; return -1; }
void     tm_dbg_advance_beyond_bp(void *f, uint8_t c) { (void)f;(void)c; }
uint32_t tm_exc_get_pc(void *f)           { (void)f; return 0u; }
void     tm_halt(uint16_t code)           { (void)code; for (;;) { } }
void     tm_log(uint8_t lv, const char *m){ (void)lv;(void)m; }
void     tm_panic(const char *m)          { (void)m; }
```

> 这个模板打印「24 个符号已定义」，能链接；但每个函数都是失败返回，**不能当实现**。它的用途是先把链路打通、再逐个替换。
