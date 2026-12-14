# TS17 UI 完善与旧 data 摘除 · 执行记录

- 日期：2026-11-18
- 对应：`00-目标机仿真程序实施步骤.md` §7 TS17
- 性质：**17a 数据通道 / 17b 界面 / 17c 旧工程摘除**（一次交付）
- 结论：6 张 CPU 卡补齐 `bp k/m`、`tx/drop`、`rx 时刻` 与「暂停」；变量监视表按
  `实例 × 变量` 显示原始值/更新时间；报文日志带方向/命令/长度/hex（1 万行环、详细默认关）；
  配置路径可浏览、周期改后重载生效；旧 `data/` 已从 vcxproj/filters 摘除（文件保留）。
  **MSVC 编译与界面实跑待用户。**

---

## 一、口径（本步默认，未另开确认）

| # | 事项 | 结论 |
|---|---|---|
| 1 | 「暂停」语义 | **冻结控制周期**（不跑 `runCycle`），不动 `GO/runEnabled/状态`；状态帧照发；再点继续 |
| 2 | 变量表布局 | 行 = 实例 × 变量（6×8=48），列 = CPU/变量/地址/类型/值/更新时间 |
| 3 | 变量值宽度 | 快照只存前 8 字节；array/struct 显示前 8 字节 hex，超出加 `...` |
| 4 | 报文日志 | 主开关默认开；「详细（含周期帧）」默认关；表 1 万行、缓冲 5000、hex 前 24 字节 |
| 5 | 旧 `data/` | **只从 vcxproj/filters 摘除**，文件保留（按 00 原文"另日删除"） |
| 6 | 配置路径 | 新增「浏览…」，选中后自动停→载入→重建→启动；周期改后点「重载配置」生效 |

---

## 二、改动清单

| 文件 | 类型 | 改动 |
|---|---|---|
| `TargetSim/TsInstance.h` | 修改 | `VarValueSnap`；快照 `paused`；`varValues()`/`varCount()`/`setPacketLog()`/`setPaused()`；`packetLine` 信号；`logPacket()`/`updateVarSnap()`；变量/报文/暂停成员 |
| `TargetSim/TsInstance.cpp` | 修改 | 每拍更新变量原始值（只读已映射页）；报文日志（收/发/周期分类）；暂停分支；**过滤自身 TxFrame 回环**（修 parseErrors 虚增） |
| `UMSim_Convert.h` | 修改 | 报文槽、变量表/报文缓冲成员、`reloadConfig/buildVarRows/updateVarTable/flushPackets/applyPacketSettings/formatVarValue` |
| `UMSim_Convert.cpp` | 修改 | 卡片 `bp/tx/drop/rx` 与暂停按钮；变量表 6 列；报文页开关/清空；「浏览…」；报文批量写表；配置重载统一入口 |
| `UMSimConvertTools.cpp` | 修改 | 删除无用的 `#include "data/DataManager.h"` |
| `UMSim_Convert.vcxproj` / `.filters` | 修改 | 摘除 13 条旧 `data/` 登记（4 cpp + 2×2 moc + 4 CustomBuild + `enumMacro.h`）；删除空 `data` 筛选器定义 |

**未改**：`.ui`（控件用代码插入）、协议、NVM、故障面板（TS16c 已完成）。

---

## 三、设计口径

### 3.1 变量监视（17a）

- 实例线程每拍在 `runCycle()` 末尾（持 `m_mutex`）调用 `updateVarSnap()`：
  - 只读 `Memory::isMapped()` 的首尾地址，避免把"地址写错"算进 `Memory::unmappedReads`；
  - 存前 8 字节原始值（大端），与上次比较；变化时记 `m_varChangedAt[i]`；
  - 最多 32 个变量（`kMaxWatchVars`），下标与配置 `vars[]` 一致。
- UI `varValues()` 持锁拷贝，并按 `now - changedAt` 现算 `ageMs`（`0xFFFFFFFF` = 从未）。
- 表格只在**变量页可见**时刷新；值按 `sit_var_type_t` 格式化（u8/i8/u16/i16/u32/i32/f32/f64/bool；
  array/struct 显示 hex）。

### 3.2 报文日志（17a/17b）

- 实例侧 `logPacket(tx, cmd, data, len, periodic)`：
  - 主开关关 → 直接返回；
  - `periodic=true` 且未开「详细」→ 不记（TxFrame、状态帧）；
  - hex 只取前 24 字节，超出加 `...`。
- 采集点：`handleDatagram`（收）、`replyText`（发）、`sendCfgAckNow`（0x13）、
  `sendStatusFrame`（0x14，周期）、`sendDataFrame`（0xFFFF，周期）。
- UI：信号排队到主线程，先入缓冲（上限 5000，超出丢最旧并计数），每 500 ms 批量写表；
  表超 1 万行从头部批量删；只有停在底部时才自动滚屏。
- **顺手修**：目标机自己的 TxFrame 经组播回环回到本端口时，原来会被 `parseCmdFrame`
  判成 `BadHead`，每 10 ms 虚增一次 `parseErrors`。现在 `head=0xFFFF` 直接丢弃（详细模式下仍记报文）。

### 3.3 暂停（17b）

- `setPaused(bool)` 只写原子量；`onTick` 读到后重置调度器、跳过 `runCycle`，仍执行
  采样/写回/注入统计与状态帧刷新。
- 不改 `GO/runEnabled/state`：上位机侧仍看到 `RUN`，但数据帧停止（等同"数据中断"现象）。
- 按钮文案随快照切换「暂停/继续」；线程未启动时禁用。

### 3.4 CPU 卡（17b）

- 状态色：未启动/网络失败/上电中/SAFE_MODE/**暂停**/降级/运行中/就绪；
- 第二行：`boot N  active N(槽)  pending N`；
- 第三行：`bp k/m  tx N  drop N  rx Nms`（`drop = txDrop + 故障丢帧`）；
- 按钮：上电 / 清 NVM / 暂停（全部可用）；
- 详细统计（错号、未知命令、采集/写回/波形异常、DI/固化）仍在 tooltip。

### 3.5 配置路径与周期（17b）

- 「浏览…」选 XML → 写入路径框 → `reloadConfig()`（停 → 载入 → 重建 → 启动）；
- 周期 spin 的 tooltip 写明"改后点重载配置生效"；`reloadConfig()` 与「重载配置」按钮共用。

### 3.6 旧 `data/` 摘除（17c）

- 摘除登记：`ConfigInfo.cpp`、`DataManager.cpp`、`MulticastThreadWork.cpp`、`ParseDataWorker.cpp`、
  对应 Debug/Release moc、4 个 `CustomBuild` 头、`enumMacro.h`；
- `UMSimConvertTools.cpp` 里唯一一处 `#include "data/DataManager.h"` 已删（本来就没用到）；
- 文件仍在 `UMSim_Convert/data/`，按 00 原文"另日删除"；`configs/Multicast_Configs.xml` 保留。

---

## 四、判据对照（00 §7 TS17）

| 判据 | 结果 | 说明 |
|---|---|---|
| 6 张 CPU 卡：状态色 / boot / active-pending / bp k/m / tx-drop / rx 时刻 / 三个按钮 | ✅ | 卡片逐台独立；`rx` 显示"距最近收包 ms"或"从未" |
| 变量监视表（名称/地址/类型/值/更新时间） | ✅ | 48 行；只在变量页可见时刷新 |
| 报文日志（方向/命令/CPU/长度/hex，环形 1 万行） | ✅ | 缓冲 5000、表 1 万；详细默认关 |
| 故障面板 | ✅（TS16c） | 本步未改，输入区仍在「故障注入」Tab |
| 配置路径与周期设置 | ✅ | 路径可浏览；周期重载生效 |
| 旧 `data/` 从 vcxproj 摘除 | ✅ | vcxproj/filters 各 13 条；文件保留 |
| 6 台互不掩盖 | ✅（代码路径） | 卡片/变量/报文均带 CPU；每实例独立快照 |
| UI 单次刷新 < 5 ms | ⏳ 待实测 | 已做：变量表仅可见时刷新、报文 500 ms 批量写表、卡片只改文本；需用户实跑确认 |
| 日志不刷屏（详细报文默认关） | ✅ | 周期帧在实例侧就被过滤；默认只记命令/应答 |
| 关窗能干净停线程 | ✅（既有） | `~UMSim_Convert` → `stopAllInstances` → 各实例 `stop()` 阻塞收尾；本步未新增线程 |

---

## 五、验证

| 检查 | 结果 |
|---|---|
| `TsInstance.cpp` / `UMSim_Convert.cpp` / `UMSimConvertTools.cpp` / `main.cpp` g++ `-fsyntax-only` | ✅ 均 `exit=0` |
| `moc TsInstance.h` / `moc UMSim_Convert.h` | ✅ 均 `0` |
| 两条 moc 产物编译 | ✅ 均 `0` |
| vcxproj / filters XML | ✅ 可解析；无 `data\` 登记；无旧 `moc_Multicast/ParseData` |
| 源码残留 include | ✅ 除 `data/` 自身外，无 `data/DataManager.h`、`data/ConfigInfo.h` 引用 |
| 编码 | ✅ 源码/工程 BOM+CRLF（`UMSimConvertTools.cpp` 原为无 BOM 纯 ASCII，保持） |
| 16a 用例 | ✅ 36/36（本步未动故障逻辑） |
| MSVC `Debug\|x64` | ⏳ 待用户 |
| 界面实跑 | ⏳ 待用户 |

---

## 六、审查结论

| 审查项 | 结论 |
|---|---|
| UI 会不会做协议解析 | ✅ 不会：报文只显示 `cmd/len/hex`；变量值按配置 `type/width` 格式化；不解析 0x12/0x09 |
| 跨线程会不会传指针 | ✅ 不会：快照/变量/报文都按值拷贝；`packetLine` 只传 `QString` |
| 100 Hz 周期帧会不会拖垮 UI | ✅ 默认不记；开启详细后走缓冲 + 500 ms 批量写表，仍可能与用户滚动冲突（遗留） |
| 变量读取会不会污染未映射统计 | ✅ 不会：先 `isMapped` 首尾地址，未映射只置 `valid=false` |
| 暂停会不会伪装成协议停止 | ✅ 不会：只冻结周期；状态帧仍报 `RUN`，上位机会看到数据中断，属预期 |
| 自身 TxFrame 回环 | ✅ 已过滤，不再虚增 `parseErrors`；详细模式下仍可见 |
| 旧 data 摘除后能否链接 | ✅ 代码侧只有 `UMSimConvertTools.cpp` 一处无用 include，已删；其余引用都在 `data/` 内部 |
| 空 `data` 筛选器 | ✅ 已删定义，VS 不会显示空文件夹 |

**代码审查通过；待 MSVC 编译与界面实跑。**

---

## 七、遗留项

| 序 | 事项 | 说明 |
|---:|---|---|
| 1 | UI 刷新耗时未实测 | 目标 <5 ms；已做可见性/批量优化，需用户开 6 台 + 详细报文实测 |
| 2 | 详细报文下的表格性能 | 6 台 × 100 Hz 会产生大量行；缓冲 5000、表 1 万，可能仍卡；排障时建议只开单台 |
| 3 | 变量只显示前 8 字节 | array/struct 超出部分不显示；需要时扩 `VarValueSnap` 或加"查看完整" |
| 4 | 暂停是仿真便利，不是协议命令 | 上位机侧看到的是"数据中断"，不是"暂停"状态 |
| 5 | 旧 `data/` 文件仍在磁盘 | 按 00 原文保留，另日删除；`configs/Multicast_Configs.xml` 也未删 |
| 6 | 报文"收"包含自身应答回环 | 0x44AA 回环会显示为"收"；已不计 parseError，但未单独标记"回环" |

---

## 八、能力边界

| 不能验证 | 原因 |
|---|---|
| 界面在真实分辨率/缩放下的布局 | 需人工走查 |
| UI 刷新在低配机上的耗时 | 需实机计时 |
| 报文 hex 与真实链路的逐字节一致性 | 只抓本机回环 |
| 变量值与实机内存的一致性 | 仿真是文件/内存模型 |

---

## 九、下一步：TS18 联调走查

- 按 00 §8 的 24 条用例逐条执行，写 `TS18-联调走查.md`（操作、观测、结论、日志）；
- 与 `fake_target.py` 做差异清单；
- 失败项定位到文件/行号，遗留项进 `00-进度台账`。
