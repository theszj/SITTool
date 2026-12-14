# U23 程序点自动推导 + Tab 改名 · 执行记录

> 所在整体计划的进度、未闭环问题与决策记录见 **`00-进度与问题台账.md`**。
> 前一步（采集/写回接 ELF 选变量）见 **`U22-采集写回接入ELF选变量.md`**。

- 日期：2026-10-27
- 对应：调试配置页重构**第 3 步**（程序点表转自动推导）+ **第 4 步**（Tab 改名）
- 性质：新增 2 文件（纯逻辑推导层）+ 改 4 文件 + 工程登记 2 条 + 新增 1 个错误码；
  纯逻辑与 UI 均通过编译检查

---

## 一、结论先行

| 项 | 结果 |
|---|---|
| 「程序点」Tab | **已删除**（连带「导入程序点」按钮、勾选框逻辑、addr 回填） |
| `points[]` | 改为**编译期自动推导**（`DcPointDerive`），界面无任何输入口 |
| 只读「配置预览」 | 已加在**页面底部**（点表 + 槽位占用 + 地址门禁摘要），随当前编辑 CPU 刷新 |
| Tab 名 | `采集 / 写回 / 波形` → **`变量采集 / 常值写回 / 波形注入`**，每个 Tab 补 tooltip 说明 |
| 字节流 | 同一份输入，推导结果与旧手工表**逐字节一致**（测试 V5-05 锁定） |
| 纯逻辑测试 | **323/323**（新增 u23 45 条 + 回归 278 条） |

**为什么把第 4 步并进第 3 步**：Tab 改名与删「程序点」Tab 是 `initTables()` 里同一行
`tabNames[]`，分两次做等于改两遍；台账第三章也写明"若第 3 步先做，程序点一项直接去掉"。

---

## 二、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| **新增** | `data/debugconfig/DcPointDerive.h/.cpp` | 纯 C++：`dcCollectPpUsage()` / `dcDerivePoints()` / `dcApplyDerivedPoints()` / `dcDutyMaskText()` |
| 修改 | `data/debugconfig/DebugConfigValidator.h` | 新增错误码 `DC_E_PP_OVER_BP_LIMIT`（追加在 enum 末尾，不打乱既有顺序） |
| 修改 | `data/debugconfig/DebugConfigValidator.cpp` | ① `dutyMask == 0` 放宽为合法（见第四节 D-08）② 新错误码的 ASCII 名与中文文案 |
| 修改 | `DebugConfigUI/DebugConfigUI.h` | 删 `refreshPointAddr` / `slotImportPointsFromProfile` / `mp_btnImportPoints`；加预览区 4 个控件、`decodeTablesInto` / `refreshPreview`、`m_deriveErrors` / `m_lastGate`、`derivedPoints()` / `lastGateResult()` 两个只读访问器 |
| 修改 | `DebugConfigUI/DebugConfigUI.cpp` | 见下方"逐项改动" |
| 修改 | `SITTool.vcxproj` / `.filters` | +1 ClCompile / +1 ClInclude |

### 2.1 `DebugConfigUI.cpp` 逐项改动

| 位置 | 改动 |
|---|---|
| `columnHeadersCn()` | 删 `case 1`（程序点 6 列表头）；2/3/4 的注释改为新 Tab 名 |
| `initTables()` | 循环 `g = 1..4` → **`g = 2..4`**；`tabNames`/`tabHints` 改成 5 元素（下标 0/1 留空，组别编号不偏移）；`setTabToolTip(g-2, 说明)`；删程序点只读列、删 enable 勾选框分支 |
| 构造函数 | 删「导入程序点」按钮及其 connect；`mainLayout->addWidget(group, 1)` 之后插入预览区（`QGroupBox` + `QLabel` + `QTableView`，`setMaximumHeight(190)`） |
| `loadCpuToTable()` | 不再灌 group 1 的表格；先 `dcApplyDerivedPoints()` 再 `setItems(2..4)`；末尾 `refreshPreview()` |
| `rebuildTable()` / `syncTableToModel()` | 删 `group == 1` 的 enable 勾选框处理；删"重建后刷 ppId 候选"（改由 `refreshPreview()` 统一刷，避免每次重建都白跑一遍推导） |
| `currentGroup()` | `index + 1` → **`index + 2`**（三个 Tab 的 0/1/2 对应组别 2/3/4） |
| `refreshPointAddr()` | **整个删除**，由 `decodeTablesInto()` + `refreshPreview()` 取代 |
| `refreshPpIdDelegates()` | 数据源从"程序点表里 enable 的行"改为"**推导结果**"；推导为空时退用平台表里 `enable=true` 的点（否则新加第一行时下拉是空的） |
| `slotImportPointsFromProfile()` + `dutyMaskFromRole()` | **整个删除**（`dutyMaskFromRole` 只有它一个调用者，留着会触发 `-Wunused-function`） |
| `slotAddRow()` | 新行 `ppId` 默认值改为"推导结果第一个点（没有则平台表第一个启用点）"；删 `refreshPointAddr()` 调用 |
| `appendPickedVars()` | 默认 `ppId` 改用独立的 `hasDefault` 标志——**原来用 `defaultPpId == 0` 判"没取到"是错的，因为 ppId 0 是合法点**（平台表里 0 就是第一个注入点） |
| `slotPickVariables()` | 前置检查从"有没有启用的程序点行"改为"推导结果或平台表里有没有可用点"，提示文案改为指向 Ribbon「调试配置 - 平台表」 |
| `applyValidation()` | 逐台校验时**先按当前平台表重推 points[]**（否则"平台表改了地址但没切过那台 CPU"会拿旧地址通过校验）；推导错误并入阻断项 |
| `readConfigFromTables()` | 删 `decodePoints`，改 `dcApplyDerivedPoints()` |
| `slotReloadPlatformProfile()` | 重载平台表后对**所有** CPU 重推 points[]，再刷预览 |
| 所有 `for (g = 1; g <= 4; ...)` | 统一改 `g = 2..4`（共 8 处） |

---

## 三、推导口径（=`DcPointDerive` 的行为）

| 字段 | 来源 | 备注 |
|---|---|---|
| `pp_id` | `samples[]`/`writes[]`/`waves[]` 里出现的 `ppId` 去重 **∪** `CycleHeartbeat` 的 `entryPpId`/`exitPpId` | 空配置也有心跳点（当前平台表是 1/2） |
| `addr` | 平台表 `<Point id=ppId addr>` | 未登记 → `0`，交给地址门禁报 `PP_NOT_IN_PROFILE` |
| `enable` | 恒 `true` | 进了集合即启用 |
| `prio` | 平台表 `<Point prio>` | 界面不显示，预览里可见 |
| `trigger_cycle` | 恒 `0` | 台账 D-02 |
| `duty_mask` | 有 `sample` → bit0、`write` → bit1、`wave` → bit2；都没有 → `0` | `0` = 仅心跳，见 D-08 |

### 3.1 三个必须知道的设计选择

**① 输出顺序 = 平台表登记顺序**，不是 `ppId` 升序。

`points[]` 段的顺序会进字节流（`DebugConfigCompiler.h` 第 3 条）。旧的手工表是"导入程序点"
按 profile 顺序生成的，所以按登记顺序输出才能让同一份输入推出**逐字节相同**的字节流。
未登记的点追加在末尾、按 `ppId` 升序（保证确定性）。

**② 不读 `cfg.points`**。推导完全由三类条目 + 心跳决定，输入里带的旧 `points` 一律忽略。
这样删掉界面表之后，"配置 XML 里的残留行"不会再影响结果，
`DC_E_PP_NOT_ENABLED` / `DC_E_DUTY_MASK_MISMATCH` / `DC_E_PP_ID_DUPLICATE` 三条错误
从源头不再可能触发（台账第 3 步验收标准第 2 条）。

**③ 未登记的点仍然进 `points[]`（`addr=0`）**，不静默丢掉。
若丢掉，引用它的条目会先被 `PP_NOT_ENABLED` 拦住，错误信息指向"程序点不存在"，
而真正的问题是"平台表没登记这个点"——报错方向会误导人。现在由地址门禁报
`PP_NOT_IN_PROFILE`，指向明确。

---

## 四、连带改动：`dutyMask = 0` 从"非法"改为"合法"（D-08）

这是本次唯一一处**修改既有校验口径**的改动，必须单独说明。

**为什么必须改**：心跳点只被 `CycleHeartbeat` 引用，反推 `dutyMask` 得 0。
原校验器的判据是 `dutyMask == 0 || 有未定义位` → 报 `DC_E_DUTY_MASK_INVALID`。
于是**任何配置都存不下来**，包括一个变量都还没选的空配置。

**新判据**：只禁"置了未定义位"，`0` 合法。

```cpp
/* 旧 */
if (p.dutyMask == 0 || (uint8_t)(p.dutyMask & ~DC_DUTY_ALL) != 0) { /* 报错 */ }
/* 新 */
if ((uint8_t)(p.dutyMask & (uint8_t)(~DC_DUTY_ALL)) != 0)          { /* 报错 */ }
```

**语义**：`dutyMask == 0` = 「回调命中该点只推进周期计数，不采集 / 不写回 / 不注入」，
即纯心跳锚点。这是推导后必然出现的合法状态，不是漏填。

**没有放宽的部分**：某点 `dutyMask = 0` 但仍有 `sample` 引用它 →
`DC_E_DUTY_MASK_MISMATCH` 照常报（新测试 V8 覆盖）。错误文案同步改为
「只能用低 3 位；0 表示仅心跳」。

> 目标机侧需要知道这条：`points[].duty_mask == 0` 的点必须**照常登记断点**（要拿到心跳），
> 只是回调里不对任何变量做读写。这条要写进给飞控方的接口说明。

---

## 五、配置预览面板

位置：**调试配置页底部**（`QGroupBox` + 一行摘要 + 一张只读表，最大高度 190 px）。

选这个位置而不是台账原建议的下发区，理由：

1. `ConfigDownloadPanel` 目前**根本没接线**——全工程除自身 `.cpp` 外零引用，塞进去要连带做接线；
2. 它是**跨 6 台 CPU 的设备状态视图**（各卡片的进度/回执/状态色），而这个预览随
   「当前编辑 CPU」变化，与逐 CPU 存盘的编辑模型一致，两者语义不对位。

| 列 | 内容 |
|---|---|
| 程序点号 | 推导出的 `ppId` |
| 地址 | `0x00000000` 形式；不可用时**标红** |
| 优先级 | 平台表继承值 |
| 功能位 | 「采集」「写回」「注入」「仅心跳」，多选用 `+` 连接 |
| 采集/写回/注入 | 三个引用计数，如 `2 / 0 / 0` |
| 心跳 | 是 / 空 |
| 地址状态 | `未确认` / `占位` / `飞控方已给` / `已核对` / `平台表未登记` |

摘要行示例：

```
程序点 3 个（硬件断点上限未测定，暂不检查）    采集 2 条，占 2 槽 / 1 组    地址门禁：3 个点地址未确认
```

**同源保证**：预览读的就是 `m_config.points`——编译时 `compileDebugConfig()`
序列化的也是这份，不另算一份（台账验收标准第 3 条）。

刷新时机：`loadCpuToTable()` / `markDirty()`（用户任何编辑）/ `applyValidation()` /
`slotReloadPlatformProfile()` / `slotPickVariables()` 入口处。

---

## 六、判据验证

### 6.1 纯逻辑（g++ 8.1，`-Wall -Wextra`，零警告）

| 测试 | 内容 | 结果 |
|---|---|---|
| **`u23_point_derive_test`（新增）** | 推导口径 8 组：基本推导 / 输出顺序 / 地址继承 / 心跳点 / **字节流一致性** / 未登记点 / 断点上限 / dutyMask=0 / 重复引用 / 功能位文案 | **45/45** |
| `u22_var_mapper_test` | 变量映射（第 2 步） | 37/37 |
| `u21_write_value_test` | 写回工程量（第 1 步） | 63/63 |
| `u16b_test` | Codec 往返 | 48/48 |
| `u16_test` | 表格模型 | 28/28 |
| `test_dc_validator` | 校验器（**含本次改口径**，见下） | 29/29 |
| `u17_test` | 下发区状态机 | 38/38 |
| `u20_selftest` | 03 §3.8 十项自测 | 35/35 |
| **合计** | | **323/323** |

基线从 277 变为 323：+45（u23 新增）、+1（validator 因改口径拆成两条用例）。
`test_dc_validator` 原有一条 `dutyMask=0 -> DUTY_MASK_INVALID` 断言，
已按 D-08 改为「合法」+ 新增「0 值仍受功能位匹配约束」两条。

**关键验收（V5）**：手工 `points` 与推导 `points` 分别走 `compileDebugConfig()`，
断言 `blob` 逐字节相等、CRC 相等 —— **这条用例就是"删表不影响下发内容"的机器证明**。

### 6.2 UI 层（本机无 MSVC，Qt 5.9.9 头 + g++ 编译检查）

```
g++ -fsyntax-only -std=c++11 -fpermissive
    -isystem <Qt>/include + QtCore/QtGui/QtWidgets/QtNetwork/QtXml/QtSql
    -I <common>/log4cplus-121{,/include} -I <common>/QtXlsx/include
    -I <common>/QtADS/include -I <common>/QtitanRibbon4.8.0{,/include}
    -I SITTool -I SITTool/Elf -I SITTool/data/debugconfig -I SITTool/DebugConfigUI -I shared/proto
    SITTool/DebugConfigUI/DebugConfigUI.cpp
```

| 结果 | 说明 |
|---|---|
| 零错误 | — |
| 本工程零警告 | 仅外部库（log4cplus 的 `auto_ptr`、Qt 的 `#pragma comment`）告警 |

> **离线检查的两个路径坑**（本次踩到，记下来）：
> ① `Log.h` 用 `<log4cplus/config.hxx>`，必须给 `-I <common>/log4cplus-121/include`；
> ② `QtXlsx_*.h` / `QtADS_*.h` 内部写 `#include "../include/xxx.h"`，
> 要给 `-I <common>/QtXlsx/include`（`include/../include` 归一后才落在原位）。

**仍未验证**：真正的 MSVC 编译与链接（本机无 VS 产品，`vswhere` 返回空）。

### 6.3 交付前三查

| 项 | 结果 |
|---|---|
| UTF-8 **BOM** | 6 个文件全部有（新建 2 个已补） |
| 行尾 **CRLF** | 6 个文件全部一致（`.vcxproj`/`.filters` 原本就是 LF+BOM，保持原样未动换行） |
| `decode('utf-8').encode('gbk')` | 全部通过（窄字符串按 936 转码不会炸） |

---

## 七、对既有行为的改变（升级影响面）

| 场景 | 旧 | 新 |
|---|---|---|
| 想加一个"纯断点、不采不写不注"的点 | 在程序点表手填一行、勾启用 | **做不到**（D-01 已确认不要）。只能通过引用关系间接产生 |
| 配置 XML 里手改过 `points` 段 | 生效 | **被忽略**，一律重推。编辑 XML 改程序点不再有效，要改就改平台表 |
| 空配置（一个变量都没选） | `points` 为空，可保存 | `points` = 心跳点（当前 1/2），`dutyMask = 0`。**保存仍会被地址门禁拦住**（平台表地址全是 0 + placeholder） |
| `ppId` 下拉候选 | 手工表里 enable 的行 | 推导结果；为空时退用平台表 `enable=true` 的点 |

---

## 八、遗留

| 序 | 遗留 | 时点 |
|---|---|---|
| 1 | **MSVC 编译与实机走查**：预览区布局（190 px 是否够）、Tab tooltip、`currentGroup()` 偏移是否与实际 Tab 对得上 | 下一次编译（Q-04） |
| 2 | 地址门禁仍是**全阻断**状态：`PlatformProfile.xml` 里 5 个点全是 `addr=0` + `placeholder`，任何配置都存不下来 | 等飞控方给地址（既有，不是本轮引入） |
| 3 | 预览的"硬件断点上限"读 `Breakpoint/@limit`，当前是 `0`（未测定）→ 显示"暂不检查" | 同上 |
| 4 | 槽位占用用的是 `planSlots()`，`slotCapacity` 仍是 0（不检查），只有"占多少"没有"够不够" | 等飞控方给容量 |
| 5 | 变量名前缀未落 XML（配置里只有 `addr`） | Q-07，第 5 步之后 |
| 6 | 「应用到其他 CPU」 | ✅ 已完成，见 **U24** |

---

## 九、下次工程卡

```
📦 下次工程卡
- 本次已交付：第 3 步（points[] 自动推导 + 只读配置预览）+ 第 4 步（Tab 改名），
              纯逻辑 323/323，UI 语法检查零错误
- 下次回来做什么：① 用 VS 编一次，重点看预览区布局与三个 Tab 是否对应正确的组别（点采集页新增行，看是不是加进采集组）；
                  ② 若编译通过，开工第 5 步「应用到其他 CPU」（按 CPU 号组扇出 + 差异提示）
- 需带来的材料：VS 编译输出、配置页截图（含底部预览区）、Q-01 的对话框顶部"变量 N 个"数字
```
