# U09 `ConfigTransmitter` 骨架 · 执行记录

- 日期：2026-10-23
- 对应：`docs/技术实现改进方案/04-上位机详细实施步骤.md` U9 / 03 号文 §3.2.2（分片头）、§3.2.3（停等重传）
- 性质：新增 2 个文件 + 工程登记；**纯逻辑、不含 socket、不含 Qt**。可本机 `g++` 全量验证
- 结果：工程师自测 **155/155**、QA 独立 **273/273**，均零告警；QA 判定 **QA_PASS**

---

## 一、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `data/debugconfig/ConfigTransmitter.h` | `TxFailReason`(6) / `TxState`(5) / `ITxSink` / `ConfigTransmitter` API + 契约注释 |
| 新增 | `data/debugconfig/ConfigTransmitter.cpp` | 分片组装（16 B 大端 `sit_frag_header_t` + 载荷）、停等状态机、超时判定、事件路由 |
| 修改 | `SITTool.vcxproj` / `.vcxproj.filters` | 各 +1 `ClCompile` +1 `ClInclude`；**无 `CustomBuild`/moc** |

**明确不做**（头注释已写明）：`Q_OBJECT` 信号壳留 **U10**、6 CPU 编排留 **U17**、真实 socket 不碰、`proto_def.h` 不改。

---

## 二、四条口径（施工前裁定）

| # | 项 | 口径 | 依据 |
|---|---|---|---|
| 1 | 片重试 | **总发送 3 次**（首发 1 + 重发 2） | 03 §3.2.3「3 次无确认 → 失败」；不是"3 次重发" |
| 2 | 整包回执超时（2 s） | **重发末片 1 次**，再超时 → `FAILED(COMMIT_TIMEOUT)` | 03 §3.2.3「重发末片触发重校验；再超时失败」 |
| 3 | 整包 CRC 错 | 从第 0 片重来，**整包重来上限 2 轮**，超 → `FAILED(COMMIT_CRC)` | 03 §3.2.3「从第 0 片重发，不续传」 |
| 4 | 时钟 | **`tick(nowMs)` 注入** + 事件带 `nowMs`，不用 `QTimer`/系统时钟 | 纯逻辑可测；且停等窗不随 RTT 漂移（见 §四） |

---

## 三、关键实现

### 3.1 状态机

`TX_IDLE → TX_SENDING → TX_WAIT_COMMIT → TX_DONE / TX_FAILED`

- `start(blob, seq, nowMs)`：切片（≤1400 B 载荷）→ `fragCnt = ceil(len/1400)`，**必须 ≤ `SIT_FRAG_MAX_CNT`(16)**；`sink==NULL` 或空 blob → 返回 `false`，状态保持 `TX_IDLE`；
- 停等：`start()` **只发第 0 片**，逐片 ack 才发后续（不是一次发完）；
- `FAILED` 后不自动重启，由上层（U17）决定。

### 3.2 分片头（与 U6 同口径手写大端）

```
fragMagic(2) totalLen(4) fragIdx(2) fragCnt(2) fragOff(4) fragCrc(2)   = 16 B
```

`fragCrc` 覆盖**本片载荷**（不含头），用 U3 的 `crc16_ccitt`。载荷与 `blob` 对应段逐字节相同。

### 3.3 `ITxSink` 契约（U10/U16 依赖，已用断言锁住）

1. `payload` = **完整分片**（16 B 大端头 + 载荷），`len = 16 + 载荷长`；头由传输层生成，上层**不得**再拼一次（`fragOff/fragCrc/totalLen` 是唯一真相）；
2. 指针**回调返回后即失效**，sink 要保留必须自行拷贝；
3. `fragIdx` 参数只是路由提示，**权威值在头里的 `frag_idx`**（两者应相等）。

### 3.4 事件语义表（本步最容易写错处，已逐条落地）

| 事件 | 动作 |
|---|---|
| `onFragAck(idx, nowMs)`，`idx==current` | 推进；末片后 → `WAIT_COMMIT`，起 2 s 计时 |
| `onFragAck` 乱序 / 迟到 / 重复 | **忽略**（幂等），不推进、不计重发、不改状态 |
| `onNak(idx, false, nowMs)`，`idx==current` | **立即重发**（不等超时），`sentCount++`；3 次后 `FAILED(NAK)` |
| `onNak(*, true, nowMs)` | 从第 0 片重来，`roundCount++`；>2 轮 → `FAILED(COMMIT_CRC)` |
| `onCommitResult(ok=false, nvm, false, nowMs)` | `FAILED(COMMIT_NVM)`，**不重发任何片** |
| `onCommitResult(ok=false, *, true, nowMs)` | 同 `onNak(*,true)` → 从 0 重来（03 §3.2.3 两入口共用一条路径） |
| `tick` 片超时 200 ms | 重发当前片；`sentCount>3` → `FAILED(FRAG_TIMEOUT)`，**不发第 4 次** |
| `tick` 整包超时 2 s | 重发**末片 1 次**；再超时 → `FAILED(COMMIT_TIMEOUT)` |
| `IDLE/DONE/FAILED` 下任意事件 | 忽略，不崩溃、状态不变 |

---

## 四、本步修掉的真 bug：字节序写反

**现象**：第一版用 `memcpy` 写 `sit_frag_header_t` 结构体 → x86 小端落盘，`frag_magic` 落成 `52 46` 而非 `46 52`。

**为什么致命**：对端永远认不出分片头，而上位机这边一切"看起来正常"（自测用 `memcpy` 读也会读回正确值，**实现与测试同错、互相测不出来**）。

**触发点**：Q1 契约里写「16 B，**大端字段**」这四个字，工程师据此去查 `proto_def.h:260`（`SIT_PROTO_BIG_ENDIAN=1`）与 U6 的 `putU16/putU32`（注释「改字节序只改这里」），才发现漏了。**已改为与 U6 同口径手写大端。**

**验证方式（关键）**：QA **不共用任何字节序/CRC 代码路径**——自写 `beU16/beU32` 逐字节读头、自写按位 CRC（poly 0x1021/init 0xFFFF/不反射/xorout 0，**先用 `123456789 → 0x29B1` 自校验**再逐片复算），并显式反向断言「**不得**是 `52 46`」。

实测（3000 B = 1400+1400+200）：

```
f0 len=1416 magic=4652 total=3000 idx=0 cnt=3 off=0    crc=0x15D1
f1 len=1416 magic=4652 total=3000 idx=1 cnt=3 off=1400 crc=0x18BB
f2 len=216  magic=4652 total=3000 idx=2 cnt=3 off=2800 crc=0x48E5
```

> **教训**：凡"结构体 ↔ 线上字节流"的边界，必须显式写大端、且测试用独立解析。`memcpy` 结构体是最常见的静默反字节序来源。

---

## 五、Q4：事件必须带 `nowMs`（本步唯一的设计返工）

**问题**：事件方法原签名无时间，触发的发送以 `m_lastSendMs` 为基准，等价于"事件发生在最近一次发送时刻"——**ack 迟到多久，下一片的 200 ms 停等窗就被吃掉多少**。低速链路上表现为"莫名其妙的片重传"，极难定位。

**修**：三个事件方法各加 `uint32_t nowMs`（放最后、**无默认值**，强制调用方显式传）：

```cpp
void onFragAck(uint16_t fragIdx, uint32_t nowMs);
void onNak(uint16_t fragIdx, bool isCommitStage, uint32_t nowMs);
void onCommitResult(bool ok, uint32_t nvmCode, bool isCrcError, uint32_t nowMs);
```

核心断言（正反两向）：`start(t=1000)` → `onFragAck(0, 1050)`（迟到 50 ms）→ `tick(1249)` 不重发、`tick(1250)` 才重发；**对照组** `tick(1200)` 不重发（证明窗口没被吃掉）。

> 现在改签名最便宜（新文件、零调用方）；拖到 U10 就要动通信层与两套 mock。

---

## 六、判据验证

| 判据（04 号文 U9 行） | 结果 | 证据 |
|---|---|---|
| 注入"丢第 2 片" | ✅ | 200 ms 后重发、`sentCount` 1→2；补 ack 后 `DONE` |
| 注入"单片 CRC 错回 NAK" | ✅ | 立即重发（不等超时）；3 次后 `FAILED(NAK)`、不发第 4 次 |
| 注入"整包 CRC 错" | ✅ | 从第 0 片重来、`roundCount++`；2 轮后 `FAILED(COMMIT_CRC)` |
| 每 CPU 状态独立 | ✅ | 两实例交错驱动互不影响，`cpuId` 正确透传 |
| 重试不超一轮 | ✅ | `FAILED` 后再 `tick` 不自动重启 |
| 日志留痕 | ✅ | `onLog("tx.round_limit", roundCount, fragIdx)` 等；五元组留给 U18 |

### 6.1 验证数字

| 来源 | 断言数 | 结果 |
|---|---|---|
| 工程师自测 | **155** | 155/155 PASS，`-Wall -Wextra` 零告警 |
| QA 独立（`u09_qa.cpp`，**未看工程师测试**） | **273** | 273/273 PASS，`-Wall -Wextra -Wpedantic` 零告警 |
| QA 变异测试 | 273 | 271/273、2 FAIL（正挂在 B1-09 字节序、B8c-03 Q4 基准）、exit 1 |
| QA 双跑 `cmp` | — | 逐字节相同 |

> **B15 组 5 条翻转已裁定为合法**：那是 QA 用例把"`sink==NULL` 时 `start()` 返回 true"**记录成现状**，而收尾微批按裁决把它改成了 `false`——属**规格变更**导致的翻转，且改后期望逐条来自主理人口径、非自创。原 254 条中的其余 **249 条零翻转**（字节序、Q4 事件基准、四条口径、契约、回绕、边界全部未动）。
> **教训**：QA 自己点破的——「B15 当初被写成'记录现状'而不是'规格正确行为'，正是他一路在批评的做法」。**判据先于实现**这条纪律对自己也要执行。

**签收 md5**（跑前跑后 `md5sum -c` 10/10 OK）：

| 文件 | md5 | 说明 |
|---|---|---|
| `ConfigTransmitter.h` | `fc1370e592a3359054fcd6542d53f82c` | 收尾微批 + 注释口径统一后终版 |
| `ConfigTransmitter.cpp` | `2f31629e02cab41b793199a83e53518b` | 同上 |
| `SITTool.vcxproj` | `619f397b818476bbfd91878a424a1902` | 未变 |
| `SITTool.vcxproj.filters` | `c265dcb303589911d925bf920ae08624` | 未变 |
| U8/U8b 六个文件 | 见各自记录 | **全部未动** |
| QA 套件 `u09_qa.cpp` | `4575cfc10299b833e211d865df58d430` | 273 条 |

---

## 七、收尾微批（QA 提出、本步内闭环）

| # | 问题 | 处置 |
|---|---|---|
| 1 | `sink==NULL` 时 `start()` 静默空转、`m_lastSendMs` 停 0 → 补 sink 后 `tick` **立刻误判超时**（活锁式空转） | `start()` 开头 `if (m_sink == NULL) return false;`，置于 `blob.empty()` 之前；状态不被污染 |
| 2 | `sentCountOfCurrentFrag()` 整包超时重发末片后可能 >3，与注释"1..3"冲突 | 取 **(a) 只改注释**（`停等路径上限 3；整包超时重发末片时可能超过`）。(b) 独立计数器无消费者，与已有 `m_commitResent` 重复 |
| 3 | `onLog` 形参无名 | 命名为 `category/code/detail` + 注释说明语义，空实现用 `(void)` 保持零告警 |

> 第 1 条是**本批唯一被采纳的产品侧改进**。这类"不崩但悄悄错"的缺陷功能测试几乎抓不到，靠边角用例才暴露——U10/U11 继续按这个路数挖。

---

## 八、流程纪律沉淀

| # | 纪律 | 来由 |
|---|---|---|
| 1 | **范围核查用 `git status --short --untracked-files=all`** | `data/debugconfig/` 是未跟踪目录，目录内新文件只占 1 行——我规格里写"仅 +2 行"是错的，QA 实测纠正 |
| 2 | **判据先于实现** | 原 144 条断言零改动全过；只有新增 |
| 3 | **交付即冻结 + md5 双向对齐** | 跑前跑后 `md5sum -c`，套件 md5 一并报 |
| 4 | **跨成员信息经主理人中转** | QA 直连发工程师报告，工程师只归档不回，做法正确 |
| 5 | **探针自律** | 主理人本轮又踩 3 次：手写 `extern "C"` 原型（`unsigned long` vs `size_t` → 段错误）、越界访问 `frames[1]`（停等只发 1 片）、3000=1400+1400+**200** 算成 600。**锚点找不到必须报错、容器访问前必判大小、期望值从规格推不心算** |

---

## 九、遗留

| 级别 | 项 |
|---|---|
| 本步内 | **无**（收尾微批 + 注释口径统一均已闭环，QA 273/273 签收） |
| 注释口径统一 | ~~`ConfigTransmitter.h:145` 私有字段注释与 `:110` 打架~~ → **已闭环**：两处完全同口径（`停等路径上限 3，整包超时重发末片时可能超过 3`），`.h` md5 终版 `fc1370e5…`。纯注释改动、行为零变化，QA 273 条逻辑上无需重跑；**U10 起以 `fc1370e5…` 为基线** |
| U10 范围 | `Q_OBJECT` 信号壳、通信层接线、`onLog` 五元组字段定义与 U18 对齐 |
| 可长期保留 | `TxFailReason` 与 U17 文案的映射待 U17 |
| 待冻结确认 | 02 号文 `crc` 位置需回修（U6 遗留）；`TxFrame` 帧头取值、`pkt_seq` 宽度待飞控方（04 号文待确认第 7 项） |

---

## 十、与 U10 的接口

U10（通信层接入）将消费：

- `ITxSink::onSendFragment` → 接 UDP 发送（`MulticastThreadWork` 的 socket）；
- 三个事件方法 ← 从收包分支回填（`parseProtocolFrame` 三路分派之一）；
- `tick(nowMs)` ← 由现有 `QTimer` 或收包时间戳驱动；
- **`Q_OBJECT` 信号壳**在 U10 包一层（本步刻意不包，避免交付未验证代码）。

- 下一施工步：**U10 通信层接入**（XML 补 `id` + 唯一性校验、收包三路分派、发送侧接 `ConfigTransmitter` 分片队列）。
