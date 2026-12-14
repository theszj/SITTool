# TS19b-3b 执行记录：独立线程 + RX/TX 队列 + pre 延迟注入

> 依据：`TS19-设计评审-真实调试任务与回调.md` v2.12（§2.2 / §2.3 / §2.10.3 / §2.13）、`TS19b-3b-交接提示词.md` §3
> 日期：2026-12-01　执行人：助手（gcc / g++ 自检；MSVC 编译与实机走查由用户执行）
> 结论：**三项范围全部落地**。核心 C 单测 **337/337**、差分 **19059/19059**、旧用例 **369/369** 全部不变；`TsInstance.cpp` 在 `-Wall -Wextra` 下 **0 告警**；`sitdbg_core.vcxproj` / `UMSim_Convert.vcxproj` **一行未动**（未新增文件）。

---

## 一、结论摘要

| 项 | 结果 |
|---|---|
| 修改文件 | `TsInstance.h`（471 → 504，+33）、`TsInstance.cpp`（2888 → 3207，+319）、`shared/sitdbg/src/pre_post.c`（+8，其中代码 1 行）、`main.cpp`（1 行提示文本）；**现场问题修复**另改 `sitdbg_ctx.h` / `nvm.c` / `cfg_recv.c` / `cmd.c`（见 §八） |
| 新增函数 | `coreTaskStart` / `coreTaskStop` / `coreRxPush` / `coreRxPop` / `coreTxPush` / `coreTxPop` / `coreTxDrain`（7 个）+ 匿名命名空间 `CoreTaskThread` |
| 核心改动 | 仅 `pre_segment()` 末尾 1 行 `plat_test_pre_delay(ctx->init.plat_user);` |
| 工程文件 | 未改（无新文件、无新 moc 目标） |
| 严格告警 | `gcc -std=c99 -Wall -Wextra -pedantic`：**0**；`g++ -Wall -Wextra`（本文件）：**0** |
| 核心回归 | C 单测 **337/337**；差分 **19059/19059** |
| 旧用例 | ts08~ts16：**369 PASS / 0 FAIL**（本次实跑，逐条计数见 §三） |
| 待用户验证 | `--debug-task-thread` 实跑四条判据（§六） |

---

## 二、做了什么

### 2.1 独立线程模式（`--debug-task-thread`）

| 落点 | 内容 |
|---|---|
| `TsInstance.cpp:69` | 匿名命名空间内 `class CoreTaskThread : public QThread`，`run()` 只做 `sitdbg_task_main(m_ctx)`。**不带 Q_OBJECT**，因此没有新增 moc 目标，工程文件不动 |
| `TsInstance.cpp:195` | `m_coreThreaded = (m_coreMode && runOptions().debugTaskThread)`；旧引擎 + 该开关 = 不生效（`--legacy-engine` 没有调试任务线程） |
| `TsInstance.cpp:622` | `corePowerOn()` 里 `early_init` 七步（读 NVM / 登记 / pre(1) / 使能）在**实例线程**跑完之后才 `coreTaskStart()`。一条线程只能有一个 poll 者 |
| `TsInstance.cpp:653` | `coreCycle()`：`m_coreThreaded` 为真时**不再**调 `sitdbg_task_poll`，只推 `m_law.step(cycle, m_mem, true)`。钩子回调仍在本线程执行，这正是要验证的形态 |
| `TsInstance.cpp:1461` | `onThreadStopped()` 第一句 `coreTaskStop()`：调试线程还在用 `m_mem` / `m_coreNvm` / `ctx`，必须早于拆 socket |
| `TsInstance.cpp:218` | 析构 `stop()` 之后再兜底 `coreTaskStop()`；顺序固定为 **停线程 → unbind → delete ctx** |
| `TsInstance.cpp:518` | 再次上电的保护：`corePowerOn` 在 `memset(m_core)` **之前** `coreTaskStop()`；若 join 失败（`m_coreThread != NULL`）则**直接放弃这次上电**并落日志 —— 在另一个线程脚下清零 `ctx` 是 UB，宁可不做 |

停止语义：`sitdbg_task_request_stop` → `QThread::wait(3000)` → `delete`。正常一步 ≤ `pre` 忙等（最大 20 ms），秒级余量足够；超时不 `terminate`（会留下持锁状态），而是保留线程与 `ctx`、只落一行 `thread: 调试任务 3 s 未退出`。

### 2.2 RX / TX 队列（Q-18 / Q-50）

**为什么必须存在**：一旦有两条线程，`ctx` 里就有两份"只属于一条线程"的状态，谁越界谁就制造一个不崩但错的缺陷。

| 状态 | 归属 | 越界的后果 |
|---|---|---|
| `ctx->task.frag_rx` / `pkt_seq` / `status_mode` / `txbuf` | 调试线程 | Qt 线程直接调 `sitdbg_on_udp_rx` → 0x12 六片被两条线程各写一半 → 整包校验必失败 → 现场表现仍然是**「分片确认超时」**（3a §8~§9 刚踩过的那条路） |
| `QUdpSocket`（`writeDatagram` 必须在所属线程调用） | 实例线程 | 核心线程直接发 → 跨线程操作 socket |
| `ctx->r1`（`cycle_counter` / `hit_bitmap` / `go_released`） | 两条线程按协议共享 | 本就是交换区，读写都带 `SITDBG_RD/WR`，不需要队列 |

所以字节只走环，不共享指针：

| 环 | 生产者 | 消费者 | 容量 | 溢出 |
|---|---|---|---|---|
| RX | 实例线程（`handleDatagram`，**只放核心命令**） | 调试线程（`udp_pump` → `plat_udp_recv` → `coreRxPop`） | 16 帧 × 1600 B | 计入 `rxdrop`，丢新帧、不覆盖已排队命令，限流日志 |
| TX | 调试线程（`tx_send_raw` → `plat_udp_send` → `coreTxPush`） | 实例线程（`onTick` → `coreTxDrain` → `sendBytes`） | 16 帧 × 1600 B | 返回 `-1`，核心按 `tx_drop` 计数 |

实现选择：**单生产者 · 单消费者环，原子游标、零锁**（`std::atomic` + acquire/release，先写帧数据后推游标）。不用 `QMutex` 的理由是停止路径：一旦线程被强杀在临界区，队列锁就永久留在锁定态，`onTick` 会跟着卡死；SPSC 环没有这个失效模式，也顺带满足"钩子路径零锁"的口径（虽然环本身不在钩子里）。

| 落点 | 内容 |
|---|---|
| `TsInstance.cpp:1628` | `handleDatagram`：`m_coreThreaded` 时只 `coreRxPush` + 一行 `core_diag`（`queued/q/rxdrop/txdrop`），**不碰** `sitdbg_on_udp_rx`，也不反读 `m_core->txbuf` |
| `TsInstance.cpp:1006` | `coreUdpSend`：独立线程 → 入 TX 环（核心线程永不碰 socket）；同线程 → 仍是原来的直发 |
| `TsInstance.cpp:1024` | `coreUdpRecv`：同线程恒返回 0（队列不用）；独立线程 → `coreRxPop` |
| `TsInstance.cpp:2443` | `onTick` 开头 `coreTxDrain()`，位置在"暂停/停机"两个提前返回**之前** —— 冻结周期时 0x13 回执与状态帧仍然发得出去 |
| `TsInstance.cpp:1239` | `coreTxDrain`：每 tick 最多一轮 16 帧；遇到 `0x13` 就地解出 `ackResult/ackFrag` 落 `core_diag.log`（`BUSY` 另加一行操作提示）—— 独立线程下 Qt 线程拿不到 `txbuf`，这是**唯一**能区分 `result=5` 与整包回执 `0xFFFF` 的现场证据 |

队列健康度可在 `core_diag.log` 的 5 s `summary` 行看：`q=<rx 待处理>/<tx 待发> drop=<rxdrop>/<txdrop>`。

### 2.3 pre 延迟注入（核心唯一改动）

`shared/sitdbg/src/pre_post.c:134`，**一行代码 + 6 行说明**，位置：`if (next_go != 0) { R3 目标值/shadow、R4 参数 }` 整块**之后**、`if (SITDBG_RD(ctx->r1.cycle_counter) >= k) ++pre_err;` **之前**。

```c
    plat_test_pre_delay(ctx->init.plat_user);
```

放这个位置是唯一有意义的：延伸到"R3/R4 已装好"与"迟到判定"之间，忙等期间控制律才有机会越过 `k+1`，`pre_err` 才会增；放到检查之后或函数之外，这条判据永远造不出来。测试槽（`plat_user == NULL`）走 `plat_pc.c` 的空实现，因此 337 条单测与 19059 项对拍一行不变。

### 2.4 连带小改

| 落点 | 内容 | 原因 |
|---|---|---|
| `corePowerOn`（`memset` 之后） | 清空 RX/TX 两个环 | 停机期间积下的旧 0x12 分片/旧 0x13 回执再发出去，只会让上位机状态机对不上号 |
| `coreLogSummary` | 5 s `summary` 行加 `q=` / `drop=` | 队列满在界面上是"偶发丢命令"，没有这两个数就只能靠猜 |
| `main.cpp:97` | 启动提示改为 `debug task runs in its own thread (core engine only)` | 原文本写"lands in 19b-3b, same-thread for now"，本步之后已不成立（只改 ASCII，未动文件中既有的乱码字节） |

---

## 三、怎么验证的

### 3.1 核心回归（核心改过 1 行，必须全跑）

```bash
gcc -x c -std=c99 -Wall -Wextra -pedantic -I shared/sitdbg/include -I shared/sitdbg/platform \
    -I shared/proto -o t.exe shared/sitdbg/tests/ts19_core_test.c shared/sitdbg/src/*.c \
    shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c
./t.exe                      -> TESTS: 337/337        (0 告警)

g++ -std=c++11 -Wall -Wextra -I UMSim_Convert/TargetSim -I shared/proto \
    -I shared/sitdbg/include -I shared/sitdbg/platform -o t2.exe \
    shared/sitdbg/tests/ts19_core_test.cpp shared/sitdbg/src/*.c \
    shared/sitdbg/platform/pc/plat_pc.c UMSim_Convert/TargetSim/{TsRuntime,TsRuntimeConfig,TsNvm,\
    TsFaults,TsSampling,TsWriteback,TsWave,TsMemory,TsProtocol,TsStatus}.cpp shared/proto/crc16.c
./t2.exe                     -> DIFF TESTS: 19059/19059
```

### 3.2 旧用例 369（按各自文件头的命令编译，本次实跑）

| 用例 | PASS | FAIL | 用例 | PASS | FAIL |
|---|---:|---:|---|---:|---:|
| ts08 采集 | 62 | 0 | ts13 构型 | 28 | 0 |
| ts09 写回 | 47 | 0 | ts14 固化 | 37 | 0 |
| ts10 注入 | 41 | 0 | ts15 DI | 55 | 0 |
| ts11 组帧 | 28 | 0 | ts16 故障 | 36 | 0 |
| ts12 状态机 | 35 | 0 | **合计** | **369** | **0** |

结构上也成立：这 9 个程序只编 `Ts*` + `crc16`，**不含**本次改动的任何文件（`grep -l "sitdbg\|pre_post" tools/*.cpp` 零命中）。

### 3.3 宿主侧（不能 MSVC，用 g++ 做到的最强手段）

```bash
g++ -c -std=c++11 -fpermissive -Wall -Wextra -DUNICODE -D_UNICODE -DQT_DLL \
    -DQT_CORE_LIB -DQT_NETWORK_LIB -DQT_WIDGETS_LIB -DQT_GUI_LIB \
    -I<Qt>/include{,/QtCore,/QtNetwork,/QtWidgets,/QtGui} \
    -I UMSim_Convert -I UMSim_Convert/TargetSim -I shared/proto \
    -o TsInstance.o UMSim_Convert/TargetSim/TsInstance.cpp
```

| 判据 | 结果 |
|---|---|
| 编译 | 退出码 0；`TsInstance.cpp` / `TsInstance.h` 自身 **0 告警**（Qt 第三方头告警不计） |
| 新符号已定义 | `nm` 见 `coreTaskStart/coreTaskStop/coreRxPush/coreRxPop/coreTxPush/coreTxPop/coreTxDrain` 七个 `T` |
| 核心符号为 C 链接 | `nm -u` 见 `sitdbg_task_main` / `sitdbg_task_request_stop` / `plat_pc_bind` 等**未修饰名**（不是 C++ mangled） |
| 编码三查 | `TsInstance.h/.cpp`：UTF-8 **带 BOM** + 全 CRLF（bare LF = 0）；`pre_post.c`：ASCII、无 BOM、全 CRLF；`main.cpp` 未改编码（仍无 BOM、CRLF、原有乱码字节原样） |

---

## 四、偏离方案的地方

**无实质偏离。** 以下 5 条是方案没写死、由本步选定的实现细节，均已按用户确认执行：

| # | 选择 | 原因 |
|---:|---|---|
| 1 | 环用**原子游标 SPSC**，不用 `QMutex` | 强杀/超时路径下互斥量可能永久留锁，把 `onTick` 一起拖死；SPSC 无此失效模式 |
| 2 | `coreTaskStart()` 放在 `corePowerOn()` 内（而不是 `onThreadStarted`） | 上电与起线程一一对应：手动"上电"也能重启调试任务，只需要牢记一个顺序 |
| 3 | 暂停时**不停**调试线程 | 用户已定（方案 A）：`0x14` 在暂停期间仍要能答；代价是 `missed_cycles` 会涨（§五-1） |
| 4 | `0x13` 诊断改为"排空 TX 环时解帧" | 独立线程下 Qt 线程不能反读 `txbuf`；解帧得到的是同一组字段，`core_diag.log` 观感不变 |
| 5 | 关闭 `pre` 延迟的**同线程**判据 | 用户已定：判据 ② 一律两个开关一起跑；同线程下忙等堵死唯一线程，`pre_err` 在数学上不可能出现（§五-5） |

---

## 五、已知限制与风险（都不是本步能"修好"的，写清以便走查时不误判）

| # | 现象 | 结论 / 处置 |
|---:|---|---|
| 1 | 独立线程下按"暂停"：`r1.missed_cycles` 约 **+50/秒** | `check_beat` 每 `wait_budget`(20 ms) 超时一次，`degrade_on_missed` 只计数不加日志。属"暂停期间没有新拍"的必然结果；判据不看 `missed`，看 `pre/post/hook` |
| 2 | 宿主内存是 `std::map`，钩子路径禁止加锁 | 上电 `premapRange` 已覆盖配置涉及的全部地址，运行期读写只触及**已存在**的页，不改容器结构。若配置指向未预映射地址，理论上存在与调试线程并发插入节点的竞态 —— 属仿真内存的已知限制（实机没有页表这回事），不改 `TsMemory` |
| 3 | join 超时的处置是"拒绝上电 / 整体泄漏" | 只在宿主回调卡死 >3 s 时才可能；比"清零别人正在用的 ctx"安全 |
| 4 | `sitdbg_cmd_soft_reset`（0x03 / DI RESET）会从实例线程写 `ctx->task.self_cycle/expected_cycle` | 两个 32 位对齐字的良性竞态；即便漏写，下一次心跳 `c != self_cycle` 也会自行重新同步。核心 API 不在本步改动范围，故只记录 |
| 5 | 同线程 + `--pre-delay-us` 造不出 `pre_err` | 忙等把唯一线程堵住，控制律无法越过 `k+1`，回到检查点时计数器仍是 `k`。**判据 ② 必须 `--debug-task-thread --pre-delay-us=20000` 一起带**（交接提示词 §3.2 已按此口径确认） |
| 6 | 内存占用 | 每实例 2 × 16 × 1600 B ≈ 51 KB，6 实例 ≈ 307 KB（外加 `sitdbg_ctx` 约 53 KB/实例，3a 已有） |

---

## 六、请你走查（照着点就行）

### 6.0 先看三个位置

| 东西 | 位置 |
|---|---|
| 程序 | `E:\Project\VS_Project\SITTool\x64\Debug\UMSim_Convert\UMSim_Convert.exe`（必须在 **MSVC 重新编译通过** 之后才有效） |
| 核心现场日志 | `E:\Project\VS_Project\SITTool\x64\Debug\UMSim_Convert\nvm\cpu<N>_core\core_diag.log`（N = 0~5；FCC1CPU1 是 `cpu0`） |
| 配套动作 | 仿真器面板「停止 / 上电」按钮 + 上位机「下发配置」；**下发前必须先点停止**（Q-06 门禁，3a §8.5） |

`core_diag.log` 用记事本打开即可，末尾是新的。它每分钟最多长 1 MB，超过会自动截断重开。

### 6.1 第①条：默认同线程（确认"没被改坏"）

1. 双击 exe（**不带任何参数**）。
2. 面板 FCC1CPU1：先「停止」→ 上位机「下发配置」→ 再「上电」。
3. 打开 `nvm\cpu0_core\core_diag.log`，末尾应出现（数值随配置/时间变，格式一字不差）：

```
15:03:18.657 boot: engine=core cpu=0 bp=5 nvmOpen=1
15:03:18.660 boot: early_init rc=0 state=3 loaded=1 reg=0x000f
15:03:18.661 boot: cfg seq=1796116094 smp=8 rej=0 grp=1 writes=1 waves=1
15:03:20.825 summary cyc=216 pre=217 post=216 hook=216/216/216/216/0 act=61/101/1728 blocked=0 run=1 paused=0 hostcyc=216 q=0/0 drop=0/0 pre_err=0 smp=8 rej=0 grp=1
```

| 看什么 | 合格的样子 |
|---|---|
| `pre` 与 `post` | **pre = post + 1**（217 = 216+1） |
| `hook=` 五个数 | 已登记的点各自**等于 `cyc`**；没登记的位置是 0（上面配置只登记 4 点，第 5 个是 0） |
| `q=` / `drop=` | 都应是 0（队列没积压、没丢） |
| `smp=` / `rej=` / `grp=` | `smp` = 本机有效采集条数，`rej` = 因 `cpuId≠本机` 被剔除的条数，`grp` = 回传组数。**`smp=0` 或 `grp=0` 就意味着这台不发任何数据帧**（见 §八） |
| `thread:` 行 | **不该有** —— 同线程模式本来就不起线程，这是正确行为，不是漏了 |

> 与 3a 的可见差别是 summary 行尾多了 `q/drop/pre_err/smp/rej/grp` 六项，以及新的一行 `boot: cfg …`；其它应与 3a 那次走查一模一样。

### 6.2 第②条：独立线程 + 故意让 pre 迟到

1. 开一个 cmd，进目录后带两个开关启动：

```bat
cd /d E:\Project\VS_Project\SITTool\x64\Debug\UMSim_Convert
UMSim_Convert.exe --debug-task-thread --pre-delay-us=20000
```

2. 同样：面板「停止」→ 上位机「下发」→ 面板「上电」。
3. 看 `core_diag.log`：

```
16:10:02.101 thread: 调试任务独立线程已启动（cpu=0）
16:10:02.104 boot: engine=core cpu=0 bp=5 nvmOpen=1
16:10:02.110 boot: early_init rc=0 state=3 loaded=1 reg=0x000f
16:10:02.111 boot: cfg seq=1796116094 smp=8 rej=0 grp=1 writes=1 waves=1
16:10:07.120 summary cyc=98 pre=99 post=98 hook=98/98/98/98/0 act=.. blocked=0 run=1 paused=0 hostcyc=98 q=0/0 drop=0/0 pre_err=96 smp=8 rej=0 grp=1
```

| 看什么 | 合格的样子 | 不合格说明 |
|---|---|---|
| 第一行 | `thread: 调试任务独立线程已启动（cpu=0）` | 没有这行 → 参数没被识别（必须是两个连字符 `--`，不能用 `/`） |
| `pre_err=` | **非 0**，且接近 `cyc`（每拍都迟到） | 一直是 0 → 要么没带 `--pre-delay-us`，要么没带 `--debug-task-thread`（同线程下这条判据**数学上不可能**成立，见 §五-5） |
| `pre / post / hook` | 仍满足 `pre = post + 1`、`hook[i] = cycles` | 说明"迟到"只影响计数，不破坏对齐 —— 这正是要证明的 |
| `cyc` 增长速度 | 仍约 **100/秒**（10 ms 周期没被拖慢） | 若明显变慢，说明延迟落在了实例线程上（那是同线程模式的特征） |
| 上位机状态帧 | `flags` 出现 **0x10**（PRE_ERR 位） | 上位机界面若只看文字，可对照 `proto_def.h:331` 的位定义 |

补充说明（免得误判为故障）：20 ms 的忙等 > 10 ms 周期，所以调试线程每拍都会"晚到"，`check_beat` 也会周期性超时 → `r1.missed_cycles` 会跟着涨。**这是本判据的预期现象**，判据只看 `pre_err` 与 `pre/post/hook` 的对齐。

### 6.3 第③条：独立线程下 0x12 / 0x14 仍通（验证两个队列）

```bat
UMSim_Convert.exe --debug-task-thread
```

1. 面板「停止」（核心进 STOP，下发门禁才开）。
2. 上位机「下发配置」。`core_diag.log` 应出现**两行一对**：

```
16:20:11.402 [core] rx cmd=0x12 len=280 cpu=0 queued=1 q=0 rxdrop=0 txdrop=0
16:20:11.405 [core] tx cmd=0x13 ackResult=0 ackFrag=0xffff
```

3. 面板「上电」。上位机应显示「配置已生效」，`summary` 的 `cyc` 持续增长，`q=0/0`。

| 看到 | 说明 |
|---|---|
| `queued=1` + `tx cmd=0x13 ackResult=0` | RX 进队、核心处理、ACK 出队回发，三跳全通 ✅ |
| `queued=1` 但**没有** `tx cmd=0x13` 行 | 核心收下了但回执没到 socket：看 `txdrop` 是否在涨（实例线程没排空 → tick 停了 / bind 失败） |
| `queued=0` | RX 环满（`rxdrop` 会涨）：说明调试线程没在取，查有没有 `thread: 3 s 未退出` |
| `ackResult=5` | 不是队列问题，是**在 RUN 态下发**被门禁拒了：先点「停止」再来（3a §8.4） |
| `q=` 长期大于 0 且持续变大 | 调试线程卡住（同上） |

`0x14` 也顺手看一下：上位机状态页周期在跳、`boot` 只在**面板上电**时 +1（真上电），不下发就会看到 `boot` 不变而 `seq` 变 —— 这是核心与宿主口径已经统一的表现（3a §10）。

### 6.4 第④条：回退

```bat
UMSim_Convert.exe --legacy-engine
```

界面日志里**不应**出现「核心：sitdbg 19a-3 …（引擎 core，…）」这一行；启动日志属旧链路，0x14 由宿主自己发。旧 369 条用例不经过宿主，回退与它们无关。

### 6.5 判据汇总

| 判据 | 预期 | 看哪儿 |
|---|---|---|
| 默认同线程不变 | 337/337、19059/19059、369/369 | §三（助手已跑） |
| 独立线程 `pre = post + 1`、`hook[i] = cycles` | 成立 | 6.2 的 `summary` 行 |
| `--pre-delay-us=20000` 造出 `pre_err > 0` 且状态帧上报 | 成立 | 6.2（`pre_err=` + flags 0x10） |
| 独立线程下 `0x12` / `0x14` 仍通 | 成立 | 6.3 的两行一对 |
| 钩子路径零锁 / 零 IO / 零分配 | `hook_inflight` = 0 | 钩子栈里只有 `plat_mem_*` / `plat_dmb`，无 `logText` / `QFile` |
| `--legacy-engine` 可回退 | 369 不受影响 | 6.4 |


---

## 七、下一步

| 序 | 事项 | 谁 |
|---:|---|---|
| 1 | 按 §六 走查 4 条，回填结果 | 用户 |
| 2 | 走查通过后进 **19c（天脉移植与构建骨架）** | 助手 + 用户交叉编译 |
| 3 | 默认线程模型：19b 按 §2.13.4-A（默认同线程），**19e 前改回独立线程并同步 ADR** —— 改动量是一行（`m_coreThreaded` 的默认值） | 用户定时间点 |

> 注意：`--debug-task-thread` 与 `--legacy-engine` 同时给时，独立线程**不生效**（旧链路没有调试任务线程）。这是有意为之，不报错。

---

## 八、现场问题（2026-12-01 17:08）：FCC3CPU1 无回传数据

> 现象：走查第 ② 条（`--debug-task-thread --pre-delay-us=20000`）跑两次，FCC3CPU1（cpu4）始终收不到数据帧，其余 CPU 正常。
> 结论：**与独立线程无关，是核心里 4 个文件级 `static` 缓冲被 6 个实例共用所致** —— 一次 6 台同时下发，把 CPU0 的配置字节写进了 cpu4 的槽。属 **P0**（静默写坏 NVM）。

### 8.1 直接原因：cpu4 加载了 CPU0 的配置，8 条采集被 cpuId 过滤器全部剔除

| 证据 | 数据 |
|---|---|
| cpu4 的 B 槽与 cpu0 的 A 槽**字节完全相同** | 254 B，md5 均 `299c2d0168393ba2`，mtime 同为 `17:08:14` |
| 用 cpu_id=4 解析 cpu4_B | `seq=1796116094 points=4 **samples=0 (rej=8)** writes=1 waves=1` |
| 同一文件用 cpu_id=0 解析 | `samples=8 rej=0` → 它不是坏块，是 **CPU0 的**配置 |
| cpu4 自己的 A 槽（gen=10，17:03:16） | `samples=8 rej=0` —— 17:03 那次下发是对的 |
| 择优 | gen 11 > gen 10 → 核心选了 B → 采用 CPU0 的配置 |
| 后果链 | `samples=0` → `disp.group_cnt=0` → `tx_build_frame()` 返回 0 → **不发任何数据帧**（TS11 判据 G「无组表 → 不发帧」），0x14 状态帧照发，所以上位机看到"在线但没数" |

`cfg.sample_rejected` 这个计数器原本只累加、从不外露，现场只能靠猜。本步已补上（见 8.4）。

### 8.2 根因：`static` 缓冲跨实例共用

| 文件 | 缓冲 | 谁在用 |
|---|---|---|
| `nvm.c:19-20` | `s_stage` / `s_check`（各 16 + 8192 B） | 每次 0x12 提交 |
| `cmd.c:24` | `s_rx`（1600 B） | 每次 `udp_pump` 收包 |
| `cfg_recv.c:36` | `s_cfg_backup`（`sitdbg_cfg_t`，约 2.4 KB） | 每次 0x12 末尾校验 |

`nvm_commit_blob()` 的写入是**多步**的，任何一步被别人插入就会串：

```
hdr_write(s_stage, h)                    // ① 我的槽头
memcpy(s_stage+16, blob, len)            // ② 我的负载
plat_nvm_erase_slot(...)                 // ③ 擦槽（文件系统，毫秒级）
plat_nvm_write_slot(..., s_stage, total) // ④ 落盘（此时 s_stage 可能已是别人的）
read back → memcmp(s_check, s_stage)     // ⑤ 回读校验（s_check 也可能已被别人改写）
```

现场日志证明"6 台同时提交"确实发生：17:08:14.172~.182 六台各收到一条 0x12（同一次下发），.197~.212 六条回执。于是：

| 现象 | 是哪一步串了 |
|---|---|
| cpu4_B = cpu0_A 全等 | ④ 写盘时 `s_stage` 已被 cpu0 覆盖（两者长度都是 238 B，完全看不出异常） |
| cpu1/3/5 的 A 槽 = 106 B，但槽头写着 `blob_len=238` | ① 与 ② 之间被插入：**槽头是别人（gen=11/238 B）的，负载是自己的（90 B）**，落盘长度取了自己的 106 → 头体不一致 |
| cpu1/3/5 因此解析 `err=5`，静默退回 B 槽的老配置（gen=2、seq …795、3 点 2 采集） | 择优时坏槽被跳过（行为正确），但**用户看到的是"配置没生效"** |
| cpu2 第一次回执 `ackResult=1`（CRC），重发才 0 | ⑤ 回读校验/暂存被并发改写 |

> 这不是 3b 新引入的：3a 的六实例同样共用这些缓冲。但 3a 是"每个实例的 Qt 线程各自处理 0x12"，3b 之后是**六条 poll 线程真正同时**提交，竞争窗口从"偶尔"变成"基本必中"。6 台一起下发必然踩到。

### 8.3 影响面（不止 cpu4）

| 实例 | A 槽 | B 槽 | 实际运行 |
|---|---|---|---|
| cpu0 | 正确（gen 11） | 旧（gen 10） | 正常 |
| cpu1 | **坏**（头 238 / 体 90） | 旧（gen 2） | 跑旧配置，只有 2 条采集 |
| cpu2 | 正确（gen 12） | 旧（gen 11） | 正常 |
| cpu3 | **坏**（同 cpu1） | 旧（gen 2） | 跑旧配置 |
| cpu4 | 正确（gen 10） | **CPU0 的配置**（gen 11） | **0 条采集，无回传** |
| cpu5 | **坏**（头 238 / 体 90） | 旧（gen 2） | 跑旧配置 |

也就是说：这次走查里"只有 FCC3CPU1 没数据"是显性症状，cpu1/3/5 其实也悄悄退回了旧配置（数据在动，但内容是老的）。

### 8.4 已做的（本步范围内，宿主侧）

| 项 | 内容 |
|---|---|
| `boot:` 新增一行 | `boot: cfg seq=.. smp=.. rej=.. grp=.. writes=.. waves=..` —— 上电即暴露"本机有效采集 0 条、被过滤 N 条" |
| 启动告警 | `loaded && smp==0` 时直接喊：`本机配置里 0 条采集（被 cpuId 过滤 N 条）→ 不会产生任何回传数据帧` |
| `summary` 行 | 追加 `pre_err=` / `smp=` / `rej=` / `grp=`（原先 `pre_err` 只在 1 s 的界面日志里，日志文件看不到，属本文档 §6.2 的描述错误，已一并改正） |
| 缓存而非直读 | 配置画像在 `corePowerOn` 里读一次存成员：0x12 提交期间核心会临时改写 `ctx->cfg`，实例线程就地读会拿到半截数字 |

### 8.5 修复（方案 A，2026-12-01 17:30，用户已批准）

原则：**核心零共享可变状态，一实例一份暂存**。

| 文件 | 改动 | 尺寸 |
|---|---|---|
| `sitdbg_ctx.h` | 新增 `nvm_stage` / `nvm_check` / `cfg_backup` 三个字段；`SITDBG_CTX_NVM_STAGE = 16 + SIT_CFG_MAX_LEN`（`SITDBG_NVM_HDR_LEN` 在 `sitdbg_nvm.h` 里，而该头反过来包含本头，不能互引，故此处写字面 16，由 `nvm.c` 编译期断言两者一致） | `sizeof(sitdbg_ctx_t)` **53288 → 93472（+40184）** |
| `nvm.c` | 删掉两个 `static`，全部改走 `ctx->nvm_stage` / `ctx->nvm_check`；新增 `nvm_hdr_len_matches_ctx` 断言 | 2 × 8208 |
| `cfg_recv.c` | 删掉 `static s_cfg_backup`，改 `ctx->cfg_backup` | 23768 |
| `cmd.c` | 删掉 `static s_rx[1600]`，改 `udp_pump()` 内**栈局部** `rx[1600]` | 1.6 KB 栈 |

> **更正我先前的估算**：`s_cfg_backup` 不是 2.4 KB 而是 **23768 B**（`samples[1024]` 占 16 KB），栈局部放不下、也不能放，所以它只能进 `ctx`。这也是本步 ctx 从 +16.4 KB 变成 +40.2 KB 的原因。
> 6 实例合计约 561 KB 堆（`TsInstance` 用 `new` 分配）。**天脉侧 .bss 单实例 93472 B，超出方案 Q-52 记的「52~55 KB/实例」**：需要一条 v2.13 修订把 §2.12 的静态预算改成实测值，或在 19c 用「`cfg_parse_blob` 拆 validate/apply、去掉 23.8 KB 备份」把它压回去——后者是重构，不在本步。**这一条要你拍板**（见 §八末）。

### 8.6 修复后的验证

**离线并发实测**（`tmp_chk/race.c`，六实例 × 400 轮，每轮各自 `nvm_commit_blob`；假宿主在擦槽时 `SwitchToThread()` 把窗口撑开）：

| 版本 | 结果 |
|---|---|
| 修复前（把四个文件复原到 `tmp_chk/old/` 后编译同一测试） | `CORRUPTED`：cpu1/2/3/4 的槽里是**别的实例的配置字节** —— 与 17:08 现场一致 |
| 修复后 | `all slots consistent`（六台 × 400 轮，0 串扰） |
| 检查器自检 | 人为改一个字节后报 `body mismatch`，证明不是"永远通过"的空判据 |

**回归**：

| 项 | 结果 |
|---|---|
| `gcc -std=c99 -Wall -Wextra -pedantic`（15 个编译单元） | **0 告警** |
| C 单测 | **337/337** |
| 差分对拍 | **19059/19059** |
| `TsInstance.cpp`（`g++ -c -Wall -Wextra`） | 0 告警 |
| 旧用例 369 | 不编核心，与本修复无关 |

### 8.7 现场恢复步骤（必须做，旧文件已经坏了）

**磁盘上的槽内容不会自愈**：cpu1/3/5 的 A 槽头体不一致、cpu4 的 B 槽是 CPU0 的配置，都要清掉重来。

1. 重编（核心静态库 + `UMSim_Convert`）。
2. 各实例点「清 NVM」（或删掉 `x64\Debug\UMSim_Convert\nvm\cpu<N>_core\nvm_*.bin`）。
3. 重新下发 —— **这次可以一次下发 6 台**（并发已修），末片应回 `ackResult=0`。
4. 上电后逐台核对新的 `boot: cfg …` 行：`smp` 必须等于该台配置的采集条数、`rej=0`、`grp>=1`；`summary` 里 `smp/rej/grp` 与之一致。


