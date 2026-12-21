# TS19e 最终收口：清理 `--legacy-engine` 与线程默认值定型

> 日期：2026-12-15  
> 依据：[TS19-设计评审-真实调试任务与回调.md](TS19-设计评审-真实调试任务与回调.md) §2.9 / §2.13.4 / §三 19e 行、[TS19e-完整回归收口报告.md](TS19e-完整回归收口报告.md)  
> 裁定（用户批准 `1 = A`、`2 = A`）：
> 1. **移除 `--legacy-engine` CLI 入口**（`m_coreMode` 恒为 `true`），保留旧 `Ts*.cpp/.h` 源码仅供 `19059/19059` 差分对拍使用；删除 `ts16_test.cpp` 旧引擎专有 B/C/D（26 条）及重复 E（2 条），仅留宿主专有 A 组（8 条）。
> 2. **默认开启独立调试线程**（对齐 §2.9 ADR）：`RunOptions::debugTaskThread` 默认设为 `true`，新增 `--same-thread` 退回同线程开关（保留 `--debug-task-thread` 兼容），并同步定型评审文档 §2.13.4。

---

## 一、改动明细

| 文件 | 改动内容 |
|---|---|
| `UMSim_Convert/TargetSim/TsSimConfig.h` | 移除 `RunOptions::legacyEngine`；`RunOptions()` 默认将 `debugTaskThread` 设为 `true`（`--same-thread` 切回同线程） |
| `UMSim_Convert/main.cpp` | 保持纯 ASCII；移除 `--legacy-engine` 解析；新增 `--same-thread` 置 `ro.debugTaskThread = false`（保留 `--debug-task-thread` 兼容）；启动警告日志更新为默认独立线程 / `--same-thread` 同线程 |
| `UMSim_Convert/TargetSim/TsInstance.h`<br>`UMSim_Convert/TargetSim/TsInstance.cpp` | `m_coreMode = true;` 与 `m_core = new ::sitdbg_ctx();` 固定走核心引擎；`m_coreThreaded = runOptions().debugTaskThread;`；保留其余 `Ts*.cpp/.h` 源码不删以维持差分对拍 |
| `docs/目标机仿真程序实施记录/tools/ts16_test.cpp` | 移除旧引擎 B（11 条 `corruptCfg`）、C（7 条 `nvmHalfWrite`）、D（8 条 `bpLimit` 即时重登记）与重复 E（2 条）及 `TsConfigRx`/`TsRuntime`/`TsNvm` 等旧头依赖，仅保留宿主专有 A 组 `FaultSwitches`（8 条），仅链 `UMSim_Convert/TargetSim/TsFaults.cpp` |
| `docs/目标机仿真程序实施记录/TS19-设计评审-真实调试任务与回调.md` | 更新 §2.13.4 标题与裁定结论：默认独立调试线程（对齐 §2.9 ADR）、提供 `--same-thread`、`--legacy-engine` 已移除 |

---

## 二、验证结果（2026-12-15 终版实跑）

| 验证项 | 命令 / 对象 | 实测输出 |
|---|---|---|
| **宿主专有离线集（128/128）** | `g++ -std=c++11 -Wall -Wextra` 编译并运行 `ts13` / `ts14` / `ts15` / `ts16` | 0 告警：`ts13` **`28/28`**、`ts14` **`37/37`**、`ts15` **`55/55`**、`ts16` **`8/8`** |
| **TsMemory 专项回归** | `g++ -std=c++11 -Wall -Wextra` + `test_ts19g1_memory.cpp` | 0 告警，**`TS_MEMORY TESTS: 27/27`** |
| **纯 C 核心回归** | `gcc -x c -std=c99 -Wall -Wextra -pedantic -finput-charset=UTF-8` + `ts19_core_test.c` | 0 告警，**`TESTS: 601/601`** |
| **核心 vs 仿真差分** | `g++ -std=c++11 -Wall -Wextra` + `ts19_core_test.cpp` | 0 告警，**`DIFF TESTS: 19059/19059`**（`wave=0 tri=0 sweep=1`） |
| **天脉移植门禁** | `-DSITDBG_PLATFORM_TIANMAI` 语法 / `nm` / 纯净扫描 / `ts19_tm_port_test.c` | `syntax OK`、`tm_* undefined: 24`、`PURITY_SCAN_HITS=0`、**`TM PORT TESTS: 68/68`** |
| **VS2015 MSVC 实编 + 自检** | `MSBuild.exe UMSim_Convert\UMSim_Convert.vcxproj`（`Debug\|x64`）+ `--selftest` / `--selftest-config` | 0 C/C++ 编译器告警/错误（工程属性提示 `MSB8004`）；**`TS02 protocol selftest: 30/30`**；**`TS03 config selftest: OK`** |
| **实机无参默认行为核验** | 无参数启动 `UMSim_Convert.exe` + `ts18_preflight.py --status-all` | `在线 6/6`（`RUN\|GO_ACTIVE`）；`nvm\cpu0_core\core_diag.log` 记 `boot: engine=core` 与 `thread: 调试任务独立线程已启动（cpu=0）` |
| **实机回退参数核验** | `UMSim_Convert.exe --legacy-engine --same-thread` + `ts18_preflight.py --status-all` | `在线 6/6`；`core_diag.log` 仍记 `boot: engine=core`（`--legacy-engine` 不再回退旧引擎）且 **无** `thread:` 行（`--same-thread` 生效） |

---

## 三、TS19e 整体收口结论

至此 `shared/sitdbg`（TS19f-1~3）、`UMSim_Convert`（TS19g-1~2）、`SITTool`（H1、H2）以及 `TS19e`（迁移/回归/实机协议与独立线程走查/上位机 UI 抽查/`--legacy-engine` 与旧引擎用例清理/默认独立线程定型）已全部完成闭环。
