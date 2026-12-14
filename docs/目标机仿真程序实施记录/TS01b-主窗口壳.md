# TS01b 主窗口壳 · 执行记录

- 日期：2026-11-11 11:10
- 对应：`00-目标机仿真程序实施步骤.md` TS01b
- 性质：**只换界面壳，不接协议/不建实例**
- 结论：旧 UMSim 的 8 路接收 + 8 路解析线程已停建；新主窗口为「顶部运行控制 + 左侧 6 张 CPU 卡 + 右侧 日志/变量/报文/故障 四页签」。uic、moc、g++ 语法检查全部通过；**MSVC 编译与界面实机观感待用户确认。**

---

## 一、为什么先做壳

TS02 起的协议层、TS04 起的实例都需要一个能显示日志与 6 台状态的容器。先把壳立起来，后面每步都能「看得见」；同时把旧的 16 个线程停掉，避免它们继续占用端口、刷日志、干扰后续调试。

---

## 二、改动清单

| 文件 | 改动 |
|---|---|
| `UMSim_Convert.ui` | **整体重写**：顶部 `runGroupBox`（全部启动/全部停止/周期/配置文件/重载）；左侧 `leftPanel`（6 卡容器 `cpuCardLayout`）；右侧 `mainTabWidget`（日志/变量监视/报文/故障注入）；底部 `statusBar` |
| `UMSim_Convert.h` | 删除旧线程成员与 4 个信号；新增 `CpuCardUi` 结构、`m_cpuCards`、`initTargetSim()`、`createCpuCard()`、`appendLog()`、`setStatusSummary()` |
| `UMSim_Convert.cpp` | **整体重写**：删 `initThreadWorker()` 的 8+8 线程创建与 `DataManager::initConfigInfo()`；实现 6 卡构建、表头、日志、按钮占位 |
| `.gitignore` | 追加 `UMSim_Convert_old/`（与 `SITTool_old/` 同组） | 基线备份不入库（housekeeping，非功能改动） |
| 旧 `data/` 文件 | 保留在工程里（仍参与编译），但主窗口不再 include / 不再实例化 |

### 2.1 删掉的东西

| 旧内容 | 处置 | 原因 |
|---|---|---|
| 8 × `MulticastThreadWork` + 8 × `QThread` | 删除 | 那是 UMSim 数据接收，与调试链路无关 |
| 8 × `ParseDataWorker` + 8 × `QThread` | 删除 | UMSim 数据解析，同上 |
| `DataManager::getInstance()->initConfigInfo()` | 删除 | 不再读 `Multicast_Configs.xml`；TS03 改读 `TargetSim.xml` |
| 4 个跨线程 start/stop 信号 | 删除 | 无接收者；grep 全工程无外部引用 |
| 旧「发送方式 / ICD 发送 / ICD 接收」页 | 删除 | 功能被目标机仿真替换（用户已确认彻底替换） |

### 2.2 新界面结构

```
┌──────────────────────────────────────────────────────────────┐
│ 运行控制  [全部启动][全部停止] 周期[10 ms] 配置[....][重载] 0/6 在线 │
├───────────────┬──────────────────────────────────────────────┤
│ 目标机实例     │ [日志] [变量监视] [报文] [故障注入]            │
│ ┌───────────┐ │ ┌──────────────────────────────────────────┐ │
│ │ CPU0  FCC1CPU1  未启动 │ │ 11:10:00.123 TS01b：界面壳就绪…        │ │
│ │ boot - active - pending - │ │                                          │ │
│ │ 断点 -/-  帧 0  丢 0      │ │                                          │ │
│ │ [上电][清NVM][暂停]       │ │                                          │ │
│ └───────────┘ │ └──────────────────────────────────────────┘ │
│      … ×6     │                                              │
├───────────────┴──────────────────────────────────────────────┤
│ 状态栏：就绪（TS01b 界面壳）                                   │
└──────────────────────────────────────────────────────────────┘
```

- 6 张卡的按钮**全部禁用**，ToolTip 标明启用步骤（上电 TS06 / 清 NVM TS05 / 暂停 TS11）；
- 日志框 `maximumBlockCount = 10000`，防止长时间运行吃内存；
- 变量表 5 列、报文表 6 列，表头已在代码里设好，TS04 起填数据。

---

## 三、验证结果

| 检查 | 方法 | 结果 |
|---|---|---|
| `.ui` XML 合法 | `xml.etree` 解析 | ✅ |
| uic 生成 | Qt 5.15.2 `uic.exe` | ✅ `UIC_OK`，生成 `ui_UMSim_Convert.h` |
| uic 成员齐全 | 在生成头里 grep | ✅ `runGroupBox/cycleSpin/statusSummaryLabel/cpuCardLayout/mainTabWidget/logEdit/varTable/packetTable` 全在 |
| moc 解析 | Qt 5.15.2 `moc.exe` 对 `UMSim_Convert.h` | ✅ `MOC_EXIT=0`（嵌套 `CpuCardUi` 与 `nullptr` 均可解析） |
| C++ 语法 | `g++ -std=c++11 -fsyntax-only -fpermissive -w` + Qt/common include | ✅ `EXIT=0`，无输出 |
| 旧线程符号 | grep 主窗口 | ✅ `initThreadWorker/QThread/MulticastThreadWork/ParseDataWorker/DataManager` 命中 0 |
| 编码 | 字节检查 | ✅ `.h/.cpp` UTF-8 BOM + CRLF；`.ui` UTF-8 无 BOM + CRLF（与旧文件一致） |

> 说明：g++ 检查使用的是**临时 uic 输出**（`.workbuddy/tmp/ui_UMSim_Convert.h`），不会污染工程的 `GeneratedFiles/`；VS 构建时 uic 会按 `.vcxproj:271-283` 重新生成。

---

## 四、判据对照

| TS01b 判据 | 结果 |
|---|---|
| 启动显示新壳 | ⏳ 待用户运行观感确认 |
| 不再创建旧解析线程 | ✅ 代码路径已删；grep 0 |
| 窗口可关闭、日志可写 | ✅ 日志追加接口已实现；关窗无线程可等 |
| 4 配置编译通过 | ⏳ 待用户 VS2015 编译 |

---

## 五、审查结论

| 审查项 | 结论 |
|---|---|
| 是否碰协议/端口 | ❌ 未碰；本步零 socket |
| 是否引入新 `Q_OBJECT` 类 | ❌ 无；沿用 `UMSim_Convert`，moc 条目不变 |
| 是否改 moc 命令行 | ❌ 未改 |
| 是否破坏旧文件编码 | ✅ 只改主窗口 3 个文件；旧 `data/` 未动 |
| 是否可回滚 | ✅ `UMSim_Convert_old` 里 3 个原文件可直接覆盖回来 |

**审查通过。** 仍需用户编译一次并启动看布局；若卡片高度/日志页有观感问题，告诉我具体现象再调 `.ui`。

---

## 六、下一步

**TS02 协议编解码层**：新增 `TargetSim/TsProtocol.h/.cpp`（纯 C++、无 Qt），实现命令帧、`CfgAck`、`DebugStatus`、`TxFrame`、`FragHeader` 的编解码，并做自检 + 与 `fake_target.py --dryrun` 逐字节对拍。

> 本步不动网络；等 TS02 自检通过，TS03 再做内存/配置表，TS04 才起 socket。
