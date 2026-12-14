# U10b ConfigTransmitter 接线 + CfgAck 格式落定 · 执行记录

- 日期：2026-10-23
- 对应：`docs/技术实现改进方案/04-上位机详细实施步骤.md` U10 第 ③ 项 / 03 §3.2.2-3.2.3 / §4.3.3
- 性质：新增 2 文件 + 修改 4 文件；ConfigTransmitter 集成 + CfgAck 解析回填事件
- 结果：独立测试 **31/31 PASS**，零编译告警；编码/BOM/工程登记全部验证通过

---

## 一、范围（U10b = U10 原规格第 ③ 项展开）

| 子项 | 内容 | 状态 |
|---|---|---|
| ① | `proto_def.h` 加 CfgAck 结构 + result 码（03 §4.3.3） | ✅ |
| ② | `ConfigTxAdapter`（ITxSink 实现 + ConfigTransmitter 持有） | ✅ |
| ③ | CfgAck 解析分支 → `onFragAck`/`onNak`/`onCommitResult` 回填 | ✅ |
| ④ | Q_OBJECT 信号壳（跨线程触发 `start()` + 进度/结果信号） | ✅ |
| ⑤ | tick 驱动（50 ms QTimer，下载中启动 / 结束停止） | ✅ |

---

## 二、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `data/debugconfig/ConfigTxAdapter.h` | `ConfigTxAdapter` 类（组合 `ConfigTransmitter` + `SinkInner`），无 Qt / 无 Q_OBJECT |
| 新增 | `data/debugconfig/ConfigTxAdapter.cpp` | CfgAck 大端手工解析、事件映射、`RawSendFn` 回调转发 |
| 修改 | `shared/proto/proto_def.h` | 尾部追加 §11：`SIT_CFG_ACK_MAGIC`/`SIT_CFG_ACK_LEN`/`SIT_CFG_ACK_FRAG_COMMIT`、6 个 result 码、`sit_cfg_ack_t`(12B) |
| 修改 | `ThreadWork/MulticastThreadWork.h` | 前向声明 `ConfigTxAdapter`；`slotStartConfigDownload`/`slotTxTick` 信号壳；tick 定时器与 `RawSendFn` 桥接 |
| 修改 | `ThreadWork/MulticastThreadWork.cpp` | `initTxAdapter()`、`txSendFragmentBridge()`（包 0x33AA 命令帧）、CfgAck 路由、tick 驱动 |
| 修改 | `SITTool.vcxproj` / `.filters` | 各 +1 `ClCompile` +1 `ClInclude`（无 CustomBuild，无 Q_OBJECT） |

合计：新增 2、修改 4、删除 0。

---

## 三、设计口径

| # | 项 | 口径 | 依据 |
|---|---|---|---|
| 1 | CfgAck 线上格式 | 03 §4.3.3 建议结构，`ackMagic=0x4B41`（'K','A'）标 `_UNRESOLVED` | U09 留言 + 主理人确认 |
| 2 | CfgAck 传输方式 | 作为 **0x44AA 应答帧 cmdType=0x13** 的负载收发 | 主理人确认 Q1 |
| 3 | 分片发送外层 | `txSendFragmentBridge` 包 **0x33AA 命令帧**（cmdType=0x12），FragHeader+数据在负载内 | 主理人确认 Q2 |
| 4 | 事件映射 | 见下表 | ConfigTransmitter 事件语义表（U09） |

### CfgAck → ConfigTransmitter 事件映射

| fragIdx | result | 映射 |
|---|---|---|
| ≠ 0xFFFF | OK | `onFragAck(fragIdx, nowMs)` |
| ≠ 0xFFFF | 其他 | `onNak(fragIdx, false, nowMs)` |
| = 0xFFFF | OK | `onCommitResult(true, 0, false, nowMs)` |
| = 0xFFFF | CRC | `onCommitResult(false, 0, true, nowMs)`（从 0 重来） |
| = 0xFFFF | 其他 | `onCommitResult(false, code, false, nowMs)`（失败不重发） |

---

## 四、关键实现

### 4.1 `ConfigTxAdapter` 架构（组合而非继承）

```
ConfigTxAdapter
  ├─ ConfigTransmitter m_tx    // U09 的纯逻辑传输器
  ├─ SinkInner : ITxSink       // 适配 m_tx 的回调到本类
  ├─ RawSendFn m_sendFn        // → MulticastThreadWork::txSendFragmentBridge
  └─ onCfgAck()                // 12B 大端解析 → 事件映射
```

**为什么不直接继承 ITxSink**：`ITxSink` 是 U09 定义的接口，`ConfigTransmitter` 需要 `ITxSink*`。用内部类 `SinkInner` 转发，`ConfigTxAdapter` 对外 API 干净且无虚继承复杂度。

### 4.2 `txSendFragmentBridge`（MulticastThreadWork.cpp）

从 FragHeader 读 `fragCnt`/`fragOff`（大端手工读），调 `PackDataWork::makePackData(SIT_CMD_CFG_DOWNLOAD, …)` 包 0x33AA 命令帧，写 UDP。

```
fragment (16B FragHeader + data)
  → makePackData(0x12, cpuId, fragIdx, fragCnt, fragOff, fragment)
  → 0x33AA | frameLen | 0x12 | cpuId | fragIdx | fragCnt | fragOff | fragment | checksum | 0x55AA
```

### 4.3 CfgAck 解析（ConfigTxAdapter.cpp）

12 B 大端手工逐字节读（`readBE16`/`readBE32`），**禁止 memcpy 结构体**（U09 字节序教训）。

### 4.4 tick 驱动

- QTimer 50 ms，**仅在 `TX_SENDING`/`TX_WAIT_COMMIT` 时启动**；
- `TX_DONE`/`TX_FAILED` → 停表 + 发射 `signalConfigDownloadResult`。

### 4.5 Q_OBJECT 信号壳

- `slotStartConfigDownload(blob, seq)`：跨线程触发 `start()`；
- `slotTxTick()`：驱动 tick；
- `signalConfigDownloadProgress` / `signalConfigDownloadResult`：U17 状态条可连接。

---

## 五、判据验证

| 判据 | 结果 | 证据 |
|---|---|---|
| CfgAck 大端正确解析 | ✅ | C1-01～C1-04 |
| CfgAck 结构尺寸 = 12 | ✅ | C3-01～C3-04 |
| 分片级 ack 推进状态机 | ✅ | C2-01～C2-04（3 片完整停等流程） |
| 整包 OK → DONE | ✅ | C2-05 |
| 分片 NAK → 重发 | ✅ | C2-06 |
| 整包 CRC → 从 0 重来 | ✅ | C2-07 |
| 整包 NVM → FAILED | ✅ | C2-08 |
| 边界：空/短/魔数错/idle | ✅ | C4-01～C4-04 |

### 5.1 验证数字

| 来源 | 断言数 | 结果 |
|---|---|---|
| 独立测试 `u10b_test.cpp` | **31** | 31/31 PASS，`-Wall -Wextra` 零告警 |
| BOM 验证 | 5 | proto_def.h / ConfigTxAdapter.h/.cpp / MulticastThreadWork.h/.cpp 全部 EF BB BF |
| vcxproj / filters XML | 2 | 可解析 |
| 工程登记 | 1 | ClCompile + ClInclude 各 +1 |

### 5.2 测试覆盖矩阵

| 组 | 编号 | 用例 | 期望 |
|---|---|---|---|
| C1 | 01-04 | readBE16/readBE32 边界 | PASS |
| C2 | 01 | start → 发第 0 片 | TX_SENDING |
| C2 | 02 | frag ack(0) → 发第 1 片 | count=2 |
| C2 | 03 | frag ack(1) → 发第 2 片 | count=3 |
| C2 | 04 | frag ack(2) → WAIT_COMMIT | TX_WAIT_COMMIT |
| C2 | 05 | commit OK → DONE | TX_DONE |
| C2 | 06 | 分片 NAK → 重发 | count=2 |
| C2 | 07 | 整包 CRC → 从 0 重来 | count=2 |
| C2 | 08 | 整包 NVM → FAILED | TX_FAIL_COMMIT_NVM |
| C3 | 01-04 | sizeof/常量 | PASS |
| C4 | 01 | nullptr payload | IDLE 不崩 |
| C4 | 02 | 短 payload | IDLE 不崩 |
| C4 | 03 | 魔数错 | IDLE 不崩 |
| C4 | 04 | idle + ack | IDLE 不崩 |

---

## 六、编码与工程约束合规

| 约束 | 结果 |
|---|---|
| D3：Q_OBJECT 头无 proto_def.h | ✅ `ConfigTxAdapter.h` 前向声明于 `MulticastThreadWork.h`；`ConfigTransmitter.h`/`proto_def.h` 仅在 `.cpp` |
| D6：新文件 UTF-8 with BOM | ✅ ConfigTxAdapter.h/.cpp 均有 BOM |
| 既有编码不漂移 | ✅ proto_def.h / MulticastThreadWork 保持 BOM |
| 无 Q_OBJECT → 无 CustomBuild | ✅ vcxproj 只加 ClCompile/ClInclude |

---

## 七、代码审查

### 7.1 审查结论：**PASS，1 条低级建议**

| # | 级别 | 问题 | 处置 |
|---|---|---|---|
| 1 | 低 | `slotTxTick()` 中进度信号 `signalConfigDownloadProgress` 被注释（`ConfigTransmitter` 缺 `fragCnt()` 访问器） | **U17 接入状态条时补**：给 ConfigTransmitter 加 `fragCnt()` 观测方法（纯新增，不影响 U9 逻辑），或在 adapter 内记录 `start()` 时的 fragCnt。**不阻塞本步** |
| 2 | 信息 | `txSendFragmentBridge` 中 FragHeader 偏移用硬编码 `data[8]/data[9]/…` | 刻意：与 U09 `sit_frag_header_t` 布局一致（`fragMagic(2)+totalLen(4)=8` 起为 `fragIdx`）；后续可提取 `PROTO_OFF_*` 常量 |
| 3 | 信息 | `onCfgAck` 中 `ackCpuId`（payload[2]）只注释未校验 | 底层按 socket 路由已保证 cpuId；额外校验可在 U18 加 |

### 7.2 审查点对照

| 审查点 | 结果 |
|---|---|
| CfgAck 禁止 memcpy 结构体 | ✅ 手工 `readBE16`/`readBE32` |
| 事件映射完整覆盖 5 种 result | ✅ C2 组 8 用例 |
| ITxSink 契约遵守（指针回调返回后失效） | ✅ `txSendFragmentBridge` 内立即拷贝到 QByteArray |
| 未启用时不影响既有功能 | ✅ `mp_txAdapter` 独立于 `slotSendSystemCmd`；CfgAck 路由只在 `cmdType==0x13` 时触发 |

---

## 八、遗留

| 级别 | 项 |
|---|---|
| 本步内 | 无阻塞。进度信号待 U17 补 `fragCnt()` 观测 |
| 待冻结确认 | CfgAck `ackMagic`/result 码值待飞控方（04 待确认第 6 项）；TxFrame 帧头（04 待确认第 7 项） |
| U11 依赖 | TxFrame 路 2 分支仍是占位（`m_txFrameCount++`），U11 接入 `TxFrameReceiver` |

---

## 九、下一步

**U10 完成**（U10a + U10b）。下一个施工步是 **U11 回传帧解析与回填**（`TxFrameReceiver`，03 §3.4.2）。

但 U11 依赖 TxFrame 帧头取值冻结（04 待确认第 7 项，`SIT_TX_HEAD_IS_FROZEN=0`）。若飞控方尚未给出，U11 的假帧注入测试可先行、实机对接需等冻结。

建议下一步二选一：
1. **U11 回传帧解析**（按哨兵值实现 + 假帧注入测试，冻结后仅改 1 处宏）
2. **U14 命令集调整**（枚举增 0x10～0x14 + 字符串映射，不依赖飞控方）
