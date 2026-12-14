# TS19b-3a 执行记录：宿主接线（同线程核心模式）

> 依据：`TS19-设计评审-真实调试任务与回调.md` v2.11（§2.13.1 平台路由 / §2.13.2 NVM 目录 / §2.13.3 默认核心与拍号 / §2.13.4-A 同线程）
> 日期：2026-11-30　执行人：助手（g++ 语法检查 + 核心单测；MSVC 编译与实跑由用户执行）
> 结论：**同线程核心模式已接通**——默认走核心，`--legacy-engine` 回旧链路；上电走 `sitdbg_early_init`，周期 `step(fireHooks=true)` + `sitdbg_task_poll`，UI 计数读快照，0x08~0x11 透传回宿主。独立线程与 `--pre-delay-us` 留 19b-3b。

---

## 一、结论摘要

| 项 | 结果 |
|---|---|
| 修改文件 | 9 个：`TsInstance.h/.cpp`、`TsMemory.h/.cpp`、`TsNvm.h/.cpp`、`TsSimConfig.h/.cpp`、`main.cpp`、`UMSim_Convert.vcxproj` |
| 新增/改动量 | `TsInstance.cpp` +约 420 行（桥 13 个回调 + 上电/周期/发布）；其余合计约 +120 行 |
| 工程 | `UMSim_Convert.vcxproj` 加 `ProjectReference` + 4 处 include 路径（`..\shared\sitdbg\include`、`platform`） |
| 引擎默认 | **core**；`--legacy-engine` 显式回退（§2.13.3-A） |
| 语法自检 | g++ `-fsyntax-only`（Qt 头 + `-fpermissive`）：5 个 `.cpp` 全部 **0 错误** |
| 核心回归 | C 单测 **327/327**；差分 **19059/19059**；旧用例 **369/369**（核心源未改，复跑确认） |
| 未验证 | **MSVC 编译**与**六实例实跑**（助手无 MSVC/无界面） |

---

## 二、做了什么

### 2.1 宿主桥（`TsInstance.cpp`）

| 回调 | 实现 | 关键点 |
|---|---|---|
| `mem_read/write` | `m_mem.readU8/16/32`、`writeU8/16/32` | 只接受 1/2/4 —— 更宽的采样走 `ex_read_multi` 分块（`exchange.c:102`），与 `plat_mem_*` 的 1..4 契约一致 |
| `mem_premap` | `m_mem.premapRange(addr,width)` | 新增：只建页不写值，跨 4 KB 页逐页建（Q-15） |
| `nvm_*` | `m_coreNvm`（`TsNvm` 文件） | 逐字节透明；核心自己拥有 16 B 槽头 |
| `udp_send` | `sendBytes()` | 复用宿主已有的故障注入与 `txDrop` 统计 |
| `udp_recv` | 返回 0 | 同线程模式下报文直接进 `sitdbg_on_udp_rx`，不需要队列（队列属 3b） |
| `log` | `logText()`，前缀 `[core]` / `[core E]` | 只在实例线程调用 |
| `fault_latch` | 记一条日志 | 核心 `pp<0` 路径会关全部通道并锁存 |
| `test_pre_delay` | 按 `--pre-delay-us` 忙等 | 3b 才会产生「pre 迟到」效果，本步只是把通路接好 |

桥表的构造放在 `makeCoreHostOps()`，用函数内 `static` + C++11 线程安全初始化，6 个实例共享同一份只读表。

### 2.2 上电（`corePowerOn`）

| 步 | 动作 | 理由 |
|---:|---|---|
| 1 | `memset(m_core,0)` 复位 ctx | 上电 = RAM 复位；重复上电不能带旧 disp/R3 |
| 2 | `initControlLaw()` | **必须先做**：它会清内存并按 XML 写初值、预热页；若排在 early_init 之后，会把预映射的页清掉 |
| 3 | `coreNvmOpen()`：`<nvmDir>_core` + 一次性迁移 | 见 §四第 1 条 |
| 4 | 填 `sitdbg_init_cfg_t`（cpu/bp_limit/cycle_us/spin/wait_budget/local_points） | `cycle_us` 决定波形步进换算（§2.10.10） |
| 5 | `plat_pc_bind(this, ops)` | 失败（表满）则本实例退回 legacy 并告警 |
| 6 | `sitdbg_early_init()` 七步 | 读 NVM→清区→登记→装表→放行→`pre(1)`→最后使能 |
| 7 | `corePublish()` + 三行日志 | 日志含 `sitdbg_build_tag()`、引擎名、配置来源（§2.13.3 补偿措施） |

旧 `Ts*` 对象（Sampler/WriteBack/Wave/TxStream）在核心模式下**不初始化也不驱动**——它们读 `m_rt`，而核心模式根本不加载 `m_rt`。

### 2.3 周期（`coreCycle`）

```cpp
m_law.step(cycle, m_mem, true);   // fireHooks 恒 true：GO 闸在核心里
sitdbg_task_poll(m_core);         // udp_pump → 状态周期 → 心跳 → post(k) → pre(k+1) → 开闸
```

`cycle` 仍传宿主 0 起算拍号，只喂桩的 `counter/sine` 环境量；**触发与区间一律用核心的 1 起算拍号**（§2.13.3-B）。`pointHookThunk` 在核心模式下只取 `ppId` 调 `sitdbg_hook_entry_pc`，`cycle` 形参弃用。

### 2.4 命令边界（`handleDatagram`）

| 命令 | 处理者 |
|---|---|
| `0x01~0x06 / 0x12 / 0x14` | 核心（`sitdbg_is_core_cmd` 判定 → `sitdbg_on_udp_rx`），宿主不再执行 `handleFrame` |
| `0x08 / 0x09 / 0x10 / 0x11` | **透传**：`is_core_cmd` 返回 0，继续走宿主 `handleFrame`（构型/固化/地址/空间），Q-43 |
| 非法帧 | `parseErrors++`，不回包 |

GO/STOP/RESET 的 UI 与离散量入口（`doGoInternal/doStopInternal/doResetInternal`）在核心模式下转发到 `sitdbg_cmd_go / soft_stop / soft_reset`，再回读快照——否则面板改的是宿主标志、核心不知道。

### 2.5 计数与显示

`corePublish()` 用 `sitdbg_get_snapshot` 填：`hitCount[5]`、`bpUsed`（`registered_mask` 位数）、`rtLoaded`、`goActive`、`unregMask`、`sampleRuns/writeWrites/waveApplied`（映射到核心的 `act_sample/act_write/act_inject`，语义是**动作次数**而非旧对象的成功次数）。

另外每秒一行限流日志，直接给验收用：

```
核心计数：cyc=.. pre=.. post=.. hook=0/1/2/3/4 act(w/i/s)=../../.. blocked=.. skipped=.. pre_err=.. hook_err=..
```

---

## 三、怎么验证的

### 3.1 语法与语义检查（助手可做的最强手段）

```
g++ -fsyntax-only -std=c++11 -fpermissive -w -DUNICODE -D_UNICODE -DQT_DLL \
    -DQT_CORE_LIB -DQT_NETWORK_LIB -DQT_WIDGETS_LIB -DQT_GUI_LIB \
    -I<Qt5.15.2 msvc2015_64>/include{-QtCore,-QtNetwork,-QtWidgets,-QtGui} \
    -IUMSim_Convert -IUMSim_Convert/TargetSim -Ishared/proto <file>.cpp
```

| 文件 | 结果 |
|---|---|
| `TsInstance.cpp` | exit 0，无输出 |
| `TsMemory.cpp` / `TsNvm.cpp` / `TsSimConfig.cpp` | exit 0 |
| `main.cpp` | exit 0（需带 `GeneratedFiles` 与 log4cplus include） |

### 3.2 核心侧回归（核心源本步未改，复跑确认）

| 判据 | 命令 | 结果 |
|---|---|---|
| C 单测 | `gcc -x c -std=c99 -Wall -Wextra -pedantic …` | **TESTS: 327/327**，0 告警 |
| 差分 | `g++ -std=c++11 … ts19_core_test.cpp` + 10 个 `Ts*` | **DIFF TESTS: 19059/19059** |
| 旧用例 | ts08~ts16 | **369 PASS / 0 FAIL** |

### 3.3 工程与编码

| 检查 | 结果 |
|---|---|
| `UMSim_Convert.vcxproj` XML | 可解析；`ProjectReference` 指向 `{7C4F1A62-…}`；4 个配置的 include 均含 `..\shared\sitdbg\include;..\shared\sitdbg\platform` |
| 编码 | 8 个 Qt 源 `UTF-8 BOM + CRLF`；`main.cpp` 保持原有 **无 BOM**（既有 58 个乱码字符未动），新增内容**全 ASCII** |

---

## 四、偏离方案的地方

| # | 偏离 | 原因 | 回写 |
|---:|---|---|---|
| 1 | **NVM 一次性迁移**：`<nvmDir>_core` 两槽皆空且旧目录有槽时，复制旧槽文件 | §2.13.2 只规定「目录分离」，没说升级后旧配置怎么办。不迁移的话，切到核心引擎后必须先重新下发 0x12 才有数据，走查会误判成「核心不工作」。核心能读无头 legacy 槽（`gen=0` 按 seq），复制即可用；复制后两边独立 | 本记录 + `coreNvmOpen` 注释 |
| 2 | `--debug-task-thread` **只解析并告警**，仍跑同线程 | 独立线程要配套 RX/TX 队列（Q-50/Q-18），单独一步做更稳；判据 ⑤（pre 迟到）只能在 3b 验 | 本记录 |
| 3 | 核心模式下 `bpLimit` 运行中变更**不生效**，只记录并提示「下次上电」 | 核心通道数在 `early_init` 登记时定型；硬改会让 `registeredMask` 与已使能通道不一致 | 本记录 |
| 4 | 快照里 `sampleRuns/writeWrites/waveApplied` 映射为**动作次数** | 核心不在快照里区分「尝试/成功」，只暴露 `act_*`；UI 标签不改，但语义需说明 | 本记录 |
| 5 | `main.cpp` 新增内容全 ASCII | 该文件无 BOM 且已有 58 个替换字符；往里加中文会再引入 C4819/乱码风险 | 本记录 |
| 6 | 核心模式下 `flushStatusIfDirty` 与状态定时器不参与 | 0x14 由核心组帧发送，宿主再发就是两套状态帧（内容还会互相矛盾） | 本记录 |

---

## 五、下一步建议与需要你确认的点

**请你做**：

1. VS2015 重新编译（会先编 `sitdbg_core` 再链 `UMSim_Convert`），确认 0 错误。
2. 起 TargetSim，看启动日志三行是否齐全：
   - `核心：<tag>（引擎 core，…_core）`
   - `核心：配置已加载，登记 N 点、槽位 M、组 G；entry=PP0 exit=PP4；GO=已放行|等待放行`
   - 每秒一行 `核心计数：cyc/pre/post/hook…`
3. 走一遍：构型 0x08 → 下发配置 0x12 → 下电重上电（界面“上电”按钮）→ 观察 `cyc` 增长、`hook` 是否 = cyc、`act` 是否增长；再用 `--legacy-engine` 起一次做对照。

**预期现象（第一次跑大概率会遇到）**：

| 现象 | 含义 |
|---|---|
| 启动就 `SAFE_MODE`、`hook` 恒 0 | `_core` 目录没配置且旧目录也没槽 —— 正常，先下发一次 |
| `hook=cyc` 但 `act` 不涨 | GO 没放行：检查配置 `goMode/autoGoCycle`，看日志 GO 那行 |
| `pre` 比 `post` 多 1 | 正常：`pre(1)` 在 early_init（19a-3 已确认） |

**下一步（19b-3b）**：独立线程（`QThread`/`std::thread` 跑 `task_main`）+ RX/TX 队列（Q-50/Q-18）+ `plat_test_pre_delay` 真正插进 `pre_segment`，用来造 pre 迟到并验证判据 ⑤。这一步会动核心的 `pre_post.c`（加一个调用点），需要你确认后再改。

---

## 六、现场问题与修复（2026-12-01）

### 6.1 现象

上位机 调试页 下发配置：

```
[配置] 下发失败：分片确认超时
[异常] CPU 0 | 配置下发超时 | 片/包 1 | 分片确认超时，重发 3 次无确认
```

### 6.2 根因

| # | 事实 | 位置 |
|---:|---|---|
| 1 | 上位机每片携带 **1400 B 数据** + 16 B 分片头 = **1416 B** 帧负载 | `proto_def.h:168` `SIT_FRAG_PAYLOAD_MAX 1400`；`ConfigTransmitter.cpp:135` |
| 2 | 核心解码器对**所有**命令按 `SIT_CMD_FRAME_MAX_PAYLOAD(1400)` 拦，`payload_len > 1400` 直接返回 `-13` | `proto_codec.c` 解码段 |
| 3 | 解码失败 → `cmd_dispatch` 计 `rx_bad` 并返回 → **一个字节都不回** | `cmd.c` `cmd_dispatch` |
| 4 | 宿主在 `handleDatagram` 里把核心命令整段截走，所以旧 `ConfigRx` 也收不到 | `TsInstance.cpp` 分流段 |

`00 §一` 早把「1416 B > 1400」列为**最大风险①**，但 19a 的 0x12 用例只用了约 100 B 分片，所以 337 条以外的真实尺寸直到现场才暴露。

### 6.3 修复

| 文件 | 改动 |
|---|---|
| `shared/proto/proto_def.h` | §13 追加 `SIT_FRAG_HDR_LEN 16`、`SIT_CFG_FRAME_MAX_PAYLOAD (1400 + 16)`；**未改动任何既有取值** |
| `shared/sitdbg/src/proto_codec.c` | 先取命令字，再按命令选上限：`0x12` 用 1416，其余仍 1400 |
| `shared/sitdbg/tests/ts19_core_test.c` | 新增 Q 组 10 条：1416 合法、1417 拒、其它命令 1401 拒 / 1400 过、**整片 1400 B 必须产生 0x13 应答**（端到端，复现原症状） |

### 6.4 验证

| 判据 | 结果 |
|---|---|
| gcc 严格告警 | **0**（15 编译单元） |
| C 单测 | **337/337**（原 327 + 新增 10） |
| 差分对拍 | **19059/19059** |
| 旧用例 | 不涉及核心（只编 `Ts*` + `crc16`），本修复对其零影响 |

### 6.5 修复后的操作次序（重要）

`0x12` 的状态门禁按 Q-06 未改：`RUN / WAIT_GO` 时**末片**回 `result=5 BUSY`。而默认 `autoGoCycle=0`，上电即 RUN，所以**下发前必须先「停止」**：

```
停止（离散量 ATT）→ 下发 0x12（分片 ack 全 OK、末片 result=0）→ 上电 → 看 核心计数
```

若跳过「停止」，现象会从「分片确认超时」变成「末片返回 BUSY」——**这是设计行为，不是新故障**。

---

## 七、现场问题第二轮（2026-12-01 11:08，仍在排查）

### 7.1 已排除

| 假设 | 排除方式 | 结论 |
|---|---|---|
| 修复没编进去 | `proto_codec.c` 10:25 改、`sitdbg_core.lib` 10:57 生成 | 修复**在**二进制里 |
| 核心解码不了 1442 B 的整帧 | 用**宿主自己的** `buildCmdFrameEx` 造 1416 B 负载帧，喂 `parseCmdFrame` → `sitdbg_on_udp_rx` | 宿主解析 `ParseOk`、核心 `ret=0`、回了 38 B `0x13`（`44AA / cmd=13 / magic=4B41 / result=01`） |
| 宿主收包缓冲截断 | `onReadyRead` 按 `pendingDatagramSize()` 动态 resize | 不截断 |
| 0x13 组包字段错位 | 12 B 布局与上位机 `ConfigTxAdapter::onCfgAck` 逐字段对齐 | 无误 |
| 应答发送通道 | 0x14 应答走同一个 `sendBytes`，上位机已收到 | 通道正常 |

### 7.2 现场日志给出的两条硬事实

1. `[状态] 首次收到 0x14（FCC1CPU1）：boot=0 seq=0 周期=0 断点=4/8 状态=运行中`
   —— 核心**已加载配置**（4 个已登记点）、**状态 RUN**，但 `周期=0`、`boot=0`。
   `周期=0` 说明 `sitdbg_task_poll` 没跑起来（`onTick` 没进周期循环或 `runEnabled=false`）；
   `boot=0` 说明 `plat_nvm_inc_boot_seq` 失败或 NVM 未开。
2. 三次下发都在 `片/包 1` 超时，且 **0x14 能通** —— 说明不是网络整体不通。

### 7.3 本轮改动（诊断 + 一处缺陷）

| 项 | 内容 |
|---|---|
| 落盘诊断 | 新增 `coreDiag()`：写 `<nvmDir>_core/core_diag.log`（同时进 UI 面板），>1 MB 自动截断重开 |
| 0x12 逐片记录 | `[core] rx cmd=0x12 len=.. cpu=.. ret=.. tx=..`，`tx` 是本片是否真的产生了应答帧 |
| 前置拦截记录 | 宿主解析失败（len>200）与 CPU 号不符都落一行，用来区分「没到核心」与「核心拒了」 |
| 周期摘要 | 每 5 s 一行 `summary cyc/pre/post/hook/act/blocked/run/paused/hostcyc`，区分「核心没走周期」与「走了没命中」 |
| 启动记录 | `boot: engine=core cpu=.. bp=.. nvmOpen=..` 与 `boot: early_init rc=.. state=.. loaded=.. reg=0x....` |
| **bpLimit 钳位** | 核心只认真实 5 通道：面板给 8 时按 5 报，修掉状态帧 `4/8` 这种上机不存在的口径（练面板 0..16 语义不变） |

### 7.4 下一步

重编后复现一次，读 `<exe目录>/nvm/cpu<N>_core/core_diag.log`：

| 观察到 | 判定 |
|---|---|
| 完全没有 `[core] rx cmd=0x12` | 帧没到核心 → 看有没有 `host-parse FAILED` / `cpu MISMATCH` 行，问题在宿主分流 |
| 有 `rx cmd=0x12 ... ret=-1` | 核心解码仍失败 → 看 `rx_bad` 是否增加，按长度/校验定位 |
| 有 `rx cmd=0x12 ... ret=0 tx=0` | 核心收下但**没组出应答帧** → 查 `cmd_reply_ack` 的 txbuf 容量与 `tx_send_raw` |
| 有 `tx=1` 但上位机仍超时 | 应答发出去了、上位机不认 → 抓包比对字节，重点看 `addr/pkt_no` 字段 |

---

## 八、根因（2026-12-01 11:52，已定位）

### 8.1 证据链

| 证据 | 来源 | 含义 |
|---|---|---|
| `[core] rx cmd=0x12 len=280 ... ret=0 tx=1`（3 次，间隔 250 ms） | `nvm/cpu0_core/core_diag.log` | 核心**收到了**、**解码成功**、**应答帧发出去了** |
| `boot=8 seq=1796094476 周期=5624 断点=4/5 状态=运行中` | 上位机 `log.log` 11:51:26 | 核心运行态完全正常（上一条消息里的 boot=0/周期=0 是 10:57 的旧构建） |
| `cyc=8935 pre=8936 post=8935 hook=8935×4 act=61/101/71480` | 同一日志末尾 | `pre=post+1`、四个登记点每拍都命中——调试任务与回调真的在跑 |
| 每片 `len=280`；`280-26=254`，减 16 B 分片头 = **238 B 配置块** | 计算 | 该配置**只有 1 片**，所以唯一的应答是「整包回执」，没有分片级 ACK |

### 8.2 因果

1. 配置只有 1 片 → 上位机发完就等**整包回执**（`fragIdx=0xFFFF`）。
2. 核心此时是 **RUN**（`autoGoCycle=0`，上电即放行）→ Q-06 门禁：`cfg_gate_open()==0` → 整包回执 = **`result=5 BUSY`**，不写 Flash。
3. 上位机把 BUSY 当失败，重发末片 3 次（正好对应日志里 3 条 `rx`，间隔 250 ms），最后报成「分片确认超时」——**它的文案有误导性，设备其实每次都答了**。
4. 要下发必须先「停止」。仿真器面板的停止会走 `doStopInternal` → `sitdbg_cmd_soft_stop` → 门禁打开。但一按就卡死：

### 8.3 卡死原因（我方缺陷）

`coreLogSummary()` 被 `onTick` **每 1 ms 调一次**，而我用的降频条件是「每 5 次调用」→ 实际 **200 次/秒/实例 × 6 实例 = 1200 次/秒**：

- 每秒 1200 次打开/追加/关闭 `core_diag.log`；
- 每秒 1200 条 `logText` 灌进 UI 日志面板。

两者叠加把 UI 线程拖死，表现就是「点停止后界面不动」。日志文件 700+ KB/实例（11:50–11:51 一分钟）也印证了这一点。

### 8.4 修复

| 项 | 改动 |
|---|---|
| 降频 | `m_coreDiagTimer`（`QElapsedTimer`）**时间闸 5 s**，不再按调用次数 |
| 可观测 | 0x12 日志增加 `ackResult=/ackFrag=`（从 `txbuf` 反读）：`ackResult=5 ackFrag=0xFFFF` 即 BUSY |
| 提示 | 收到 BUSY 时额外落一行：「先点停止再下发；上位机 0x02 按 Q-08 不动作」 |
| 上电恢复运行 | `corePowerOn` 置 `runEnabled = true`：核心模式下 0x01 归核心，宿主收不到 `doGoInternal`，否则停止过一次之后律永远不跑 |

### 8.5 正确操作次序（DI 不可用时）

```
仿真器面板「FCCx 停止」   → 核心进 STOP，门禁打开（不再卡死）
上位机「下发配置」         → 末片回执 ackResult=0，写 <nvmDir>_core
仿真器面板「上电」         → 重新读配置、登记断点、pre(1)
```

注意：**上位机自己的「停止」发的是 0x02**，按 Q-08 只回 OK 不动作，别用它来开门禁。

---

## 九、根因二：上位机状态机不认“合并式整包回执”（2026-12-01 14:45）

### 9.1 现场事实

| 证据 | 位置 | 含义 |
|---|---|---|
| `nvm_a.bin` 254 B，14:43:34 写入 | `nvm/cpu0_core/` | **配置真的落盘了** |
| `[core] rx cmd=0x12 … ackResult=0 ackFrag=0xffff`（3 次） | `core_diag.log` 14:41:21 / 14:43:34 | 核心每次都回了**成功**的整包回执 |
| `[状态] FCC1CPU1 配置已生效（seq=1796107414，boot=13）` | 上位机日志 14:43:39 | 上电后按新配置跑起来了 |
| `[配置] FCC1CPU1 下发失败：分片确认超时` | 上位机日志 14:43:34 | **只有界面结论是错的** |

### 9.2 因果

`ConfigTransmitter` 的状态机有两条独立闸门：

| 回调 | 闸门 |
|---|---|
| `onFragAck(fragIdx)` | 仅当 `state == TX_SENDING` 且 `fragIdx == m_fragIdx` 才推进；推进到末片后置 `TX_WAIT_COMMIT` |
| `onCommitResult(ok)` | 仅当 `state == TX_WAIT_COMMIT` 才生效，否则 `log(LOG_IGNORE)` 后直接返回 |

而设备（核心，真机同理）对**末片**只回**一条**回执，`fragIdx = 0xFFFF`（整包）。于是：

```
发第 N-1 片 → 状态仍 TX_SENDING
设备回 0xFFFF 整包回执 → onCfgAck 走 isCommit 分支 → onCommitResult
   → state != TX_WAIT_COMMIT → IGNORE（无日志、无副作用）
 → 永远进不了 TX_WAIT_COMMIT → 200 ms 重发末片 ×3 → 判“分片确认超时”
```

单片配置（`fragCnt==1`）和 8 KB 多片配置**都中招**：前者状态机从没离开过 `TX_SENDING`，后者卡在最后一片。

### 9.3 修复（上位机侧，一处）

`SITTool/data/debugconfig/ConfigTxAdapter.cpp::onCfgAck`：收到整包回执时，若状态仍是 `TX_SENDING` **且当前正是最后一片**，先用当前片号调 `onFragAck()` 把状态推到 `TX_WAIT_COMMIT`，再交给 `onCommitResult()`。

| 设备风格 | 修复后 |
|---|---|
| 只回 `0xFFFF`（核心/本方案） | 先推进、再判整包 → 成功 |
| 先回末片 ack，再回 `0xFFFF`（旧仿真） | `onFragAck` 已推进过，`state != TX_SENDING` 不再重复推进 → 成功 |

限制条件 `currentFragIdx + 1 == fragCount` 保证：若非末片就收到整包回执（设备异常），不会误发下一片。

### 9.4 验证

| 项 | 结果 |
|---|---|
| 语法 | `g++ -fsyntax-only`（`ConfigTxAdapter.cpp`）通过 |
| 设备侧 | 已由现场日志证明：落盘 + 生效 + 回执成功 |
| 上位机侧 | 需重编 SITTool 后实测：应显示“下发成功”，且不再重发 3 次 |

> 这是**上位机**改动，不是仿真器改动；若上位机另有人维护，请按你们的变更流程复核这一处。

---

## 十、“未上电却检测到重新上电”（2026-12-01 14:56）

### 10.1 现场

```
[配置] 已落盘 · 待下电重上电
[状态] 检测到重新上电：上电序号 0 → 14
[状态] 重启后仍是旧配置（设备 seq=1796107414，本次下发 seq=1796108125）
...
[状态] 检测到重新上电：上电序号 14 → 15
[状态] 配置已生效（seq=1796108125，…上电 69 拍）
```

### 10.2 结论：`0 → 14` 是**假上电**，`14 → 15` 才是真的

| 证据 | 说明 |
|---|---|
| 上位机 14:55:08.143 `首次收到 0x14（FCC1CPU1）：boot=0 seq=0 周期=0 断点=4/8 状态=运行中` | `boot/seq/周期` 全 0、`bpLimit=8` |
| 同一秒核心日志 `boot: engine=core cpu=0 bp=5 nvmOpen=1` / `early_init rc=0` | 核心这次上电是 boot=14、**bp=5** |
| 一个说 4/8，一个说 5 —— 同一台设备不可能有两种口径 | 说明这帧**不是核心发的** |

来源：`TsInstance::onThreadStarted()` 末尾有一句“上电后第一帧状态”（`sendStatusFrame(0,1,0)`），用户设计意图是让上位机不必等查询就看到在线。核心模式下它用的是宿主的 `m_snap`：

- `bootSeq / activeSeq` 宿主从来没从核心同步（快照里也没有这两个字段）→ 恒 0；
- `bpLimit` 是宿主默认 8；
- `bpUsed` 倒是被 `corePublish()` 填成了 4。

于是上位机先收到一帧 `boot=0`，紧接着核心按请求回 `boot=14`，只比 `boot_seq` 的判据就报「检测到重新上电 0 → 14」；随后 `wantSeq != st.configSeq` → 又报「重启后仍是旧配置」（那次假上电发生在新配置落盘之前）。

### 10.3 修复

| 项 | 改动 |
|---|---|
| 唯一出口加闸 | `TsInstance::sendStatusFrame()` 开头：`if (m_coreMode) return;` —— 核心模式下 0x14 一律由核心组帧（它才掌握 boot_seq / config_seq / 5 通道）。这一处覆盖启动帧、`handleStatusRequest`、`onStatusTimer`、`flushStatusIfDirty` 四个调用点 |
| 显示口径 | `corePublish()` 里 `m_snap.bpLimit` 也按真机 5 通道钳位，UI 卡片与状态帧不再一个 4/8 一个 4/5 |

### 10.4 行为说明（不是缺陷）

1. **仿真器没有自动上电**：`boot_seq` 只在 `sitdbg_early_init()` 里 +1，调用点只有「面板上电按钮」与「实例线程启动」两处。
2. **下发后不会自动生效**：落盘写的是“另一个槽”，必须再上电一次（`EARLY_INIT` 重新择优），这是 §2.6「两次上电」的既定语义。
3. `14 → 15` 那次是真上电（14:55:44），也正是它让 `seq=1796108125` 生效——日志里紧跟着「配置已生效」。
