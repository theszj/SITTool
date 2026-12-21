# U52 · BFCC 可配置隐藏、默认 FCC1 日志与一键构型重构

- 创建日期：2026-12-18
- 适用范围：上位机 `SITTool`（[SITToolTools.h](file:///e:/Project/VS_Project/SITTool/SITTool/SITToolTools.h)、[SITToolTools.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SITToolTools.cpp)、[SITTool.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.cpp)、[ConnectConfigUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/TestRunControlUI/Setting/ConnectConfigUI.cpp)、[ElfFileChoiceUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/Elf/ElfFileChoiceUI.cpp)、[SynchroDebugManagerUI.ui](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.ui)、[SynchroDebugManagerUI.h](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.h)、[SynchroDebugManagerUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.cpp)、[SITTool.vcxproj](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.vcxproj)、[SITTool.vcxproj.filters](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.vcxproj.filters)）
- 协议与下位机改动：**无**（新增 `0x15` 取消构型指令放在下一里程碑 U53）

---

## 一、改动说明

### 1. BFCC 全界面可配置隐藏（支持随时通过配置恢复）
- **配置开关**：`configs/SITTool.ini` 新增 `[UI] showBFCC=false`（默认隐藏）；由 [SITToolTools.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SITToolTools.cpp) 统一提供 `isBfccVisible()` 与 `isBfccName()`。需要重新显示时，只需将该项改为 `true` 并重启软件即可恢复，无需改动代码。
- **4 处隐藏落点与数据保护**：
  1. **通信配置**（[ConnectConfigUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/TestRunControlUI/Setting/ConnectConfigUI.cpp)）：`initUI()` 隐藏 BFCC 分组；同时修复原保存逻辑 `clear()` 重写导致丢失隐藏分组和 `id`/`ethernet` 属性的缺陷，改为按 `(FCCName, DataType)` 原地更新端口号。
  2. **ELF 变量表**（[ElfFileChoiceUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/Elf/ElfFileChoiceUI.cpp)）：`initUI()` 跳过 `BFCCCPU1`/`BFCCCPU2` 页签；保存配置时从原 `m_elfDirMap` 复制初始化，不丢失已配置的 BFCC 路径。
  3. **构型状态区**（[SynchroDebugManagerUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.cpp)）：`initFccNameUI()` 隐藏 `BFCCGroupBox`（`FCC1/FCC2/FCC3` 维持原 2 列网格），`bindStructureButtons()` 跳过隐藏分组。
  4. **日志按钮与日志界面**（[SITTool.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.cpp)）：`initDockWidgets()` 在 `!isBfccVisible()` 时跳过创建 BFCC 的 `CDockWidget`（日志页）与 Ribbon「BFCC控制台」按钮。

### 2. 启动默认跳转至 FCC1 日志显示界面
- [SITTool.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.cpp) 在创建完各 FCC 日志 `CDockWidget` 后，定位 `FCC1` 对应 Dock 页调用 `setAsCurrentTab()`，确保启动软件默认聚焦「FCC1控制台」（不再停在最后一个加入的控制台页面）。

### 3. 删除旧「一键构型」弹窗，改为直发全部构型 + 左侧 A1 小按钮
- **界面布局**（[SynchroDebugManagerUI.ui](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.ui)）：在「构型状态：」同行右侧新增 `一键构型` 按钮（`structureAllBtn`，`28 px` 高、`maxWidth=110`，与下方「去配置 →」上下对齐同风）。
- **逻辑收口**（[SynchroDebugManagerUI.cpp](file:///e:/Project/VS_Project/SITTool/SITTool/SynchroDebug/SynchroDebugManagerUI.cpp)）：Ribbon「一键构型」与左侧 `structureAllBtn` 统一调用 `oneClickStructureAll()`，取消弹窗直接向全部可见通信 CPU（`FCC1CPU1..FCC3CPU2`）重新下发 `0x08` 构型（有则直接发送并写日志摘要，0 台有 ELF 时提示前往「ELF 变量表」配置）。
- **死代码彻底清理**：从 [SITTool.vcxproj](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.vcxproj)、[SITTool.vcxproj.filters](file:///e:/Project/VS_Project/SITTool/SITTool/SITTool.vcxproj.filters) 与磁盘彻底移除 `OneClickStructureUI.h` / `OneClickStructureUI.cpp` / `OneClickStructure.ui` 及生成的 `ui_OneClickStructure.h` / `moc_OneClickStructureUI.cpp`。

---

## 二、自检与验证

| 检查项 | 执行方式 | 结果 |
| --- | --- | --- |
| 编码校验 | PowerShell 核查 UTF-8 BOM + CRLF | 全部 7 个 `.h/.cpp` 文件均为 `BOM=True CRLF=True` |
| XML 合法性校验 | PowerShell `[xml]` 解析 `.vcxproj`/`.filters`/`.ui` | 全部 3 个 XML 文件解析合法；工程全量搜索无 `OneClickStructure` 残留 |
| VS2015 全量编译链接 | `MSBuild.exe SITTool.sln /t:SITTool /p:Configuration=Debug /p:Platform=x64 /m /nologo /v:minimal` | 退出码 `0`（0 编译错误，仅既有第三方头 `C4005` 宏重定义告警）；生成最新 `x64\Debug\SITTool\SITTool.exe`（`2026/12/18 18:13:15`，`10,722,304` 字节） |
| 界面走查 | 待用户实测 | 待用户走查 BFCC 显隐开关、默认 FCC1 日志、通信配置保存、无弹窗一键构型 |
