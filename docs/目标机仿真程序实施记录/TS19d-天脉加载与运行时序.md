# TS19d 天脉加载与运行时序（提案）

> 依据：`TS19-设计评审-真实调试任务与回调.md` v2.13 §2.5（加载方式）/ §2.6（时序）/ §2.7（钩子布局）/ §2.10.3~2.10.5（任务与回调）/ §2.13（实现口径）
> 日期：2026-12-01　状态：**提案**——凡涉及天脉 OS/工具链的具体事实，一律标「待确认」，不外推。
> 本文只回答四问：**怎么加载 / 什么时候跑 / 5 钩子怎么分派 / 两次上电怎么生效**，最后一节给「哪些结论不能外推」。

---

## 一、四问速答

| 问 | 一句话答案 |
|---|---|
| 怎么加载 | `libsitdbg.a` **链进控制律工程**，生成单一映像；不单独加载、不动态加载。`.bss` 里一份 `static sitdbg_ctx_t g_ctx`（**93.5 KB**，见 §2.12 的 v2.13 更正）。 |
| 什么时候跑 | 两条上下文：**钩子**在控制律线程的异常现场里跑；**调试任务**是一个独立 OS 任务（优先级低于控制律），非阻塞单步轮询 `while(!stop_req) poll()`。 |
| 5 钩子怎么分派 | 一个回调 `sitdbg_hook_entry_pc/exc` → `pp_from_pc()` 反查 → 同一个 `hook_dispatch()` 十步；PP0=entry、PP1/PP3=采集、PP2=写回、PP4=exit。 |
| 两次上电怎么生效 | `0x12` 只写**非活跃槽**，**不改运行中的 `ctx->cfg`**；下电重上电后 `early_init` 按 `nvm_gen` 择优 → 解析 → 登记 → 使能。 |

---

## 二、怎么加载

### 2.1 产物与链接方式

| 项 | 规定 | 依据 |
|---|---|---|
| 产物 | `libsitdbg.a`（14 个核心 `.c` + 1 个平台适配 `.c`） | `build/Makefile:lib` |
| 链接 | 链进控制律工程，与控制律**同版本、同发布**、单一映像 | §2.5 |
| 不做什么 | 不单独加载、不做动态库、不新增分区（平板模式无分区） | §2.5 |
| 依赖 | 只依赖 `<stdint.h> <stddef.h> <string.h>` + `proto_def.h`；`build/Makefile:scan` 可机器校验 | §2.1 规则 1 |

### 2.2 映像内的位置

```
映像
├── .text  控制律 + sitdbg 核心 + 平台适配（随映像，无独立段）
├── .bss   static sitdbg_ctx_t g_ctx;     ≈ 93.5 KB/实例（v2.13 实测）
│          └ 交换区 R0~R5 也在里面（协议布局，见 sitdbg_exchange.h）
└── NVM    A/B 两个槽，由 tm_nvm_* 落到飞控方的存储区（基址/粒度待确认）
```

> **给飞控方报 .bss 的数字用 96 KB**（实测 93472 B）。目标机只有一个实例，所以只有这一份。

### 2.3 调用点：只有三处是「飞控方必须动的地方」

| # | 在哪 | 写什么 |
|---:|---|---|
| 1 | 控制律工程构建脚本 | 加 `libsitdbg.a` + `-I shared/sitdbg/include -I shared/sitdbg/platform` |
| 2 | 控制律源码 | 每个程序点一行 `PP_HIT(id)`（天脉侧宏展开为空；只影响仿真） |
| 3 | 映像入口 / 任务创建处 | 见 §2.4 的三段伪代码 |

### 2.4 端口侧的完整调用序列（伪代码，非真实 API）

```c
static sitdbg_ctx_t g_ctx;              /* .bss，零 malloc */

void app_entry(void)                    /* 映像入口，控制律任务创建之前 */
{
    sitdbg_init_cfg_t ic;
    memset(&ic, 0, sizeof(ic));
    ic.plat_user     = NULL;            /* 天脉侧只有一个实例，不用 BRIDGE */
    ic.cpu_id        = BOARD_CPU_ID;    /* 待确认：本机 CPU 号从哪来 */
    ic.bp_limit      = 5;
    ic.cycle_us      = CONTROL_PERIOD_US;
    ic.spin_ms       = 1;
    ic.wait_budget_ms= 2 * (CONTROL_PERIOD_US / 1000);
    ic.local_point_cnt = 5;
    /* ic.local_points[] = 5 个程序点地址（随控制律 ELF 更新） */

    (void)sitdbg_early_init(&g_ctx, &ic);   /* 七步，见 §五 */

    create_control_law_task();              /* 之后断点立刻会命中 */
    create_debug_task(sitdbg_task_main, &g_ctx);   /* 优先级低于控制律 */
}
```

**这个顺序不能换**：`early_init` 必须在**控制律任务创建之前**完成（§2.5 的硬约束）——登记期间控制律必须未运行，否则登记到一半就有断点开始命中。

---

## 三、什么时候跑

### 3.1 两条上下文，各管一半

| 上下文 | 跑什么 | 代码位置 | 硬约束 |
|---|---|---|---|
| **控制律线程（异常现场）** | `hook_dispatch()`：心跳、GO 闸、动作链、位图 | `hook.c:65-107` | 零分配、零 I/O、零锁等待、零日志；地址反查 ≤16 项 |
| **调试任务** | `task_poll()`：`udp_pump` → 状态周期 → `check_beat` → `post(k)` → `pre(k+1)` → 开闸 | `task.c:182` | 不忙等、不补跑旧拍、每圈限量收包（8 帧） |

调试任务外壳只有 12 行（`task.c:106-117`）：

```c
sitdbg_task_init(ctx);                  /* 只置本地量，不 memset（Q-51） */
while (!ctx->stop_req) {
    if (sitdbg_task_poll(ctx) == 0)     /* 0 = 这圈没有新拍 */
        plat_wait_short(user, ctx->init.spin_ms);   /* 让出 1 ms */
}
```

`sitdbg_task_poll()` 是**纯非阻塞一步**：有拍就走完一整圈，没拍立刻返回 0。天脉上这条 `plat_wait_short` → `tm_sleep_ms(1)`，也就是「调试任务每 1 ms 主动让出一次」，`stop_req` 最迟 1 ms 生效。

### 3.2 一个控制周期内的时序

```
控制律第 k 拍（控制律线程）
  ├─ PP0 entry : done=0 → dmb → 清 hit_bitmap → cycle_counter++      (hook.c:77-82)
  ├─ PP1 采集  ┐
  ├─ PP2 写回  ├─ run_actions()：按 pp_id 查扁平动作表，只碰内存       (hook.c:95)
  ├─ PP3 采集  ┘
  └─ PP4 exit  : dmb → done=1                                        (hook.c:103-106)

调试任务（另一条上下文，随时可能被抢占）
  poll():
    udp_pump(8)            ← 0x12/0x14 等命令，最多 8 帧
    status_periodic_tick() ← 0x14 mode=1 时每 1000 ms 一帧
    check_beat()           ← c→dmb→done→复核 c；0=无拍 1=新拍 2=跳拍 -1=超时
    post(k)                ← 位图 vs expected_mask、组轮转、组帧、发送
    pre(k+1)               ← 算 mask、装 R3 目标值/shadow、装 R4 参数
    开闸                    ← dmb 之后才写 go_released（Q-48）
```

### 3.3 三种线程模型

| 模型 | 谁跑 poll | 用途 | 现状 |
|---|---|---|---|
| **同线程** | 控制律线程自己（`coreCycle` 里调） | 仿真默认、单测确定性 | 19b 起默认 |
| **独立线程** | 单独的线程（`--debug-task-thread`） | 能暴露 `pre` 迟到 | 19b-3b 已实现并实跑 |
| **天脉 OS 任务** | 独立任务（`create_debug_task`） | 交付形态 | **目标形态**；与「独立线程」同构 |

> 默认值何时从「同线程」切到「独立」仍未定：卡在 `tm_dbg_install` 的上下文口径（§七）。**切换成本是一行**（`TsInstance` 的 `m_coreThreaded` 默认值）+ ADR 一条。

### 3.4 三条时序约束（违反就是静默错值）

| # | 约束 | 违反的后果 |
|---:|---|---|
| 1 | `pre(k+1)` 必须早于控制律第 `k+1` 拍 | R3 目标值是 0 就写进控制律（Q-48） |
| 2 | 开闸必须在 `pre` 之后 + `dmb` | 同上，且是间歇性（难复现） |
| 3 | `post(k)` 的期望位图必须属于第 `k` 拍 | 稀疏点（`trigger_cycle=2`）会假报 `INCOMPLETE`（Q-39） |

---

## 四、5 个钩子怎么分派

### 4.1 布局（CPU 只有 5 个通道，已冻结）

| 通道 | 角色 | 谁写 | 说明 |
|---|---|---|---|
| PP0 | **entry** | 控制律线程 | 关闸 → `dmb` → 清位图 → `cycle_counter++`；心跳优先级最高（ADR-5） |
| PP1 | 采集 | 同上 | `samples[].pp_id==1` |
| PP2 | 写回 | 同上 | `writes[].pp_id==2`（区间内写目标值；区间外在 `pre` 恢复 shadow） |
| PP3 | 采集 | 同上 | 第二个采集点 |
| PP4 | **exit** | 同上 | `dmb` → `done=1`；PP4 未登记时按 PP3 收尾 |

### 4.2 两个入口，一个实现

| 入口 | 用于 | 取 pp 的方式 |
|---|---|---|
| `sitdbg_hook_entry_pc(ctx, pp)` | 仿真（`TsControlLaw` 直接调）、`PP_HIT(n)` 宏展开 | 调用方直接给 pp |
| `sitdbg_hook_entry_exc(ctx, frame)` | 天脉异常现场 | `plat_exc_get_pc(frame)` → `pp_from_pc()` 线性反查（≤16 项） |

两者都进同一个 `hook_dispatch()`（`hook.c:65`）：**不存在第二套分派逻辑**。

### 4.3 十步与三条单写者纪律

`hook_dispatch()` 的顺序是冻结的（`hook.c:65-107`）：

1. `pp >= SIT_PP_MAX` → `hook_err++` 直接返回（不碰 flags）
2. 若是 entry：`done=0` → `dmb` → `hit_bitmap=0` → `cycle_counter++`
3. 取 `k`
4. GO 闸未开 → `blocked_hits++` → 跳到尾部（心跳照样推进）
5. 触发条件 `((k-1)%n)==0` 不满足 → 跳到尾部
6. `run_actions()` 失败 → 不置位图位
7. 成功 → 置 `hit_bitmap` 位、`hook_calls[pp]++`
8. 若是 exit：`dmb` → `done=1`
9. 全程不碰 `r1.flags`（由调试任务独占写）
10. 全程不分配、不打印、不加锁

| 单写者 | 谁 | 别的人 |
|---|---|---|
| `cycle_counter` / `cycle_done` | 仅 entry/exit 钩子 | 调试任务只读 |
| `hit_bitmap` | entry 清、动作点置位 | 调试任务只读 |
| `r1.flags` | **仅调试任务** | 钩子只加 `hook_err` 计数 |
| `go_released` | 调试任务（判定→装 R3→dmb→写） | 钩子只读 |

### 4.4 天脉侧怎么装

```
plat_hook_install(user, fn, ctx)      ← 核心调一次（early_init 第 7 步）
   └→ tm_dbg_install(fn, ctx)         ← 适配层转发
        └→ 飞控方实现：注册断点异常处理程序，回调时调 fn(ctx, frame)
```

**待确认（T-5）**：OS 是否允许注册断点异常处理程序；不允许的话整个方案要换形态（改向量表或单步轮询）。

### 4.5 未登记与降级

| 情形 | 行为 |
|---|---|
| 配置里的点在本机地址表找不到 | 不登记，`unreg_mask` 置位，状态帧 `flags` 带 `DEGRADED` |
| 已登记点连续 8 拍该命中却没命中 | 移出活跃集（单向，重上电才恢复），`point_unreg++` |
| `pp<0`（异常入口反查失败） | 关全部通道 + `plat_fault_latch()` + **不越指令**（避免无限重入） |

---

## 五、两次上电怎么生效

### 5.1 为什么要两次

| 阶段 | 发生什么 | 代码 |
|---|---|---|
| 下发 `0x12` | 重组 → 整包校验 → **在 `ctx->cfg` 上试解析后立刻还原** → 写**非活跃槽** → 回读校验 → 提交 | `cfg_recv.c:187-188`、`nvm.c:196-240` |
| 运行中 | `ctx->cfg`（正在跑的配置）**一个字节都没变** | `cfg_recv.c:187-188` 的 save/restore |
| 下电重上电 | `early_init` 按 `nvm_gen` 择优选槽 → 解析 → 登记 → 使能 | `early_init.c:334`、`nvm.c:82` |

**这就是「配置下发不改变当前运行态」的实现方式**：不是靠门禁，是靠写另一个槽 + 上电才读。

### 5.2 上电七步（`early_init.c:319-390`）

| 步 | 动作 | 位置 |
|---:|---|---|
| 1 | `boot_seq+1` → 读 A/B → 择优 → 校验 → 解析 | `:334`、`nvm.c:82` |
| 2 | 清 R0~R5 与 diag（`entry_pp=exit_pp=0xFF`），保留 boot/pick/gen | `:341` |
| 3 | 预映射配置涉及的全部地址 → 三步登记 → 得到 `registeredMask` → 终绑 entry/exit | `:359` |
| 4 | 建分派表 + 组表 + R4 波形常量 | `:363` |
| 5 | `go_mode==auto && autoGoCycle==0` → 置 `go_released=1` | `:368` |
| 6 | `pre_segment(ctx, 1, ...)`（首拍预装） | `:373` |
| 7 | `dmb` → `plat_hook_install` → 统一使能 → `isb` | `:380` |

> 第 6 步必须在第 3/4/5 之后、第 7 步之前：先装 R3/R4 与位图，最后才开断点。反过来就是「第 1 拍写 0」或「首拍假报 INCOMPLETE」。

### 5.3 `boot_seq` 与上位机判定

- `boot_seq` 只在 `early_init` 里 +1（`tm_nvm_boot_seq`），**唯一的调用点**就是上电；
- 上位机只比 `boot_seq` 判定「检测到重新上电」；
- 仿真里「下电重上电」= 面板「上电」按钮（`doPowerOn` → `corePowerOn`）；实机 = 真断电重启（或 DIF_RESET 硬复位）。

---

## 六、仿真/实机边界（哪些结论不能外推）

| 能力 | 仿真能证明 | 仿真里是假的 | 必须实机 |
|---|---|---|---|
| 断点命中 | 位图/计数/动作链正确 | 命中是**函数直接调用**，没有异常现场、没有越指令 | 真实 PC 反查、`nop_skip`/单步重武装、命中延迟 |
| 周期时序 | `pre`/`post`/开闸顺序正确 | 1 ms 定时器 + `QElapsedTimer`，不是硬实时 | 抢占、`pre` 与 law 的真实竞争窗口、抖动 |
| 内存 | 读写宽度/字节序/非对齐路径 | 是 `TsMemory` 页表（PC）或真指针（天脉适配层） | 真变量的对齐、volatile 语义、Cache 一致性 |
| NVM | A/B 择优、两次上电语义 | 是文件 | Flash 擦写寿命、掉电中断、写粒度 |
| 网络 | 帧字节、命令分流 | 本机回环组播 | 真实交换机、丢包、抖动 |
| 钩子零开销 | 调用栈里没有 malloc/lock/log | 可以用 `hook_inflight` 计数近似 | 周期内的实际耗时预算 |

---

## 七、待确认（本文档不能替你回答的部分）

| # | 问题 | 卡住什么 |
|---:|---|---|
| 1 | **`tm_dbg_install` 的上下文**：异常处理程序跑在哪个任务？能否与调试任务并发？ | **默认线程模型的最后一块**（§3.3） |
| 2 | 是否存在「控制律任务创建前」的初始化窗口 | `early_init` 放在哪 |
| 3 | 调试任务的优先级、栈大小、是否静态配置 | 任务创建参数 |
| 4 | 异常现场 `frame` 的布局（PC 偏移） | `tm_exc_get_pc` 的实现 |
| 5 | NVM 基址 / 容量 / 擦写粒度 | 两个槽多大、能不能放 8 KB 配置 |

完整的 24 条符号级清单在 `shared/sitdbg/platform/tianmai/PORT_REQUIREMENTS.md`，本文只列影响**时序与加载**的 5 条。

---

## 八、给现场的一页纸

```
上电
 └─ app_entry()
     ├─ sitdbg_early_init(&g_ctx, &ic)     ← 七步；此刻断点还没使能
     ├─ create_control_law_task()          ← 之后 PP0..PP4 立刻开始命中
     └─ create_debug_task(sitdbg_task_main) ← 优先级更低；每 1 ms 让出一次

运行
 ├─ 控制律线程：PP0 → PP1/PP2/PP3 → PP4（钩子只碰内存与交换区）
 └─ 调试任务 ：收包 → 判心跳 → post(k) → pre(k+1) → 开闸 → 组帧发送

上位机下发配置
 └─ 0x12 → 写「非活跃槽」→ 回执 → **运行态不变**
     └─ 断电重上电 → early_init 择优 → 新配置生效（boot_seq +1）

停止/复位
 ├─ 停止 ：离散量 ATT（实机）/ 面板按钮（仿真）→ 核心进 STOP，门禁打开
 └─ 复位 ：DIF_RESET（实机，硬复位）/ 0x03（仿真软复位，保留 GO）
```
