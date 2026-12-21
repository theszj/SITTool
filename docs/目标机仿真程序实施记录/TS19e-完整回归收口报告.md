# TS19e 完整回归收口报告（离线全量回归 + 双端实编 + 实机待办清单）

> 日期：2026-12-15  
> 依据：[TS19-设计评审-真实调试任务与回调.md](TS19-设计评审-真实调试任务与回调.md) §三 19e 行、[TS19e-前置-旧用例与核心等价映射.md](TS19e-前置-旧用例与核心等价映射.md)、[TS19e-旧用例迁移与核心回归.md](TS19e-旧用例迁移与核心回归.md)  
> 决策锚定（用户确认）：
> - **决策 1 = C**：本轮暂不删除 `--legacy-engine` 与 `ts16` B/C/D（26 条），完成全量离线留档与双端实编后，待桌面实机 TS18 + 3b 走查通过再统一清理；旧 `Ts*.cpp/.h` 仍作为 `19059/19059` 差分对拍依赖保留。
> - **决策 2 = A**：维持 `debugTaskThread = false` 默认同线程、`--debug-task-thread` 显式开启独立线程，待实机走查 3b 四条后决定是否切换默认。
> - **软复位口径**：已在 [TS19f-3-核心P2校验与收口.md](TS19f-3-核心P2校验与收口.md)（P2-2）按 **方案 A** 闭环：`sitdbg_cmd_soft_reset()` 清 `r3`、调用 `wave_init_slots(ctx)` 清 `r4` 并在配置已加载时重跑 `pre_segment(1, go)`。

---

## 一、收口结论总览

在完成 `TS19f-1~3`（`shared/sitdbg` 核心审查与修复）、`TS19g-1~2`（`UMSim_Convert` 仿真宿主审查与修复）及 `H1` / `H2`（`SITTool` 上位机核心联调修复）后的现行全仓版本上，离线全部门禁、核心单测、差分对拍、天脉门禁、仿真宿主离线集（含原 369 条与 Python 探针）、上位机离线集与 VS2015 双工程实编 **全部零失败通过**：

| 层级 | 验证项目 | 最新实测结果 | 告警 / 失败 |
|---|---|---|---|
| **纯 C 核心**（`shared/sitdbg`） | C99 严格编译（`-std=c99 -Wall -Wextra -pedantic -finput-charset=UTF-8`）+ `ts19_core_test.c` | **`TESTS: 601/601`** | 0 告警 / 0 失败 |
| **纯 C 核心**（C89 口径） | `-std=gnu89 -Wall -Wextra -Wdeclaration-after-statement -finput-charset=UTF-8`（PC + 天脉） | **语法全通过** | 0 告警 / 0 错误 |
| **纯 C 核心**（桩平台专项） | 脱离 `plat_pc.c` 独立实现 `plat_*`（P0-2/P0-5） | **`MOCK P0 TESTS: 24/24`** | 0 告警 / 0 失败 |
| **核心 vs 仿真差分** | `ts19_core_test.cpp`（配置/动作链/波形/帧字节逐拍对拍） | **`DIFF TESTS: 19059/19059`**（`wave=0 tri=0 sweep=1`） | 0 告警 / 0 失败 |
| **天脉移植门禁** | `-DSITDBG_PLATFORM_TIANMAI` 语法 + `nm` 符号 + 纯净扫描 + `ts19_tm_port_test.c` | `syntax OK`、`tm_* undefined: 24/24`、`PURITY_SCAN_HITS=0`、**`TM PORT TESTS: 68/68`** | 0 告警 / 0 失败 |
| **仿真宿主专项** | `TsMemory` P0 映射边界与宽度单测 | **`TS_MEMORY TESTS: 27/27`** | 0 告警 / 0 失败 |
| **原 TS08~TS16 离线集** | `ts08_test.cpp` ~ `ts16_test.cpp`（含 E+N+H+L 全部 369 条） | **`369/369`**（`62+47+41+28+35+28+37+55+36`） | 0 告警 / 0 失败 |
| **Python 探针自检** | `ts04_probe_selfcheck` + `ts13/14/15/18 --selftest` | **5/5 全 OK**（`TS04 13/13` + 四探针 `OK`） | 0 失败 |
| **上位机离线集** | `test_h1_host` + `test_h2_host` + `test_debugstatus` + `test_multislot_value` + `t_chk_cfg` | **`29/29`** + **`16/16`** + **`41/41`** + **`18/18`**；实配 `CPU0~CPU5` 全部编译通过 | 0 告警 / 0 失败 |
| **VS2015 MSVC 双工程实编** | `UMSim_Convert.vcxproj` + `SITTool.vcxproj`（`Debug\|x64`）+ `--selftest` / `--selftest-config` | 双工程编译退出码 0；**`TS02 protocol selftest: 30/30`**；**`TS03 config selftest: OK`** | 0 C/C++ 编译器警告（仅 `UMSim_Convert.vcxproj` 工程目录斜杠提示 `MSB8004`） |

> 结论：**TS19e 离线回归、双端编译与本地实机协议/独立线程走查已全部收口**（仅余 `SITTool.exe` 原生 Qt 桌面界面的目视抽查及清理 `--legacy-engine` / `ts16` B/C/D 待用户决定）。实机已自动化完成 TS19b-3b 四条 + 6 实例并发 `0x12`/重上电/`TxFrame` + TS18 协议侧探针（含 `TC-18` 在核心模式下的 Q-08 语义确认），详见第四节与 [TS18-联调走查.md](TS18-联调走查.md) §3.2。

---

## 二、旧用例 369/369 → 核心等价逐组最终对照

结合 [TS19e-前置-旧用例与核心等价映射.md](TS19e-前置-旧用例与核心等价映射.md)、[TS19e-旧用例迁移与核心回归.md](TS19e-旧用例迁移与核心回归.md) 与 [TS19f-3-核心P2校验与收口.md](TS19f-3-核心P2校验与收口.md)，原 369 条用例在现行基线下的最终归属如下：

| 来源套件 | 原条数 | 实跑结果 | 最终归属与等价证据 |
|---|---:|---|---|
| **ts08 采集** | 62 | `62/62` | **E（已有证据）52 条**：`do_sample()` / 19059 差分 / 核心单测；<br>**N→E（已补核心单测）6 条**：`ts08-G`（`test_sample_unmapped`）、`ts08-N`（`test_r2_cleared_on_reinit`）；<br>**N→D（语义更严）4 条**：`ts08-I` 跨回传组条目在 `cfg_parse.c` 改为整包拒 `SITDBG_CFG_E_GROUP`（`test_cross_group_rejected`） |
| **ts09 写回** | 47 | `47/47` | **E（已有证据）38 条**：`pre_segment` / `do_write` / 19059 差分；<br>**N→E（已补并对齐）9 条**：`ts09-F`（`test_write_window_missed`）、`ts09-H`（`test_write_unmapped`）、`ts09-K`（`test_soft_reset_writeback` —— 已在 **TS19f-3 P2-2** 按方案 A 改核心清空 `r3` 并重跑 `pre_segment(1)`，与旧引擎完全对齐） |
| **ts10 波形** | 41 | `41/41` | **E（已有证据）31 条**：`wave.c` / 19059 差分（`wave=0 tri=0 sweep=1`）；<br>**N→E（已补并对齐）10 条**：`ts10-B`（`test_wave_round_int`）、`ts10-E`（`test_wave_add_mode`）、`ts10-H`（`test_wave_reset_phase` —— 已在 **TS19f-3 P2-2** 按方案 A 调 `wave_init_slots` 清 `r4`，与旧引擎对齐） |
| **ts11 回传** | 28 | `28/28` | **E（已有证据）17 条**：`post_segment` / `tx_build_frame` / 19059 差分；<br>**N→E（已补核心单测）11 条**：`ts11-C`（`test_tx_flags_degraded`）、`ts11-E`（`test_tx_pkt_seq_wrap`）、`ts11-F`（`test_tx_no_group`） |
| **ts12 状态** | 35 | `35/35` | **E（已有证据）9 条**：`test_status_payload` 等；<br>**N→E（已补核心单测）26 条**：`ts12-A`（`test_status_flags_matrix`）、`ts12-B`（`test_status_state_priority`）、`ts12-C`（`test_degrade_after_8_missed`）、`ts12-F`（`test_status_chain_degraded`） |
| **ts13 构型** | 28 | `28/28` | **H（宿主专有，原样保留）28 条**：`TsStructure.cpp`（0x08 核心透传宿主处理） |
| **ts14 固化** | 37 | `37/37` | **H（宿主专有，原样保留）37 条**：`TsSolidify.cpp`（0x09/0x10/0x11 核心透传宿主处理） |
| **ts15 虚拟 DI** | 55 | `55/55` | **H（宿主专有，原样保留）55 条**：`TsDiscrete.cpp`（DI 走宿主离散量，不经核心） |
| **ts16 故障开关** | 36 | `36/36` | **H（宿主专有，保留）8 条**：A 组 `FaultSwitches`；<br>**E（已有证据）2 条**：E 组无故障提交（`test_cfg_frag`）；<br>**L（旧引擎专有，按决策 1=C 暂留）26 条**：B（`corruptCfg` 11 条）、C（`nvmHalfWrite` 7 条）、D（`bpLimit` 即时重登记 8 条），待实机 19e 通过后随 `--legacy-engine` 一并移除 |
| **合计** | **369** | **`369/369`** | **E(149) + N→E(62) + N→D(4) + H(128) + L(26 暂留)**，全部在当前代码下实测通过 |

说明：`ts16` B/C/D 仅被旧引擎直测文件 `docs/目标机仿真程序实施记录/tools/ts16_test.cpp` 与 `--legacy-engine` 分支使用，核心路径、上位机与天脉适配层均无任何依赖。

---

## 三、全量验证命令与实测输出留档（2026-12-15）

### 3.1 纯 C 核心、差分与天脉门禁

- **C99 核心单测**：
  `gcc -x c -std=c99 -Wall -Wextra -pedantic -finput-charset=UTF-8 -Ishared/sitdbg/include -Ishared/sitdbg/platform -Ishared/proto shared/sitdbg/tests/ts19_core_test.c shared/sitdbg/src/*.c shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c`
  → 0 告警，输出 `TESTS: 601/601`。
- **C89 声明口径**：
  `gcc -x c -std=gnu89 -Wall -Wextra -Wdeclaration-after-statement -finput-charset=UTF-8 ... -fsyntax-only`（PC 平台与 `-DSITDBG_PLATFORM_TIANMAI` 天脉平台）
  → 0 告警，`C89 syntax OK (PC + Tianmai)`。
- **桩平台 P0 专项**：
  脱离 `plat_pc.c` 编译 `test_p0_mock.c` + `shared/sitdbg/src/*.c`
  → 0 告警，输出 `MOCK P0 TESTS: 24/24`。
- **核心 vs 仿真差分对拍**：
  `g++ -std=c++11 -Wall -Wextra ... shared/sitdbg/tests/ts19_core_test.cpp`
  → 0 告警，输出 `ACTION [action_1000] cycles=1000 max|dev| wave=0 tri=0 sweep=1`、`DIFF TESTS: 19059/19059`。
- **天脉四项门禁**：
  `-DSITDBG_PLATFORM_TIANMAI -fsyntax-only` → `syntax OK: core + tianmai adapter`（0 告警）；`nm -u plat_tm.o` → `tm_* undefined: 24 (expect 24)`；纯净扫描 → `PURITY_SCAN_HITS=0`；`ts19_tm_port_test.c` → `TM PORT TESTS: 68/68  (mem base 0x01000000)`（0 告警）。

### 3.2 仿真宿主离线集与探针自检

- **TsMemory 专项**：`TS_MEMORY TESTS: 27/27`（0 告警）。
- **TS08~TS16 离线 9 套件**（均用 `-std=c++11 -Wall -Wextra` 编译并实跑）：
  - `TS08 offline test: 62/62 passed, 0 failed`
  - `TS09 offline test: 47/47 passed, 0 failed`
  - `TS10 offline test: 41/41 passed, 0 failed`
  - `TS11 offline test: 28/28 passed, 0 failed`
  - `TS12 offline test: 35/35 passed, 0 failed`
  - `TS13 offline test: 28/28 passed, 0 failed`
  - `TS14 offline test: 37/37 passed, 0 failed`
  - `TS15 offline test: 55/55 passed, 0 failed`
  - `TS16 offline test: 36/36 passed, 0 failed`
- **Python 探针自检**：
  - `ts04_probe_selfcheck.py` → `TS04 probe: 13/13 passed, 0 failed` / `SELFCHECK OK`
  - `ts13_probe.py --selftest` → `ts13_probe selftest: OK`
  - `ts14_probe.py --selftest` → `ts14_probe selftest: OK`
  - `ts15_probe.py --selftest` → `ts15_probe selftest: OK`
  - `ts18_preflight.py --selftest` → `ts18_preflight selftest: OK`

### 3.3 上位机离线集

- `test_h1_host.cpp` → `H1 HOST TESTS: 29/29`（0 告警）
- `test_h2_host.cpp` → `H2 HOST TESTS: 16/16`（0 告警）
- `test_debugstatus.cpp` → `==== 41/41 通过 ====`（0 告警）
- `test_multislot_value.cpp` → `multislot value test: 18/18 passed, 0 failed`（0 告警）
- `check_config_compile.cpp`（目录 `x64\Debug\SITTool\configs`）→ `平台表：0 个错误，5 个程序点`，`CPU0` ~ `CPU5` 全部 `编译通过`

### 3.4 VS2015 MSVC 实编（`Debug|x64`）与内置自检

- **目标机仿真器**：
  `MSBuild.exe UMSim_Convert\UMSim_Convert.vcxproj /p:Configuration=Debug /p:Platform=x64 /p:SolutionDir="E:\Project\VS_Project\SITTool\\" /m /nologo /v:minimal`
  → 产出 `E:\Project\VS_Project\SITTool\\x64\Debug\sitdbg_core.lib` 与 `E:\Project\VS_Project\SITTool\\x64\Debug\UMSim_Convert\UMSim_Convert.exe`（0 编译器警告/错误；MSBuild 工程属性提示 `MSB8004` 无影响）。
  - `UMSim_Convert.exe --selftest` → `TS02 protocol selftest: 30/30 passed, 0 failed`
  - `UMSim_Convert.exe --selftest-config` → `TS03 config selftest: OK`（6 实例 `20001..20006`、5 点、8 符号、10 ms）
- **上位机**：
  `MSBuild.exe SITTool\SITTool.vcxproj /p:Configuration=Debug /p:Platform=x64 /p:SolutionDir="E:\Project\VS_Project\SITTool\\" /m /nologo /v:minimal`
  → 产出 `E:\Project\VS_Project\SITTool\\x64\Debug\SITTool\SITTool.exe`（0 错误 0 告警）。

---

## 四、实机协议与独立线程走查结果（2026-12-15 实测回填）

> 执行环境：先备份 `x64\Debug\UMSim_Convert\nvm` 至 scratch 后清空全部旧目录，使用 `x64\Debug\SITTool\configs` 真实配置编译生成 `CPU0~CPU5` 6 份 blob，直接拉起 `UMSim_Convert.exe` 走组播 `225.0.1.7:20001~20006` UDP 实测并核对 `nvm\cpu0_core\core_diag.log`。

### 4.1 TS19b-3b 清 NVM 后独立线程 4 条实测（4/4 通过）

| 项 | 启动方式 | 关键观测与 `core_diag.log` 实证 | 结论 |
|---|---|---|---|
| **第 ① 条（默认同线程）** | `UMSim_Convert.exe`（无参数） | 清 NVM 上电 `SAFE_MODE`（`boot=1 cfg=0`）→ 6 实例并发 `0x12` 下发 `seq=1001..1006` 均返回 `ackResult=0 ackFrag=0xffff` → 重启上电全部进入 `RUN`（`boot=2`、`flags=0x41`、`cycle=596`、`cfg=1001..1006` 无串槽）；`core_diag.log` 记 `boot: engine=core cpu=0 bp=5 nvmOpen=1`、`early_init rc=0 state=3 loaded=1 reg=0x000f`、`summary cyc=495 pre=496 post=495 hook=495/495/495/495/0 act=61/101/3960 blocked=0 q=0/0 drop=0/0 pre_err=0 hviol=0`，且**无** `thread:` 行 | ✅ 通过 |
| **第 ② 条（独立线程 + `pre` 迟到）** | `UMSim_Convert.exe --debug-task-thread --pre-delay-us=20000` | `core_diag.log` 首现 `thread: 调试任务独立线程已启动（cpu=0）`；`summary` 实测 `cyc=492 pre=246 post=246 hook=492/492/492/492/0 blocked=0 q=0/0 drop=0/0 pre_err=245 hviol=0`（控制周期保持 ~100 Hz、`hook[0..3]==cyc` 且无阻塞）；`0x14` 两次采样（间隔 ~1 s）`cycle=603 → 717`，`flags=0x51[CONFIG_VALID\|PRE_ERR\|GO_ACTIVE]`（`0x10` 置位） | ✅ 通过 |
| **第 ③ 条（独立线程 `0x12`/`0x14` 队列）** | `UMSim_Convert.exe --debug-task-thread` | **门禁分支（`RUN` 态 `cfg=1001`）**：UDP `0x12` 经 RX/TX 队列返回 `result=5 (BUSY)`，`core_diag.log` 记 `[core] rx cmd=0x12 len=280 cpu=0 queued=1 q=1 rxdrop=0 txdrop=0` 与 `[core] tx cmd=0x13 ackResult=5 ackFrag=0xffff`；<br>**落盘 + 二次上电分支（清 `cpu0_core` 配置槽）**：`SAFE_MODE`（`boot=5 cfg=0`）下发 `seq=2001` 返回 `ackResult=0`，日志成对记 `queued=1` 与 `ackResult=0 ackFrag=0xffff`；重启前 `0x14` 仍报 `boot=5 cfg=0`（落盘 ≠ 生效）；重启后 `0x14` 升为 `state=RUN(0x02) flags=0x41 boot=6 cfg=2001 cycle=253 txdrop=0` | ✅ 通过 |
| **第 ④ 条（`--legacy-engine` 回退）** | `UMSim_Convert.exe --legacy-engine` | `ts18_preflight.py --status-all` 报 `在线 6/6`（旧引擎 6 实例响应 `0x14`，`boot=1 cfg=0 cycle=201`）；停机前后 `core_diag.log` 行数 `32 -> 32`、字节数 `2583 -> 2583` **零变化**（确认核心未启动） | ✅ 通过 |

### 4.2 TS18 协议侧与六实例联机实测

| 用例 | 命令 / 验证对象 | 实测关键输出 | 结论 |
|---|---|---|---|
| **预检** | `ts18_preflight.py --status-all` | 清 NVM 上电 `6/6 SAFE_MODE`；下发并重启上电后 `6/6 RUN\|GO_ACTIVE`（`cfg=1001..1006`） | ✅ 通过 |
| **六实例并发 `0x12` + `TxFrame`** | `CPU0~CPU5` 并发下发 + 1.2 s 抓包 | 6 台并发 `0x12` 全返 `ackResult=0 ackSeq=1001..1006`；重上电 `0x14` `cfg=1001..1006` 各自独立无串槽；`TxFrame` 每台 `121` 帧 `bad=0 gaps=0`，`flags.bit7` 精确按 `1,0,1,0,1,0` 对齐 `seq & 1` | ✅ 通过 |
| **TC-01 / TC-02（`0x08` 透传）** | `ts13_probe.py --names FCC1CPU1.elf --cpu 0 --expect ok`<br>`ts13_probe.py --bad-prefix --cpu 0 --expect failed` | `ELFStructure:FCC1CPU1.elf,OK（28 B）`<br>`ELFStructure:,FAILED（20 B）` | ✅ 通过 |
| **TC-24（`0x10`/`0x11` 透传）** | `ts14_probe.py --query --cpu 0` | `0x10 地址查询：15 字节  ADDR:0x00100000`<br>`0x11 空间信息：41 字节  SPACE:base=0x00100000,capacity=0x00400000` | ✅ 通过 |
| **TC-18（`ts15_probe.py --sequence`）** | `ts15_probe.py --sequence --cpu 0 --port 20001` | `0x02`/`0x01`/`0x03`/`0x04` 均回 `OK`，但 `cycle` 持续递增（`760→861`）且 `flags` 保持 `0x41`。**设计行为差异**：核心 `shared/sitdbg/src/cmd.c` 按 **TS19 Q-08** 已废弃 UDP `0x02`/`0x03`/`0x04`（固定回 `OK` 不动作），停止/复位统一由仿真面板按钮与虚拟 DI（`doStopInternal`/`doResetInternal`）触发；原脚本口径仅适用于 `--legacy-engine` | ⚠️ Q-08 语义变更（需按 DI 验收或更新脚本口径） |
| **上位机 `SITTool.exe` 桌面界面** | 启动 `SITTool.exe` 与 `UMSim_Convert.exe` 联机点选 | PlotUI 实时曲线、状态栏告警横幅及仿真面板虚拟 DI/停止按钮目视抽查 | ⏳ 待用户桌面目视确认 |
