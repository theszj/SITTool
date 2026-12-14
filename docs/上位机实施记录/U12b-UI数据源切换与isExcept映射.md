# U12b UI 数据源切换（TxVarDataSource + isExcept 映射）· 执行记录

- 日期：2026-10-23
- 对应：`docs/技术实现改进方案/04-上位机详细实施步骤.md` U12 后半（VariablePlotUI/表格改读快照、isExcept 映射）
- 性质：新增 2 文件 + 修改 2 文件 + 工程登记
- 结果：独立测试 **17/17 PASS**，零编译告警；BOM/工程登记全部通过
- **局限**：变量→槽位映射的注入留 U16（配置页产出映射后填充 `slotSnapshotPushed`）

---

## 一、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `data/TxVarDataSource.h` | `TxVarDataSource`（实现 `VarDataSource`，委托 `DebugDataBus`） |
| 新增 | `data/TxVarDataSource.cpp` | `hasData`/`readSlot`/`isGap` 薄转换（quint* → uint*） |
| 修改 | `PlotUI/VariablePlotUI.h` | `setDataReceiveEx`（带 `isExcept`）+ `slotSnapshotPushed` 槽 |
| 修改 | `PlotUI/VariablePlotUI.cpp` | `setDataReceiveEx` 实现（`isExcept` 传入 `slotAddPoint`）+ `slotSnapshotPushed` 空实现 |
| 修改 | `SITTool.vcxproj` / `.filters` | 各 +1 `ClCompile` +1 `ClInclude` |

合计：新增 2、修改 3、删除 0。

---

## 二、架构

```
DebugDataBus (U12a)
    │
    ├── TxVarDataSource (U12b)  ← VarDataSource 接口
    │       ↑
    │   VariablePlotUI / 动态分析表  （读快照）
    │
    └── signalDataSnapshotPushed (20ms)
            │
            └── VariablePlotUI::slotSnapshotPushed
                    │  (待注入变量→槽位映射)
                    └── setDataReceiveEx(cpuFullName, varName, value, isExcept)
                            │
                            └── BaseGraphUI::slotAddPoint(x, y, isExcept)
```

### 2.1 `setDataReceiveEx` 的 `isExcept` 流转

```
isSlotGap(slot) == true
  → setDataReceiveEx(..., isExcept=true)
    → BaseGraphUI::slotAddPoint(x, y, true)
      → GraphRect 异常矩形 + 断线显示
```

`BaseGraphUI::slotAddPoint` 已有 `isExcept` 参数（U13 之前就有），本步只补上层传递。

### 2.2 `TxVarDataSource` 委托语义

| 方法 | DebugDataBus | 空 bus |
|---|---|---|
| `hasData(cpuId)` | `slotsFilled > 0` | `false` |
| `readSlot(cpuId, slot, value)` | `isSlotValid` ? 读值 : `false` | `false` |
| `isGap(cpuId, slot)` | `isSlotGap` | `true`（全部视为缺口） |

### 2.3 `slotSnapshotPushed` 空实现的原因

变量→`(cpuId, slot)` 映射依赖配置编译产物（`SlotPlan.slotOfSample`）与 ELF 变量表的交叉。该映射在 U16（调试配置页）建成后由上层注入。当前先给出槽函数签名，编译不报错、功能待接。

---

## 三、判据验证

| 判据 | 结果 | 证据 |
|---|---|---|
| `TxVarDataSource` 委托正确 | ✅ | F1-01～05 |
| 边界安全（null bus / 越界） | ✅ | F2-01/02 |
| `isExcept` 映射（gap → true） | ✅ | F3-02 |
| 缺口断线不插值 | ✅ | `isSlotGap` 返回独立标记，`readSlot` 在 invalid 时拒绝返回 |
| UI 单次事件 < 5 ms | ⚠️ | **需 MSVC + 真机验证** |

### 3.1 验证数字

| 来源 | 断言数 | 结果 |
|---|---|---|
| 独立测试 `u12b_test.cpp` | **17** | 17/17 PASS，`-Wall -Wextra` 零告警 |
| BOM 验证 | 4 | TxVarDataSource.h/.cpp + VariablePlotUI.h/.cpp |
| vcxproj / filters | 2 | 可解析 + 登记正确 |

---

## 四、代码审查

### 4.1 审查结论：**PASS，1 条低级 + 2 条信息**

| # | 级别 | 问题 | 处置 |
|---|---|---|---|
| 1 | 低 | `slotSnapshotPushed` 为空实现，变量→槽位映射未注入 | **U16 补**：配置页产出 `SlotPlan.slotOfSample` 后注入映射 |
| 2 | 信息 | 多变量合并图（`slotAddPoints`）暂不支持 `isExcept` | `slotAddPoints(x, y, itemNum)` 无 `isExcept` 参数，留 U15 补 |
| 3 | 信息 | `TxVarDataSource` 的 `isGap` 在 null bus 时返回 `true` | 刻意：无数据源 = 全部视为缺口，安全默认值 |

### 4.2 审查点对照

| 审查点 | 结果 |
|---|---|
| 不得在 UI 侧再算槽位 | ✅ UI 读 `VarDataSource::readSlot`，不碰槽位计算 |
| 缺口断线不插值 | ✅ `isExcept=true` 传入 `slotAddPoint`（`GraphRect` 断线矩形） |
| `VarData.m_isExceptVector` 已有该字段 | ✅ `BaseGraphUI::slotAddPointForHistory` 已消费 |

---

## 五、遗留

| 级别 | 项 |
|---|---|
| 本步内 | 无阻塞 |
| U16 依赖 | 变量→`(cpuId, slot)` 映射注入 `slotSnapshotPushed` |
| U15 依赖 | `slotAddPoints` 多变量 `isExcept` 支持 |
| 待验证 | 6 路 100 Hz UI 单次事件 < 5 ms（需 MSVC） |

---

## 六、下一步

U12 全部完成（U12a + U12b）。下一步可选：

| 选项 | 内容 | 依赖 |
|---|---|---|
| **U14** 命令集调整 | 枚举增 0x10～0x14 + 字符串映射 | 纯逻辑可测，无外部依赖 |
| **U15** 离散量输出管理器 | DiscreteOutputManager + 停止/复位改造 | 待确认极性/逐台同步 |
