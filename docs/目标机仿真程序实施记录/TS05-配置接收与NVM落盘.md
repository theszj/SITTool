# TS05 配置接收与 NVM 落盘 · 执行记录

- 日期：2026-11-11 14:39
- 对应：`00-目标机仿真程序实施步骤.md` §7 TS05
- 性质：**接收状态机 + 文件存储**；不含业务字段解析（TS06）、不碰控制周期  
  |  |  |  
  | --- | --- |
- 结论：`0x12` 分片接收 / 重复片幂等 / 整包校验 / A/B 写+回读+提交 / `CfgAck` 全部落地；离线**实跑** 40/40、端到端（真 UDP + 真 `ConfigRx`）20/20、Python 编码器与 C++ 校验交叉通过。**Debug|x64 编译与真程序联调待用户执行。**

---

## 一、改动清单

| 文件                                   | 类型 | 职责                                                                                                         |
| ------------------------------------ | -- | ---------------------------------------------------------------------------------------------------------- |
| `TargetSim/TsNvm.h/.cpp`             | 新增 | 纯 C++（`FILE*`）：A/B 槽、`active.txt` 指针、逐字节回读、半写注入、清 NVM                                                      |
| `TargetSim/TsRuntimeConfig.h/.cpp`   | 新增 | 配置块 v2 结构校验（size/magic/version/payload_len/CRC16）；字段解析留 TS06                                               |
| `TargetSim/TsConfigRx.h/.cpp`        | 新增 | 分片重组状态机（边界防御、重复片、整包提交、`CfgAck` 事件）                                                                         |
| `TargetSim/TsInstance.h/.cpp`        | 修改 | 0x12 路由 → `ConfigRx`；开关 NVM；快照加 `cfgReady/cfgFragRecv/cfgFragCnt/cfgCommits/cfgLastResult`；新增 `clearNvm()` |
| `UMSim_Convert.h/.cpp`               | 修改 | 「清 NVM」按钮启用（原先 TS05 占位）；卡片 tooltip 增加配置进度                                                                  |
| `UMSim_Convert.vcxproj` / `.filters` | 修改 | 3 个 `ClCompile` + 3 个 `ClInclude`，全部挂 `TargetSim` 筛选器                                                      |
| `docs/.../tools/ts05_probe.py`       | 新增 | 伪上位机：停等下发、收 `CfgAck`、查 NVM 文件，20 条断言                                                                       |

**未动**：`main.cpp`、`TsProtocol.*`（只调用 `parseFragHeader`/`buildCfgAck`）、`TsMemory.*`、`TsSimConfig.*`、`TargetSim.xml`、`DebugConfig-TS-CPU0.xml`。

---

## 二、设计要点

### 2.1 两个必须照做的时序

| 时序               | 做法                                              | 违反后果                               |
| ---------------- | ----------------------------------------------- | ---------------------------------- |
| 末片先片 ack、后整包 ack | `onFragment()` 返回的 ack 先发，再调 `commit()` 拿整包 ack | 上位机还在 `TX_SENDING`，会把 commit 当乱序丢弃 |
| commit ack 丢失可重发 | `commit()` 幂等：已提交过就原样返回上次 ack，**不重复写盘**         | 末片重发时收不到整包 ack，上位机 3 次后判超时失败       |

`handleConfigFragment()` 就是这两步的直译，注释里写明了原因。

### 2.2 分片校验顺序与 result 映射

| 顺序 | 检查                                                                                  | 不过时                                 |
| -: | ----------------------------------------------------------------------------------- | ----------------------------------- |
|  1 | `payloadLen >= 16` 且 magic = `0x4652`                                               | 计数后**静默**（连分片号都不知道，回 ack 只会更乱）      |
|  2 | `fragCnt ∈ [1,16]`、`fragIdx < fragCnt`                                              | `result=1`                          |
|  3 | `totalLen ∈ [1,8192]`                                                               | `totalLen>8192` → `result=4`；否则 `1` |
|  4 | `dataLen ≤ 1400` 且 `fragOff ≤ totalLen - dataLen`（**减法判**，先保证 `dataLen ≤ totalLen`） | `result=1`                          |
|  5 | `crc16(data) == fragCrc`                                                            | `result=1`，**不落位**                  |
|  6 | 重复片：同位同内容                                                                           | 幂等，回 `OK` + `dupFrag++`             |
|  7 | 同长度但同位内容不同                                                                          | 视为**新一次下发**，清空重装（见 2.4）             |

`result` 取值全部取自 `proto_def.h`（`SIT_CFG_ACK_OK/CRC/VER/NVM_WRITE/TOO_LARGE`），没有本地复制常量。

### 2.3 NVM 格式与提交顺序

```
nvm/cpuN/nvm_a.bin   槽 A = 完整配置块（12 B 头 + 负载 + 2 B CRC）
nvm/cpuN/nvm_b.bin   槽 B
nvm/cpuN/active.txt  slot=a
                     seq=101
                     crc=0x2293
nvm/cpuN/boot.seq    上电序号（TS06 才写，本步不碰）
```

提交顺序：**写另一槽 → 回读逐字节 → 写 `active.txt`（临时文件 + 改名）**。任一步失败都返回 `result=3`，且 `active.txt` 保持旧值——掉电后仍用旧配置，这就是"落盘 ≠ 生效"的落点。

> 槽 A/B 的 `active.txt` 用三行 key=value，便于人工查看；解析用 `sscanf` 前缀匹配，多余行忽略。

### 2.4 过程中发现并修掉的一个真 bug

**现象**：连续下发两个**长度相同**的配置（结构不变、只改 `seq`/参数，实际最常见），第二块被当成"重复片"，`commit()` 直接返回上一块的缓存 ack → 新配置根本没写盘，`pendingSeq` 也不前进。

**原因**：最初只用 `totalLen`/`fragCnt` 判断"是否新一次下发"，同长度时两者都不变。

**修法**（`TsConfigRx.cpp::onFragment`）：

1. 长度或片数变了 → 立即清空重装（**移到 CRC 校验之前**，否则上一块已 commit 的完整状态会残留，坏片时会误发旧的 commit ack）；
2. 同长度时再看**同位字节**：`memcmp` 不等即为新块，清空重装；完全相等才算真重传。

修完后 F/H/T8 三组用例由失败转通过。

### 2.5 落盘 ≠ 生效

| 概念                | 来源                | 0x14 `configSeq` | 何时变         |
| ----------------- | ----------------- | ---------------- | ----------- |
| `activeSeq`（运行态）  | 本次上电加载的配置         | **报它**           | TS06 上电解析时  |
| `pendingSeq`（已落盘） | 最近一次 commit 的 seq | 不报               | 每次成功 commit |

本步提交后 `activeSeq` 仍是 0，`pendingSeq` 前进到新 seq——上位机看到的是「已落盘 / 旧配置」，符合 00 号文 §2.5 的坑位说明。卡片上 `boot/active/pending` 三个数就是按这个口径显示的。

---

## 三、判据对照

| TS05 判据                            | 结果            | 证据                                        |
| ---------------------------------- | ------------- | ----------------------------------------- |
| 6 台全部「已落盘」                         | ⏳ 待用户联调（单台已验） | 离线 40/40 + 端到端 20/20；日志有「配置已落盘：seq=… 槽 …」 |
| NVM 文件大小 = blob                    | ✅ 实跑          | A5/T1c：78 B、130 B、3042 B 逐项相等             |
| 1416 B 最大片被接受                      | ✅ 实跑          | B2/B3、T3：`frag0 = 1416 B` 且 ack OK        |
| 坏 CRC 时上位机重发后能成功                   | ✅ 实跑          | C1~~C4、T4a~~T4d                           |
| 附加：重复片幂等                           | ✅             | D1~D4                                     |
| 附加：commit ack 丢失 → 重发末片 → 再回整包 ack | ✅             | E1~E3、T5                                  |
| 附加：version≠2 → result=2            | ✅             | F1、T6                                     |
| 附加：totalLen>8192 → result=4        | ✅             | G1、T7                                     |
| 附加：半写 → result=3 且 active 不动       | ✅             | H1~H3                                     |
| 附加：A/B 轮换、旧槽保留可回滚                  | ✅             | I1~I3、T2c/T8b/T8c                         |

---

## 四、离线验证（可复跑，均在本机真跑）

### 4.1 逻辑层实跑：40/40

```bat
gcc -std=c99 -c shared/proto/crc16.c -o tmp/crc16.o
g++ -std=c++11 -Wall -Wextra -I UMSim_Convert/TargetSim -I shared/proto ^
    tmp/ts05_test.cpp tmp/TsProtocol.o tmp/TsNvm.o tmp/TsRuntimeConfig.o ^
    tmp/TsConfigRx.o tmp/crc16.o -o tmp/ts05_test.exe
tmp\ts05_test.exe
```

| 组 | 条数 | 内容                              |
| - | -: | ------------------------------- |
| A |  8 | 单片下发、ack 内容、文件大小/内容、首次写 A 槽     |
| B |  8 | 3 片下发、1416 B 最大片、写另一槽、active 切换 |
| C |  4 | 坏 CRC 不落位、重发后成功                 |
| D |  4 | 重复片幂等、不破坏已收片                    |
| E |  3 | commit ack 重发且不重复写盘             |
| F |  2 | version=3 → 2                   |
| G |  1 | totalLen=9000 → 4               |
| H |  3 | 半写 → 3、active 不变、pending 不前进    |
| I |  3 | A/B 轮换、旧槽保留                     |
| J |  3 | 清 NVM                           |

```
TS05 offline test: 40/40 passed, 0 failed
```

### 4.2 端到端：真 UDP + 真 `ConfigRx` + 真 `TsProtocol` → 20/20

写了一个不交付的 mock（`.workbuddy/tmp/ts05_mock.cpp`，只替换 Qt/线程/状态帧层），把 `TsConfigRx`、`TsProtocol`、`TsNvm` 原样编进去跑真实 socket：

```
TS05 probe: 20/20 passed, 0 failed
```

这证明：探针的停等节奏、`CfgAck` 帧口径、NVM 文件布局与实现一致；**未覆盖** Qt 侧接线（`TsInstance::handleConfigFragment` 的组帧/发送），那部分靠下面的语法与 moc 检查 + 用户联调。

### 4.3 交叉校验：Python 造块 ↔ C++ 校验

`ts05_probe.py --dump-blob` 生成的 158 B 块，被 C++ `checkBlock` 判定：

```
check=ok size=158 magic=0x574B4331 ver=2 payload=144 seq=101 crc=0xC77D
```

### 4.4 工程与编码

| 检查                                                         | 结果                                                                         |
| ---------------------------------------------------------- | -------------------------------------------------------------------------- |
| `TsInstance.cpp` / `UMSim_Convert.cpp` 语法（g++，Qt 5.15.2 头） | ✅ `EXIT=0`；新代码 0 告警（其余告警来自既有 log4cplus/SerialPortTools 头）                  |
| `TsNvm/TsRuntimeConfig/TsConfigRx/TsProtocol` 编译           | ✅ `-Wall -Wextra` 0 告警                                                     |
| vcxproj                                                    | `ClCompile 49 / ClInclude 19 / CustomBuild 18`，0 重复；`TsInstance.h` 仍只走 moc |
| filters                                                    | 86 条，26 个筛选器全已定义，0 未定义 / 0 重复                                              |
| 编码                                                         | 8 个源文件 UTF-8 **BOM + CRLF**，`lone_LF = 0`                                  |
| MSVC `Debug\|x64`                                          | ⏳ 待用户执行                                                                    |



---

## 五、审查结论

| 审查项                            | 结论                                                                                          |
| ------------------------------ | ------------------------------------------------------------------------------------------- |
| 是否复用 `parsePackData` 的 1400 上限 | ❌ 未复用；`kCmdFrameMaxFragPayload=1416`，实测 1416 B 片被接受                                         |
| 收片路径是否做 NVM 擦写                 | ❌ 收片只写内存；**收齐才写盘**                                                                          |
| `payload_len` 是否含尾部 CRC        | ❌ 不含（`12+payload_len+2 == 块长` 已断言）                                                          |
| ack 顺序                         | ✅ 片 ack 先、整包后（见 2.1）                                                                        |
| commit ack 重发                  | ✅ 幂等 + 缓存，实测不重复写盘                                                                           |
| 协议常量是否复制                       | ❌ 全部取自 `proto_def.h`；只有 `TsRuntimeConfig.cpp`/`TsConfigRx.cpp` include 它（带 `Q_OBJECT` 的头不碰） |
| 是否 `memcpy` 结构体                | ❌ 只对字节缓冲                                                                                    |
| 越界判定                           | ✅ 全部用减法，先把 `dataLen ≤ totalLen` 判掉再减                                                        |
| 是否可回滚                          | ✅ 删 3 个新文件对 + 3 条工程登记 + 探针，即回 TS04                                                          |

**审查通过。**

---

## 六、遗留项

|  序 | 事项                                              | 归属                             |
| -: | ----------------------------------------------- | ------------------------------ |
|  1 | `Debug\|x64` 编译 + `ts05_probe.py` 20 条          | 用户执行                           |
|  2 | `boot.seq` 未写（本步不碰）；TS06 上电时写入并 `+1`            | TS06                           |
|  3 | 半写开关只有 API（`setAbortAfterBytes`），没有界面           | TS16 故障面板                      |
|  4 | 配置块业务字段（points/samples/writes/waves/goMode）未解析  | TS06                           |
|  5 | 「清 NVM」只删文件，不影响当前运行态（刻意如此）                      | 保持                             |
|  6 | 实例 stop/start 不清 `ConfigRx` 内存态（新下发会按长度/内容自动重置） | 可接受；TS06 上电走独立路径               |
|  7 | `0x12` 收齐后的写盘（≤8 KB）仍在实例线程同步执行                  | 实测 <1 ms；如后续要求严格 10 ms，再挪到写盘线程 |

---

## 七、能力边界

本步只验证**协议、校验与文件落盘**。以下必须实机/后续步骤，仿真结论不得替代：

| 不能验证                | 原因               |
| ------------------- | ---------------- |
| 真实 NVM 擦写时序、掉电窗口、寿命 | 文件模拟；半写只是截断写入    |
| 写盘期间控制周期是否超时        | 无控制周期（TS07 才接）   |
| 配置内容是否被控制律正确执行      | TS06/TS07 才解析与应用 |
| 多 CPU 同时下发的总线竞争     | 每 CPU 独立端口，无共享介质 |

---

## 八、下一步

**TS06 二次上电解析与运行时模型**（规格见 00 号文 §7 TS06）：

- 读 A/B 两槽 → 校验 magic/version/len/CRC → 取 `seq` 大者；
- 解析 `points/samples/writes/waves/goMode/autoGoCycle`（附录 A 字段序，宽度 12/14/21/31）；
- 建 `slot→(addr,type,width,ppId)`、按 `G=14` 推组表；
- 点地址与本地点表比对（D4），不符 → 记 `addrMismatch` 并拒绝登记；
- 断点登记（`prio` 降序、`bpLimit` 截断）、`expected_mask`、`boot_seq+1`；
- 判据：重启后 `boot_seq+1`、`active seq`=本次下发；未重启时 `flags.bit7` 仍是旧 seq。
