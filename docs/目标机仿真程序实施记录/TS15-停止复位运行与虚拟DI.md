# TS15 停止/复位/运行 + 虚拟 DI · 执行记录

- 日期：2026-11-16
- 对应：`00-目标机仿真程序实施步骤.md` §7 TS15 / §2 D8 / 03 §3.3.2
- 性质：分三步完成——**15a 纯逻辑 / 15b 实例接线 / 15c 界面**
- 结论：DI 逻辑层 **55/55**；0x01~0x04 已复核（0x02 未 GO 不再有副作用）；实例侧 DI 入口
  （queued invoke）、写使能门禁、快照字段已接通；右侧 dock 面板（4 行 × 5 路）已接主窗口。
  **MSVC 编译与界面实点待用户。**

---

## 〇、拍板口径（2026-11-16 用户确认）

| # | 事项 | 结论 |
|---|---|---|
| Q1 | 面板形态 | **dock**（独立类，TS17 复用）；不用临时对话框 |
| Q2 | DI 电平 | **高 = 有效**，对齐 `DISC_ACTIVE_HIGH_DEFAULT=1` 与 `setChannel(ch,true)` |
| Q3 | GSE 总门范围 | **只屏蔽其余 4 路 DI**，不拦 0x01/0x09 等以太网命令 |
| Q4 | 0x02/0x04 是否撤 GO | **撤 GO**（现状保留）；停止后回 `READY`，继续需再发 0x01 |
| ① | DI 设备粒度 | **4 行**（FCC1/FCC2/FCC3/BFCC），一行作用到该 FCC 的 2 个 CPU 实例 |
| ② | 触发方式 | RESET/ATT/FAIL_RESET **上升沿一次**；GSE/FLASH_WR_EN **按电平** |
| ③ | 初始电平 | GSE=高、FLASH_WR_EN=高、其余低 |

---

## 一、改动清单

### 1.1 15a（3 个新增文件）

| 文件 | 类型 | 职责 |
|---|---|---|
| `UMSim_Convert/TargetSim/TsDiscrete.h` | **新增** | 设备/信号常量（直接 include `DiscreteMap.h`）、`DiAction`、`DiEvent`、`DiscreteBank` 声明 |
| `UMSim_Convert/TargetSim/TsDiscrete.cpp` | **新增** | 初始电平、GSE 门、边沿判定、写使能、`setMask` 顺序、名字/通道号 |
| `docs/目标机仿真程序实施记录/tools/ts15_test.cpp` | **新增** | 离线用例 A~I 共 55 条，g++ 真跑 |

### 1.2 15b（2 改 + 1 新增 + 工程登记）

| 文件 | 类型 | 改动 |
|---|---|---|
| `TargetSim/TsInstance.h` | 修改 | 快照加 `diGse/diFlashWrEn/diLastAction/diActions`；新增 `applyDiscrete()`；私有 `doGoInternal/doStopInternal/doResetInternal/doFailResetInternal/doApplyDiscrete` |
| `TargetSim/TsInstance.cpp` | 修改 | include `TsDiscrete.h`；0x01~0x04 改调共用函数；新增 DI 入口（queued invoke）与动作执行；构造时 DI 快照置初值 |
| `UMSim_Convert.vcxproj` / `.filters` | 修改 | `TsDiscrete.cpp`(ClCompile) + `.h`(ClInclude)，各 1 次，筛选器 `TargetSim` |
| `docs/…/tools/ts15_probe.py` | **新增** | 0x01~0x04 + 0x14 回读探针；`--sequence` 自动判定，`--selftest` 离线验组帧 |

### 1.3 15c（3 新增/改 + 工程登记）

| 文件 | 类型 | 改动 |
|---|---|---|
| `UMSim_Convert/TsDiPanel.h/.cpp` | **新增** | `QDockWidget`：4 行 × 5 路；GSE/写使能复选框，复位/停止/故障复位可锁定按钮；状态栏说明"已触发/被 GSE 屏蔽"；「恢复初始态」只推电平不触发动作 |
| `UMSim_Convert.h` | 修改 | 前置声明 `TsDiPanel`、成员 `m_diPanel`、槽 `onDiscreteChanged()` |
| `UMSim_Convert.cpp` | 修改 | 创建右侧 dock；面板信号 → 按设备名分发到该 FCC 的 2 个实例；重建实例后 `notifyAll()`；卡片 tooltip 加 DI 两行 |
| `UMSim_Convert.vcxproj` / `.filters` | 修改 | `TsDiPanel.cpp`(ClCompile)、`TsDiPanel.h`(CustomBuild ×4 配置)、`moc_TsDiPanel.cpp` Debug/Release 两条；筛选器 `Source Files` / `Header Files` / `Generated Files\*` |

**未改**：`TsSolidify.*`（`setWriteEnabled` 已存在）、`.ui`（dock 用代码创建）、配置 XML、上位机、`shared/proto`。

---

## 二、设计口径

### 2.1 映射只有一处出处

`TsDiscrete.h` **直接 include** `../../SITTool/CardControlUI/DiscreteMap.h`，不复制通道号：

| 项 | 取值 |
|---|---|
| 设备 | `DISC_FCC1=0` / `DISC_FCC2=1` / `DISC_FCC3=2` / `DISC_BFCC=3`（`DISC_DEV_COUNT=4`） |
| 信号 | `SIG_GSE=0` / `SIG_RESET=1` / `SIG_ATT=2` / `SIG_FAIL_RESET=3` / `SIG_FLASH_WR_EN=4` |
| 通道号 | `DISC_CH(dev, sig) = dev * 8 + sig`；本层用到的最大通道 28（留 29~31 未用） |

> 为什么 include 而不是抄一份：DI 映射与协议常量一样，只允许一个来源。`DiscreteMap.h` 若将来增删设备/信号，
> 本层自动跟随；`deviceName()/signalName()` 里的 `static_assert` 会在编译期提醒同步面板行数与名字。

### 2.2 GSE 总门与动作表

| 输入（电平变化） | GSE | 产生事件 | 说明 |
|---|---|---|---|
| `DIF_RESET` 上升沿 | 高 | `DiActionReset` | 同 0x03：`cycle=0`、变量回初值、GO 保持 |
| `DIF_ATT` 上升沿 | 高 | `DiActionStop` | 停控制律、撤 GO（不受 0x02 的"未 GO"守卫，见 2.7） |
| `DIF_FAIL_RESET` 上升沿 | 高 | `DiActionFailReset` | 清 FAULT（运行期故障源在 TS16） |
| `DIF_FLASH_WR_EN` 任意沿 | 高 | `DiActionFlashWrEnChanged` | `effective` = 新的写使能有效值 |
| `GSE` 任意沿 | — | `DiActionFlashWrEnChanged`（仅当写使能有效值变了） | GSE 自身不产生复位/停止 |
| 上述 4 路 | **低** | 无动作，`masked=true` | 电平仍记录，面板显示"被屏蔽" |

**写使能**：`writeEnabled(dev) = GSE && FLASH_WR_EN`。GSE 落下时即使 WR_EN 仍高，写使能也视为无效
（避免"地面支持已撤但还能写 Flash"）。

**不补发**：GSE 低期间拨起的 RESET/ATT/FAIL_RESET 只记电平，GSE 恢复**不补一次动作**；要再拨一次。
这是"忽略其余 DI"的字面实现，也避免恢复瞬间突然复位。

### 2.3 边沿与电平

- `setLevel()` 返回 `true` 仅当电平确实变化；未变化时**不写** `ev`，调用方不必先清。
- RESET/ATT/FAIL_RESET 只在 `0 → 1` 且 GSE 高时产生一次动作；按住不放重复调用不会重复触发（用例 E1）。
- GSE/WR_EN 是电平量，任何一次变化都带 `effective`，供实例同步 `SolidifySink::setWriteEnabled()`。

### 2.4 初始电平

`DiscreteBank::reset()`：`GSE=1`、`FLASH_WR_EN=1`、其余 `0`（`mask=0x11`）。

> 写使能初始为高的原因：无板卡时上位机 `setChannel` 失败只告警不阻断；若默认低，
> 「一键固化」每台第一片都会 `fail:write_disabled`，把 TS14 已有的走查路径打断。

### 2.5 动作与协议命令的对应（15b 已落地为共用函数）

| DI 动作 | 目标机内部 | 代码位置 |
|---|---|---|
| `DiActionReset` | 与 0x03 同一函数 | `doResetInternal()`：`cycle=0`、`law.reset`、`wb/wave/miss` 复位 |
| `DiActionStop` | 与 0x02 同一函数 | `doStopInternal()`：`runEnabled=false`、撤 GO、重算状态 |
| `DiActionFailReset` | 清 FAULT | `doFailResetInternal()`：仅清"网络已建立"前提下的 FAULT |
| `DiActionFlashWrEnChanged` | `setWriteEnabled(effective)` | `doApplyDiscrete()` 每次同步，幂等 |

### 2.6 线程归属与调用链

```
UI 主线程：TsDiPanel 持有 DiscreteBank（唯一输入源）
        → 判定 (gse, writeEnabled, action)，emit discreteChanged(device, …)
        → UMSim_Convert::onDiscreteChanged() 按设备名找到该 FCC 的 2 个实例
        → TsInstance::applyDiscrete()（任意线程可调）
        → QMetaObject::invokeMethod(lambda, QueuedConnection)
实例线程：doApplyDiscrete() → 快照 + setWriteEnabled + 动作
```

- 同一 FCC 的两个 CPU 实例收到**同一份** `(gse, writeEnabled, action)`，不会各算一套；
- 实例线程没起来时：只更新快照，**动作不排队**——避免下次启动时突然复位/停机；
- `DiEvent::masked` 只在 UI 侧使用（面板显示"被屏蔽"），不下发。

### 2.7 0x02 的"无副作用"与 DI ATT 的差别

| 入口 | 未 GO 时 | 原因 |
|---|---|---|
| 0x02 命令 | **不停周期、不改任何状态**，仍回 `OK` | 00 §7 异常条款；未 GO 时控制律本来就在跑，照常停周期就不叫"无副作用" |
| DI `DIF_ATT` | **照常停控制律** | 它是独立硬件停止通道，GO 之前也必须有效；否则"没 GO 就停不下来" |

两者都走 `doStopInternal()`，差别只在**调用前是否检查 `goActive`**。`DIF_ATT` 与 0x02 的"同语义"指停止效果，
不包含 0x02 的命令守卫——这一点已在此固化，若飞控方另有口径只改 `doApplyDiscrete()` 一处。

### 2.8 0x01~0x04 复核结果

| 命令 | 复核后行为 | 与 00 §7 的差 |
|---|---|---|
| 0x01 | `goActive=true`、`runEnabled=true`、`goState=MANUAL`（原 NONE 时） | 无 |
| 0x02 | 已 GO：停周期 + 撤 GO + 回 `READY`；未 GO：无副作用、回 OK | **修正**：原实现未 GO 时也会停周期 |
| 0x03 | `cycle=0`（`cyclesRun` 同步）、变量回初值、GO 保持；不碰 `m_rt`/`m_cfgRx` | 补 `cyclesRun=0` |
| 0x04 | 复位 + 停止（无 0x02 守卫） | 无 |

### 2.9 面板行为（15c）

| 控件 | 行为 |
|---|---|
| GSE 复选框 | 电平；低时其余 4 路只记电平、状态栏显示"被 GSE 屏蔽" |
| 复位/停止/故障复位 | **可锁定按钮**：按下产生一次上升沿动作，按钮保持按下；再点一次复位为低，**再点起才触发第二次**（与"按住不重复"一致） |
| 写使能复选框 | 电平；状态栏直接给出"有效/无效（0x09 第一片将 fail:write_disabled）" |
| 恢复初始态 | `DiscreteBank::reset()` + 静默刷新控件 + `notifyAll()`；**只推电平，不触发动作** |
| BFCC 行 | 标题标"（无实例）"；点击只记面板与日志，不产生协议效果 |
| 卡片 tooltip | 每台补一行 `DI：GSE 高/低，写使能 有效/无效，最近动作，累计 N` |

---

## 三、判据对照（00 §7 TS15）

| 判据 | 结果 | 证据 / 后续 |
|---|---|---|
| 5 路 DI 逐一生效 | ✅ 逻辑层 + 实例 + 面板代码路径 | C3~C6、F1/F2；`doApplyDiscrete()` 四分支；面板 4×5 控件；界面实点待用户 |
| DI 未使能（GSE 低）时忽略其余 DI | ✅ | C3~C6、F3/F4；C7/C8 咬住"不补发"；面板状态栏显示"被屏蔽" |
| 写使能低时固化第一片回 `fail:write_disabled` | ✅ 代码路径 | `doApplyDiscrete()` 每次 `setWriteEnabled`；`TsSolidify.cpp:196`；面板/实跑待用户 |
| 脚本停止/复位有回执且状态变化 | ✅ 代码路径 + 探针 | 0x02/0x03/0x04 均回 `OK`；`ts15_probe --sequence` 已在目标机跑通（见 4.3） |
| 「停止」不改 `boot_seq`/`config_seq` | ✅ 代码审查 | `doStopInternal()` 只碰 `runEnabled/goActive/state` |
| 「复位」不重载配置 | ✅ 代码审查 | `doResetInternal()` 不碰 `m_rt`/`m_cfgRx`，只 `law/wb/wave/miss` |
| 4 台设备 × 5 路通道号 | ✅ | A3~A8、I4（20 个通道号互不重复） |

---

## 四、验证

### 4.1 15a 离线用例（本机真跑）

```
TS15 offline test: 55/55 passed, 0 failed
```

| 组 | 条数 | 内容 |
|---|---:|---|
| A | 11 | 设备/信号数、通道号（FCC2.ATT=10、BFCC.WR=28）、名字、最大通道 |
| B | 3 | 初始 GSE/WR_EN 高、其余低、`mask=0x11` |
| C | 11 | GSE 总门：三路动作被屏蔽、写使能随时间落、恢复不补发、重新拨起才触发 |
| D | 4 | RESET→reset、ATT→stop、FAIL_RESET→fail_reset、落下沿无动作 |
| E | 3 | 按住只触发一次、未变化不写 ev、松开再拨起触发第二次 |
| F | 6 | WR_EN 电平事件、GSE 低时屏蔽、`writeEnabled = GSE && WR_EN` 四组合 |
| G | 4 | 设备/信号越界不改状态、不写 ev |
| H | 8 | `setMask` 全置位/全清零、处理顺序（GSE 先落定）、事件截断、非法设备 |
| I | 5 | 设备独立性、20 通道唯一、`reset()` 恢复初始 |

### 4.2 15b/15c 检查

| 检查 | 结果 |
|---|---|
| `TsInstance.cpp` / `TsDiPanel.cpp` / `UMSim_Convert.cpp` g++ `-fsyntax-only` | ✅ 均 `exit=0` |
| `moc TsInstance.h` / `moc TsDiPanel.h` | ✅ 均 `0` |
| 两条 moc 产物编译 | ✅ 均 `0` |
| `vcxproj` / `.filters` XML | ✅ 均可解析 |
| `TsDiscrete.*` | ✅ ClCompile/ClInclude 各 1 次 |
| `TsDiPanel.*` | ✅ ClCompile 1 次；CustomBuild 4 配置；moc 编译项 Debug/Release 各 1；无 ClInclude 重叠 |
| 筛选器 | ✅ `Source Files` / `Header Files` / `Generated Files\Debug/Release` 均已定义 |
| 编码 | ✅ 源码/工程 BOM+CRLF；`.md`/`.py` 无 BOM+LF |
| 共享层回归 | 未动 `TsStatus/TsSolidify` 等纯逻辑层，ts08~ts14 不需重跑；15a 复跑 55/55 |
| MSVC `Debug\|x64` | ⏳ 待用户 |
| 界面实点（5 路 × 4 台） | ⏳ 待用户 |

### 4.3 目标机实跑（用户，2026-11-16）

`ts15_probe.py --sequence --cpu 0 --port 20001`，基线 `RUN|GO_ACTIVE`、boot=8：

| 步骤 | 结果 |
|---|---|
| 首条 0x02 | state `RUN` → `READY`，cycle 675 停住（基线已 GO，属正常停止） |
| 0x01 | 回 `OK`，`GO_ACTIVE` 置位，state `RUN` |
| 0x03 | 回 `OK`，cycle 归零、`GO_ACTIVE` 保持 |
| 0x02（GO 后） | 回 `OK`，`GO_ACTIVE` 撤、`READY`、200 ms 后 cycle 仍 0（冻结） |
| 0x04 | 回 `OK`，cycle=0、GO 撤 |

> **探针修正**：原 `--sequence` 把"首条 0x02 不停周期"当成固定判据，但基线已 GO（auto 模式或之前发过 0x01）
> 时这条本来就该停。现改为：基线无 `GO_ACTIVE` 才判"未 GO 无副作用"，否则打印 SKIP 并提示在 manual 模式重新上电再测。
> 目标机行为无需改动。

### 4.4 复跑命令

```
D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts15_test.exe \
  "docs/目标机仿真程序实施记录/tools/ts15_test.cpp" \
  UMSim_Convert/TargetSim/TsDiscrete.cpp \
  -IUMSim_Convert/TargetSim

python "docs/目标机仿真程序实施记录/tools/ts15_probe.py" --selftest
python "docs/目标机仿真程序实施记录/tools/ts15_probe.py" --sequence --cpu 0 --port 20001
```

---

## 五、审查结论

| 审查项 | 结论 |
|---|---|
| 会不把"被屏蔽"误当"已生效" | ✅ 不会：`masked=true` + `action=None`，电平与有效值分开查询；面板状态栏明说 |
| 按住 RESET 会不会每拍复位 | ✅ 不会：只在上升沿触发；E1/E2 咬死 |
| GSE 落下后还能不能写 Flash | ✅ 不能：`writeEnabled = GSE && WR_EN`；C2/F6，且实例每次同步 |
| 0x02 未 GO 会不会悄悄停周期 | ✅ 不会：先查 `goActive`，未 GO 直接回 OK（15b 修正） |
| 协议命令与 DI 动作会不会两套语义 | ✅ 共用 `doGo/doStop/doReset/doFailReset` |
| DI 调用会不会跨线程碰 socket/固化状态 | ✅ 不会：`applyDiscrete` 只投递，执行在实例线程 |
| 线程没起时 DI 动作会不会积压 | ✅ 不会：只更新快照，不排队 |
| `FAIL_RESET` 会不会清掉网络失败的 FAULT | ✅ 不会：`netOk=false` 时拒绝并记日志 |
| 复位会不会顺手重载配置 | ✅ 不会：`doResetInternal` 不碰 `m_rt`/`m_cfgRx` |
| 面板会不会把 BFCC 的动作当成生效 | ✅ 不会：行标题标"（无实例）"，日志写明"仅记录" |
| 恢复初始态会不会误触发复位/停止 | ✅ 不会：`QSignalBlocker` + `action=None` 只推电平 |
| 同一 FCC 的两个 CPU 会不会不一致 | ✅ 不会：主窗口按设备名一次分发给 2 个实例，值完全相同 |
| 设备号/信号号越界会不会写坏数组 | ✅ 不会：`valid()` 前置；G1~G4 |
| 通道号会不会与 `DiscreteMap.h` 漂移 | ✅ 不会：直接 include，`static_assert` 兜设备数/信号数 |
| 是否影响实时路径 | ✅ 没有：DI 不进 `runCycle`；`doApplyDiscrete` 只在事件到达时执行 |

**15a/15b/15c 代码审查通过；待 MSVC 编译与界面实点。**

---

## 六、遗留项

| 序 | 事项 | 说明 |
|---:|---|---|
| 1 | `DIF_FAIL_RESET` 能清的 FAULT 有限 | 目前 FAULT 只由 bind/join 失败置；运行期故障源在 TS16，本步只做"清标志 + 日志" |
| 2 | GSE 低期间拨动的开关不补发 | 仿真约定；实机地开信号在 GSE 恢复瞬间的行为需 A-4 实测 |
| 3 | 边沿/电平是对地开信号的抽象 | 不证明实机 `T_rst`/`T_stop` 脉宽与保持时间 |
| 4 | `DIF_ATT` 不套 0x02 的 GO 守卫 | 见 2.7；若飞控方要求"未 GO 时 ATT 也无效"，只改 `doApplyDiscrete()` 一处 |
| 5 | `TsInstance` 未做自动化测试 | 需要 QCoreApplication/事件循环；本步靠 moc + 语法检查 + 探针实跑 |
| 6 | 面板未做自动化 UI 测试 | 需人工按 §4.2 实点；TS17 可加"一键走查 5 路"的脚本化入口 |
| 7 | 面板最小宽度 380 | 与左侧 340 的实例栏同屏；小分辨率下需拖动分隔条，TS17 再调布局 |

---

## 七、能力边界

| 不能验证 | 原因 |
|---|---|
| PCI2374 板卡通路、端口位、引脚号 | 虚拟 DI，无板卡 |
| 电平极性（地/开） | 待飞控方；仿真只跟"高=有效"的内部约定 |
| `DIF_ATT` 逐台/同步下发合许 | 属上位机与实机，仿真只有单一来源 |
| 脉冲宽度与保持时间 | 纯状态机，无时序仿真 |
| 6 台同停/同复位的时序 | 本机回环，无网络抖动；需人工走查 |

> 本步覆盖"位定义 + 总门 + 边沿 + 写使能 + 实例动作 + dock 面板"，不覆盖板卡通路与实机时序。

---

## 八、下一步：TS16 故障注入开关

- 目标机加故障开关：`dropRate` / `stopTxAfterSec` / `corruptCfg` / `bpLimit` / `missPp` /
  `nvmHalfWrite` / `noAck` / `wrongSeq` / `ackDelayMs`；
- 面板放在现有「故障注入」Tab（当前空壳）；
- TS16 的故障源接进 `doFailResetInternal()` 的 `faultLatched`（本步已留位置）。
