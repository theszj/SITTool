# U2 任意 ELF 变量自动驱动（自增 / 正弦 / 恒定为 1 三循环）

> 日期：2026-12-15  
> 依据：用户确认的「步骤 U2（方案 B：固有 8 变量保留物理模型 + 任意外部 ELF 地址按 `自增 → 正弦 → 恒定为 1` 三循环驱动）」  
> 范围：`UMSim_Convert` 控制律/实例核心桥与变量监视页，及新建离线专项单测（**零改动 `shared/sitdbg/` 与 `SITTool/`**）。

---

## 一、结论摘要

1. **任意外部 ELF 地址开箱即用**：其他环境用户无论使用什么真实 ELF 与变量地址，仿真器上电加载 `m_core->cfg` 后自动扫描本机 `samples[] → writes[] → waves[]` 并按地址去重，凡不与 `TargetSim.xml` 固有 8 变量重叠的外部地址依次按 **`自增 → 正弦 → 恒定为 1`** 三循环自动驱动，无需手动改 `TargetSim.xml`。
2. **「恒定为 1」与常值写回闭环**：`idx % 3 == 2` 的变量**仅在上电和软复位时写一次 `1`（浮点 `1.0`），运行期每拍 `updateEnv()` 绝不覆写**；且外部变量装配写初值后立即调用 `sitdbg_cmd_soft_reset(m_core)` 重新对齐首拍 `pre_segment(1)` 的 `shadow` 捕获。因此即使 `writes[].start_cycle = 1`，有效期内可真实改写为目标值、窗口结束下一拍自动恢复回 `1` 并通过 `TxFrame` 反馈上位机。
3. **无符号正弦防下溢与固有开关**：`SimVar` 增加 `offset` 字段，`U8` 正弦取 `[50, 150]`、`U16/U32` 取 `[0, 200]`、`I8` 取 `[-50, 50]`、`I16/I32` 取 `[-100, 100]`、`F32/F64` 取 `[-10.0, 10.0]`、`BOOL` 按 `sin >= 0` 取 `0/1`；`TargetSim.xml` 固有 8 变量默认保留物理模型，并在「变量监视」页提供 `[ ] 固有桩变量也改用三循环` 便捷开关。
4. **运行期零分配**：动态驱动表仅在上电或切换开关时在实例线程一次性构建，周期 `ControlLaw::step()` 内零堆分配；监视页扩至 7 列（新增 `驱动` 列，最多 256 行）并随配置变更自动重建。

---

## 二、改动清单

| 文件 | 总行数 | 主要改动 |
|---|---|---|
| `UMSim_Convert/TargetSim/TsControlLaw.h` | 145 | `SimVar` 增 `offset`；`ControlLaw` 增 `makeCyclicVar()`、`setDynamicVars()`、`clearDynamicVars()`、`bypassPhysics()`，提取 `updateEnvList()`/`resetVarList()` |
| `UMSim_Convert/TargetSim/TsControlLaw.cpp` | 519 | 实现三循环规则与安全类型写（含 `BOOL`/有符号钳位/无符号防负溢出）、`VarConst` 每拍不覆写、软复位同步复位动态变量、`bypassPhysics` 跳过固有物理写回 |
| `UMSim_Convert/TargetSim/TsInstance.h` | 562 | 新增 `VarWatchRow`、`InstanceSnapshot::{varSchemaVersion, dynVarCount, forceAllCyclic}`、`varWatchRows()`、`setForceAllCyclic()`、`syncDynamicVarsFromCore()`，`kMaxWatchVars` 扩至 256 |
| `UMSim_Convert/TargetSim/TsInstance.cpp` | 3990 | `corePowerOn()` 加载后自动扫描外部地址建三循环并调 `sitdbg_cmd_soft_reset` 对齐 `shadow`、打 `[变量]` 装配日志；`updateVarSnap()` 覆盖静态+动态监视元数据 |
| `UMSim_Convert/UMSim_Convert.h` / `.cpp` | 178 / 1763 | 「变量监视」页顶新增汇总与 `[ ] 固有桩变量也改用三循环` 开关，表格扩为 7 列（增 `驱动` 列），`updateVarTable()` 按 `varSchemaVersion`/选中 CPU 自动重建 |
| `docs/目标机仿真程序实施记录/tools/ts_u2_dynvar_test.cpp` | 482 | **新建**：纯 C++11 + C 核心链接专项离线单测（覆盖 9 类多类型三循环、固有物理保持与旁路、及联合 `sitdbg` 核心 `writes[]` 在 `start=1..10` / `start=5..12` 写入与自动恢复 `1.0f`） |

---

## 三、验证与实机冒烟结果

| 检查项 | 命令 / 对象 | 实测结果 |
|---|---|---|
| **U2 离线专项** | `D:\MinGW\mingw64\bin\g++.exe -std=c++11 -Wall -Wextra -Werror ... ts_u2_dynvar_test.cpp ...` | 0 告警，**`U2_DYNVAR_TESTS: 20/20`**（含 `C1 start=1..10` 与 `C2 start=5..12` 核心闭环全过） |
| C99 核心回归 | `gcc -std=c99 -Wall -Wextra -pedantic -Werror ... ts19_core_test.c` | 0 告警，**`TESTS: 615/615`** |
| C89 兼容 | `gcc -std=gnu89 -Wall -Wextra -Wdeclaration-after-statement -Werror -fsyntax-only`（PC + 天脉） | 0 告警，**`C89 syntax OK (PC + Tianmai)`** |
| 桩平台 & 差分 | `test_p0_mock.c`；`ts19_core_test.cpp` | 0 告警，**`MOCK P0 TESTS: 24/24`**；**`DIFF TESTS: 19059/19059`** |
| 天脉四重门禁 | syntax / `nm` / 纯净扫描 / `ts19_tm_port_test.c` | syntax OK、`tm_* undefined: 24`、`PURITY_SCAN_HITS=0`、**`TM PORT TESTS: 68/68`** |
| 宿主 & 内存专项 | `ts13..ts16` + `test_ts19g1_memory.cpp` | `28/28` + `37/37` + `55/55` + `8/8`（**128/128**）；**`TS_MEMORY TESTS: 27/27`** |
| Latin1 非 ASCII 检查 | `Select-String 'fromLatin1\("[^"]*[^\x00-\x7F][^"]*"\)'` | **`fromLatin1_non_ascii_hits=0`** |
| VS2015 MSVC 实编 | `MSBuild.exe UMSim_Convert\UMSim_Convert.vcxproj /p:Configuration=Debug /p:Platform=x64` | exit 0，**0 错误，修改与 MOC 文件 0 告警** |
| 目标机内置自检 | `UMSim_Convert.exe --selftest`；`--selftest-config` | **`30/30 passed, 0 failed`**；**`TS03 config selftest: OK`** |
| **实机 UDP 冒烟** | `seq=4001`（3 个外部 ELF：`0x20008000 f32`、`0x20008004 u16`、`0x20008008 f32` + `writes[] 20..60 = 99.0f`）直下发 → 冷重启抓 CPU0 `TxFrame` | `early_init rc=0`、`在线 6/6`；连续抓 **`154` 帧**（`gaps=0`）：`slot0=1.0..154.0`（`inc_bad=0`）、`slot1` `49` 个不同值且 `min=0 max=200`（`sine_bad=0`）、`slot2` 精确呈现 **`1.0`（19 帧）→ `99.0`（41 帧）→ `1.0`（94 帧）** |

---

## 四、请用户界面走查核对点

1. 打开 `x64\Debug\UMSim_Convert\UMSim_Convert.exe` 切到「变量监视」页，默认显示 `TargetSim.xml` 8 个固有变量（`驱动` 列为 `物理模型`）。
2. 下发包含非 `TargetSim.xml` 地址的配置并点击「重新上电」后，日志打印 `[变量] 已自动装配 N 个动态 ELF 变量`，监视表自动追加 `ELF#0`/`ELF#1`/`ELF#2` 行，数值分别按 `自增`、`正弦`、`恒定为1` 跳动。
3. 对「恒定为1」变量配置常值写回并在 `SITTool` 曲线窗观察：有效拍内跳变到写回目标值、窗口结束下一拍自动跌回 `1`。
4. 勾选顶部「固有桩变量也改用三循环」，确认本机固有变量也可即时切换为三循环驱动。
