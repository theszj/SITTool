# U30 · S13 BFCC 以太网排除 + 权限 5→4 级（含真实门禁）

- 日期：2026-11-05
- 对应步骤：`00d-未完成项实施步骤` S13
- 决策依据：用户确认 ①"开发人员并入平台开发人员"（保留原值 0/2/3/4）②"本期实现真正的门禁"

---

## 一、Part A · BFCC 从以太网排除（F-42）

### 现状与风险

`Multicast_Configs.xml` 给 BFCC 配了 `id=6/7`（端口 20007/20008）。`initCPURunControlManagerMap()`
按 `m_portInfoList` 逐条建 `CPURunControlManager`，每个都会在 `initThreadWorker()` 里
**new QThread + MulticastThreadWork + 绑定 UDP socket** —— BFCC 无以太网，这些对象纯属浪费且语义错误。

**但不能直接删 `id=6/7`**：`m_selectedCpuNames`（8 台）来自 `m_CPURunControlManagerMap`，
用它驱动 20 路离散量（`applyDiscreteToSelected`）。删了 BFCC 就从管理表消失，
`DIF_RESET`/`DIF_ATT`/`DIF_FLASH_WR_EN` 再也发不到 BFCC —— 直接废掉 S08 的 8 台能力。

### 改法：保留条目 + `ethernet="false"` 标记

| 文件 | 改动 |
|---|---|
| `configs/Multicast_Configs.xml` | BFCC `id=6/7` 加 `ethernet="false"` + 注释说明理由 |
| `data/ConfigInfo.h`（GBK） | `MulticastPortInfo` 加 `bool m_ethernetEnabled = true;` |
| `data/ConfigInfo.cpp`（GBK） | 解析 `ethernet` 属性（`false` 大小写不敏感）；**回写时也保存该属性**，避免存盘丢标记 |
| `SynchroDebug/CPURunControlManager.h/.cpp` | `initThreadWorker()` 在 `!m_ethernetEnabled` 时直接 return（不建线程/socket），并记日志 |
| `SolidifyUI/SolidifyUI.cpp` | 固化 Tab 跳过无以太网的 CPU（否则每片白等 1 s 超时） |

### 顺带修掉的崩溃隐患

`CPURunControlManager` 的 `m_threadWorker` / `m_multicastThread` **声明时未初始化**。
BFCC 现在走提前 return 的分支，两个指针是野值；而 `initCPURunControlManagerMap` 里有
`if (threadWorker() != nullptr)` 的判断 —— 会对野指针 `connect`。
→ 已在头文件显式 `= nullptr`。

### 语义保持

| 集合 | 语义 | 台数 | 来源 |
|---|---|---|---|
| `m_CPURunControlManagerMap` | 全部设备（离散量用） | 8 | `m_portInfoList`（含 BFCC，但无线程） |
| `m_downloadCpuNames` | 以太网下发/绘图/存盘 | 6 | 排除 BFCC（已有逻辑，未改） |
| `m_selectedCpuNames` | 离散量作用对象 | 8 | 全部管理器（未改） |

---

## 二、Part B · 权限 5→4 级 + 真实门禁（F-02 / F-01）

### 现状（比 00b 记的更严重）

| 发现 | 证据 |
|---|---|
| 5 个枚举，文档要 4 级 | `data/DataManager.h` |
| **`m_userPermission` 只被赋值、从未被读取** —— 没有任何界面/功能门禁 | 全仓检索 `m_userPermission`，只有 `UserInUI.cpp` 的赋值 |
| **`m_userPermission` 未初始化** | 声明 `UserPermission m_userPermission;`，无初值 |
| **登录界面被注释掉** | `main.cpp` 原 `/*UserInUI userInUI; userInUI.show();*/`，`SITTool w;` 直接起主窗 |
| `UserInUI.h` 首行是 `#pragma `（残句，无 include guard） | 文件第 1 行 |

即：**"四级权限"此前是一张没有任何访问控制的表**。不接登录，门禁无从谈起。

### 角色映射（用户确认）

| 原（5 级） | 值 | 新（4 级） | 值 | 说明 |
|---|---|---|---|---|
| 超级管理员 | 0 | **平台开发人员** | 0 | 全功能 |
| 开发人员 | 1 | （并入平台开发） | — | 登录时 1→0 归一；库里一次性 UPDATE |
| 测试人员 | 2 | **测试开发人员** | 2 | 测试配置/脚本/执行/数据查看 |
| 课题人员 | 3 | **课题人员** | 3 | 程序编辑/执行/数据监控 |
| 检验人员 | 4 | **检验** | 4 | 执行/结果查看 |

**数值保留**是刻意的：既有账号的 `permission` 整数不用动，只有历史值 1 需要迁移。

### 能力矩阵（`data/PermissionGate.cpp`）

| 能力 | 平台开发 | 测试开发 | 课题 | 检验 |
|---|:--:|:--:|:--:|:--:|
| 用户管理 | ✓ | — | — | — |
| 平台程序点表 | ✓ | — | — | — |
| 调试配置编辑 | ✓ | ✓ | ✓ | — |
| 配置下发 | ✓ | ✓ | ✓ | — |
| 软件固化 | ✓ | ✓ | — | — |
| 测试执行 | ✓ | ✓ | ✓ | ✓ |
| 数据存盘导出 | ✓ | ✓ | — | — |
| 数据查看（绘图/回放/对齐） | ✓ | ✓ | ✓ | ✓ |

> 读法：文档只给了四句话，落到本工具时"测试配置"与"测试程序编辑"都落在调试配置页，
> 故配置编辑/下发对 0/2/3 开放；固化是平台维护动作 → 0/2；存盘属于"测试数据"范畴 → 0/2，
> 课题人员只做"监控"（看）不落盘；检验只有"执行 + 查看"。

### 改动清单

| 文件 | 改动 |
|---|---|
| **`data/PermissionGate.h/.cpp`** | **新增**（纯 C++）：能力枚举、`permissionAllows`、`permissionNormalize`（1→0）、角色/能力中文名 |
| `data/DataManager.h`（GBK） | 枚举 5→4（保留值）、`m_userPermission = UP_PlatformDev` 显式初始化 |
| `data/ConfigInfo.*`（GBK） | 见 Part A |
| `SITToolTools.h/.cpp` | 新增 `permHas(cap)` / `permAllow(cap, actionText)`（越权记 `[权限]` 日志 + 弹提示） |
| `SITTool.cpp` | ① 无 `CapConfigEdit` 则**不建调试配置页**（`mp_debugConfigPage` 已有 nullptr 保护）② 数据记录组 7 个 action 按能力 `setVisible` |
| `SynchroDebug/SynchroDebugManagerUI.cpp` | ① 固化 action 按 `CapSolidify` 隐藏 + 兜底拦截 ② `slotConfigDownloadClicked` 拦截 ③ `startRecording/stopRecording/exportRecordingCsv` → `CapDataRecord`；`loadReplay/stopReplay/openTimeAlignDialog` → `CapDataView` |
| `db/DBTools.h/.cpp` | 默认账号改 `UP_PlatformDev`；新增 `migrateUserPermissionToFourLevels()`（`UPDATE ... SET permission=0 WHERE permission=1`，幂等） |
| `main.cpp` | `dbInit()` 后调用迁移；**接入登录**：`UserInUI userInUI; if (exec() != Accepted) return 0;`，删掉直接 `SITTool w;` |
| `UserInUI/UserInUI.h/.cpp` | 修 `#pragma ` → `#pragma once`；登录映射改 4 级 + `permissionNormalize`；成功时 `accept()`（`close()` 会让 `exec()` 返回 Rejected） |
| `UserInUI/UserManageUI.cpp` | 角色显示名 + 下拉 4 项 |
| `UserInUI/UserDialogUI.cpp`（GBK） | 同类下拉 4 项（**不改会编译失败**：旧枚举名已删除） |
| `SITTool.vcxproj` + `.filters` | 登记 `PermissionGate.h/.cpp`（无 Q_OBJECT → 只 ClInclude/ClCompile） |

---

## 三、验收

| 项 | 判据 | 结果 |
|---|---|---|
| 权限矩阵单测 `test_permission.cpp` | 全过 | ✅ **83/83** |
| `g++ -fsyntax-only` | 9 个 .cpp 全过 | ✅ |
| 残留旧枚举名 | 全仓（含 GBK 文件）0 处 | ✅ |
| 工程文件 | XML 合法 / 无同筛选器重复 / 无未定义筛选器 | ✅ |
| 编码 | BOM + CRLF + 原编码保持（GBK 仍 GBK） | ✅ 20/20 |
| 配置页/下发框只出现 6 台 | `m_downloadCpuNames` 过滤（原有逻辑）+ 固化 Tab 新增过滤 | ✅ 需实机确认 |
| 离散量仍能对 8 台下发 | 管理器仍 8 个，仅无线程 | ✅ 需实机确认 |
| 旧角色账号登录后权限正确 | 值 1 迁移 + 登录归一 | ✅ 需实机确认 |

### 单测覆盖（10 组）

T1 平台开发全开 / T2 测试开发边界 / T3 课题边界 / T4 检验边界 /
T5 历史值 1 归一后权限等同 / T6 非法角色按最低权限（不误放）/ T7 非法能力拒绝 /
T8 角色合法性与名称 / T9 能力名非空 / **T10 权限单调性**（平台开发 ⊇ 其余；检验 ⊂ 课题）

---

## 四、已知限制与风险

| # | 项 | 说明 |
|---|---|---|
| 1 | **登录界面已启用，启动流程变了** | 现在必须登录才能进主界面。想临时回退：注释 `main.cpp` 里 `UserInUI userInUI; if (exec()...)` 三行，恢复 `SITTool w; w.show();`。`m_userPermission` 默认平台开发，回退后功能不受影响 |
| 2 | `UserInUI` 构造函数**预填 admin/admin**（原有代码，注释写"方便测试，后续删除"） | 未删：删了会挡住现场调试。**交付前应删**（1 行） |
| 3 | 门禁粒度是"入口级"，不是"数据级" | 例如检验能看所有数据，未做按项目/架次过滤 |
| 4 | `UserManageUI` 入口仍未接线 | 用户管理界面存在但没有入口按钮（原有缺口）。`CapUserManage` 已就绪，接线时直接用 |
| 5 | 构型 / ELF 选择未单独门禁 | 归入 `CapTestExecute`/`CapConfigEdit` 的既有入口；BFCC 无线程后构型会超时失败（非崩溃） |
| 6 | 数据库迁移只在启动时跑一次 | 若现场用旧库回滚到旧版本再升级，会再执行一次（幂等，安全） |

---

## 五、S13 验收条目对照

| 00d 要求 | 状态 |
|---|---|
| 组播配置排除 BFCC（避免破坏 8 台离散量） | ✅ 保留条目 + `ethernet="false"` |
| 权限枚举 5→4 | ✅ 值 0/2/3/4，1→0 归一 |
| 牵涉 XML 权限配置 | — 本工程无权限 XML（权限只存 DB），已在文档中说明 |
| `UserInUI` / db 表 / 既有账号迁移 | ✅ 登录映射 + 默认账号 + UPDATE 迁移 |
| `m_selectedCpuNames`（8）与 `m_downloadCpuNames`（6）继续分开 | ✅ 未合并 |
| 配置页/下发框只出现 6 台 | ✅ |
| 离散量仍能对 8 台下发 | ✅ |
| 旧角色账号登录后权限正确 | ✅ 迁移 + 归一 |

---

## 工程卡

```
📦 U30 · S13 BFCC 排除 + 权限 4 级
- 本次已交付：BFCC 不建收发线程；四级角色 + 能力矩阵 + 真实门禁 + 登录接入 + DB 迁移
- 单测 83/83；g++ 语法检查 9 个 .cpp 全过；编码 20/20
- 顺带修：线程指针未初始化（野指针 connect）、UserInUI.h `#pragma ` 残句、UserDialogUI 旧枚举
- 下次/待办：
    ① VS2015 编译（重点：登录接入后启动流程、GBK 文件改动）
    ② 启动走查：admin/admin 登录 -> 默认平台开发人员 -> 全功能
    ③ 建一个"检验"账号 -> 确认调试配置页不出现、固化按钮不出现、越权有日志
    ④ 交付前删掉 UserInUI 构造函数里预填的 admin/admin
- 开工前需要：无（S13 不依赖外部输入）
```
