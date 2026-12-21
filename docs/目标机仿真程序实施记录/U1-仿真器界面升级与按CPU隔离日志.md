# U1 仿真器界面升级、按 CPU 隔离日志与允许运行中下发

> 日期：2026-12-15  
> 依据：用户确认的「步骤 U1（方案 3A 实现方式 I + 仿真器界面全面升级与按 CPU 卡片联动隔离）」  
> 范围：`shared/sitdbg` 门禁扩展 + PC 平台槽互斥修复、`UMSim_Convert` 主窗口/故障/DI 面板及 `TsInstance` 核心桥（未改 `SITTool/` 与 `UMSim_Convert.ui`，未推进 U2/U3）。

---

## 一、结论摘要

1. **按 CPU 卡片联动隔离 5 个视图**：点击左侧 `CPU0..CPU5` 卡片即同步切换顶部固定实时仪表、`事件日志`（支持切换「仅当前 CPU」/汇总全部）、`变量监视`、`报文监视`（按 CPU 分桶，支持「仅当前 CPU」）、`故障注入`（`TsFaultPanel::setSelectedCpu`）及虚拟 DI 高亮行（`TsDiPanel::highlightDevice` `▶ FCCn`）。
2. **止刷屏 + 固定实时仪表**：1 s「核心计数」与 5 s `summary` 默认不刷入界面日志框（默认通过 `[ ] 显示周期心跳` 开关控制，磁盘 `<nvmDir>_core/core_diag.log` 仍每 5 s 落盘）；右上方固定 `当前 CPU 实时状态仪表` 常驻展示 `PP0..PP4` 命中徽标（`✓ N` / `• 0` / `× 未登记` / `○ 0` / `! N(漏)`）及采集/写回/波形/`TxFrame`/异常计数；界面日志仅保留关键离散事件（`[上电]`/`[配置]`/`[断点]`/`[写回]`/`[波形]`/`[控制]`）。
3. **运行中允许下发 0x12（方案 3A 实现方式 I）**：`sitdbg_init_cfg_t` 复用尾随填充字节新增 `allow_cfg_in_run`（默认 `0` = 严格 Q-06 真机口径；仿真默认勾选「允许运行中下发」置 `1`，允许运行中将新配置写入非活跃 NVM 槽、活跃配置继续运行，卡片出现橙色 `待生效: seq=N（点「重新上电」）` 提示，点「重新上电」切槽生效）。
4. **明确按钮语义**：将原顶部模糊按钮改为「一键全部上电」、「全部停机(待下发)」（仅令 6 台进 STOP 并撤 GO，保持 UDP 在线）、新增「断开网络」（彻底停线程关 socket）；每张 CPU 卡片提供「重新上电」、「停机」↔「运行」、「清配置」。
5. **实机冒烟顺手查并根治潜伏并发竞态**：6 台并发冷启动偶发 `early_init rc=-4 (SITDBG_E_NOCFG)` 及无状态应答，根因为 `shared/sitdbg/platform/pc/plat_pc.c` 全局槽表 `g_slot[]` 在 `plat_pc_bind`/`unbind`/`slot_used` 时无锁竞态、导致多线程抢占覆盖同一槽位。现已加入轻量 Win32 自旋锁 + 内存屏障发布（热路径 `pc_slot()` 保持无锁），并修复 `UMSim_Convert.cpp:1428` 一处 `fromLatin1` 非 ASCII 字符 `·`。

---

## 二、改动清单

| 文件 | 行数 | 主要改动与关键位置 |
|---|---|---|
| `shared/sitdbg/include/sitdbg_types.h` | 189 | L149-152：`sitdbg_init_cfg_t` 在 `local_point_cnt` 后新增 `uint8_t allow_cfg_in_run`（占用既有 3 B 对齐空隙，`sizeof(sitdbg_ctx_t) == 93480` 不变） |
| `shared/sitdbg/src/cfg_recv.c` | 229 | L74-83：`cfg_gate_open()` 首行判定 `if (ctx->init.allow_cfg_in_run != 0u) { return 1; }` |
| `shared/sitdbg/platform/pc/plat_pc.c` | 942 | L55-60, L98-119, L209-307：`host`/`user` 改 `volatile`；增加 `pc_slot_lock/unlock` 保护 `plat_pc_bind`/`unbind`/`slot_used`，`plat_dmb()` 安全发布槽位，修复 6 实例并发上电抢槽竞态（热路径 `pc_slot` 保持无锁） |
| `shared/sitdbg/tests/ts19_core_test.c` | 2908 | L2784-2833, L2904：新增 `test_cfg_allow_in_run()`（+14 条 `CHECK` 验证 `allow=0` 回 `BUSY(5)`、`allow=1` 写非活跃槽且活跃 `cfg.seq` 不变） |
| `UMSim_Convert/TargetSim/TsInstance.h` | 529 | L108-115 `InstanceSnapshot` 增 `registeredMask`/`corePreErr`/`coreHookErr`/`coreHookViol`/`coreState`/`allowCfgInRun`；增 `stopCore()`/`resumeCore()`/`setAllowCfgInRun()`/`setShowHeartbeatLog()`/`coreDiagLogPath()` 与首次事件/显示标志 |
| `UMSim_Convert/TargetSim/TsInstance.cpp` | 3699 | L638 传入 `allow_cfg_in_run`；L917-951 首次 `[断点]`/`[写回]`/`[波形]` 单次日志；L954-1084 `coreDiag(..., toUi=false)` 落盘与心跳 UI 开关门控；L982-1011 `handleCoreCfgAckEvent`；L2376-2442 `stopCore`/`resumeCore`/`setAllowCfgInRun`/`setShowHeartbeatLog`/`coreDiagLogPath` |
| `UMSim_Convert/TsFaultPanel.h` / `.cpp` | 97 / 395 | 新增 `setSelectedCpu(int cpuId)`（卡片点击联动切换故障面板目标 CPU） |
| `UMSim_Convert/TsDiPanel.h` / `.cpp` | 75 / 293 | `DeviceRow` 存 `nameLabel` 并新增 `highlightDevice(int device)`（按选中 CPU 用 `QChar(0x25B6)` 高亮 FCC 行） |
| `UMSim_Convert/UMSim_Convert.h` / `.cpp` | 171 / 1707 | 顶部按钮重构与「允许运行中下发」复选框；固定顶部实时仪表条 `m_dashBox`（L349-393, L1400-1491，L1428 用 ASCII `\|` 防 Latin1 乱码）；左卡点击 `eventFilter` + `selectCpu` 联动（L1506-1671）；按 CPU 隔离的事件日志与报文监视分桶及过滤工具栏 |

---

## 三、验证与实机冒烟结果

### 3.1 离线编译与单测门禁

| 检查项 | 命令 / 工具链 | 结果 |
|---|---|---|
| C99 核心全量单测 | `D:\MinGW\mingw64\bin\gcc.exe -std=c99 -Wall -Wextra -pedantic -Werror -finput-charset=UTF-8 ... ts19_core_test.c` | 0 告警，**`TESTS: 615/615`**，`sizeof(sitdbg_ctx_t) == 93480` |
| C89 兼容（PC + 天脉） | `gcc -std=gnu89 -Wall -Wextra -Wdeclaration-after-statement -Werror -finput-charset=UTF-8 -fsyntax-only` | 0 告警，**`C89 syntax OK (PC + Tianmai)`** |
| 桩平台 P0 回归 | `gcc -std=c99 -Wall -Wextra -pedantic -Werror ... test_p0_mock.c` | 0 告警，**`MOCK P0 TESTS: 24/24`** |
| 核心 vs 旧引擎差分 | `g++ -std=c++11 -Wall -Wextra -Werror ... ts19_core_test.cpp` | 0 告警，**`DIFF TESTS: 19059/19059`**（`wave=0 tri=0 sweep=1`） |
| 天脉移植四重门禁 | `-DSITDBG_PLATFORM_TIANMAI` syntax / `nm` / 纯净扫描 / `ts19_tm_port_test.c` | syntax OK、`tm_*` **24/24**、`PURITY_SCAN_HITS=0`、**`TM PORT TESTS: 68/68`** |
| 宿主专有 + 内存专项 | `g++ -std=c++11 -Wall -Wextra -Werror` 跑 `ts13..ts16` 与 `test_ts19g1_memory.cpp` | 0 告警，`ts13` **28/28**、`ts14` **37/37**、`ts15` **55/55**、`ts16` **8/8**（合计 **128/128**）；`TsMemory` **27/27** |
| Latin1 非 ASCII 检查 | PowerShell `Select-String 'fromLatin1\("[^"]*[^\x00-\x7F][^"]*"\)'` | **`fromLatin1_non_ascii_hits=0`** |
| VS2015 MSVC 实编 | `MSBuild.exe UMSim_Convert\UMSim_Convert.vcxproj /p:Configuration=Debug /p:Platform=x64 /p:SolutionDir="E:\Project\VS_Project\SITTool\\"` | exit 0，所有修改文件 **0 告警 0 错误** |
| 目标机内置自检 | `UMSim_Convert.exe --selftest`；`UMSim_Convert.exe --selftest-config`（于 `x64\Debug\UMSim_Convert` 目录运行） | **`30/30 passed, 0 failed`**；**`TS03 config selftest: OK`** |

### 3.2 实机冒烟（`allow_cfg_in_run=1` + 连续 3 次冷启动并发）

1. **初始上电**：`UMSim_Convert.exe` 无参启动，`ts18_preflight.py --status-all` → **`在线 6/6`**，CPU0~5 均为 `state=RUN(0x02) flags=0x41`。
2. **运行态直下发 `0x12 seq=3001`（`--no-stop`）**：不发 `0x02 STOP`，直接对运行中 CPU0 发送单包配置 `seq=3001` → **`[PASS] cpu=0 seq=3001 len=238 frags=1 ackResult=0 ackSeq=3001`**；重启前查询 `0x14` 仍维持原配置（运行配置未被破坏）。
3. **连续 3 次冷重启复核**：每次重启等待 2.5 s 后，`ts18_preflight --status-all` 均 **`在线 6/6`**，CPU0 切入新配置 **`state=RUN(0x02) flags=0x41 boot=56/57/58 cfg=3001 txdrop=0`**，CPU1~5 全部 **`RUN txdrop=0`**；轮 3 抓 `TxFrame` 6 台均 **`frames=81 bad=0 gaps=0 bit7=[1] flags=['0x80']`**；查看 6 份 `core_diag.log` 末次 `early_init` 全为 **`rc=0 state=3 loaded=1`**（0 次 `rc=-4`）；结束后清理进程并还原 `nvm` 基线（残留进程 = 0）。

---

## 四、请用户界面目视走查核对点

1. **左卡点击联动**：启动 `UMSim_Convert.exe`，点击左侧任意 `CPU0..CPU5` 卡片，核对右上方标题与徽标、事件日志、变量监视、报文监视、故障注入目标下拉框、虚拟 DI 面板 `▶ FCCn` 是否全部同步切换。
2. **止刷屏与心跳开关**：默认状态下日志区只出现 `[上电]`/`[配置]`/`[断点]`/`[写回]`/`[波形]`/`[控制]` 事件；勾选「显示周期心跳」后每秒心跳与 5 s 摘要立即进日志，取消即停；点「打开诊断文件」可直接打开对应 CPU 的 `core_diag.log`。
3. **运行中下发与橙色提示**：保持默认勾选「允许运行中下发」，在 `SITTool` 中于 `RUN` 态直接下发配置，核对日志打印 `[配置] 收到上位机下发成功：seq=...（已落盘，点「重新上电」生效）`，对应 CPU 卡片「重新上电」变橙并显示 `待生效: seq=...`；点击该卡「重新上电」后新 `seq` 生效、橙色褪去。
4. **停机 / 运行 / 断网 / 严格 Q-06**：点击单卡「停机」按钮文字变为「运行」且核心进 `已停机(可下发)`、UDP 仍在线；取消勾选「允许运行中下发」并在运行态下发 0x12，应被门禁拒绝（`BUSY(5)`）；点「断开网络」后 6 台离线。
