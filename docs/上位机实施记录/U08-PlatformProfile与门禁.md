# U08 `PlatformProfile` 读取 + 两条门禁 · 执行记录

- 日期：2026-10-23
- 对应：`docs/技术实现改进方案/04-上位机详细实施步骤.md` U8 / 03 号文 §2.5.4（两条门禁）、§2.5.3（默认值表）、§5.7.3（五条硬约束第 1 条）
- 性质：新增 3 个文件（含 1 个工程配置实例）、修改 4 个文件；**工程师自测 224 项 + QA 独立 538 项全部 PASS，零编译告警**
- 范围：**纯逻辑层**。UI 提示（地址列只读、下发按钮禁用、顶部"时序为拟定值"常驻条）留 U16/U17 —— 本机无 MSVC、`QTDIR` 为空，UI 代码无法编译验证，故不在本步落

---

## 一、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `SITTool/data/debugconfig/PlatformProfile.h` | 数据模型（`DcAddrSource` / `DcRunMode` / `ProfilePoint` / `ProfileTiming` / 6 个可选段 / `PlatformProfile` / `DcGateResult`）+ 9 个函数声明。纯 `<stdint.h>`/`<string>`/`<vector>`，**无 Qt、无 `Q_OBJECT`** |
| 新增 | `SITTool/data/debugconfig/PlatformProfile.cpp` | 解析（12 条规则 + `checkResumeInsnKind`）、查找、比例→微秒换算、两条门禁、中文摘要 |
| 新增 | `SITTool/configs/PlatformProfile.xml` | 工程配置实例。**与 `docs/技术实现改进方案/PlatformProfile.example.xml` 逐字节相同**（9328 B），5 点全 `placeholder`、`provisional="true"`，即"发布初值 = 安全未确认态" |
| 修改 | `SITTool/data/debugconfig/DebugConfigValidator.h` | `DcErrorCode` **尾部**追加 3 个码（现共 **40** 项，0～36 序号一个未动） |
| 修改 | `SITTool/data/debugconfig/DebugConfigValidator.cpp` | `dcErrorCodeName()` / `dcErrorText()` 各补 3 个 `case` |
| 修改 | `SITTool/data/debugconfig/MiniXml.cpp` | `parseULong` 拒绝前导 `-`（含前置空白）。**文件保持原本无 BOM**，未顺手改 U7 编码 |
| 修改 | `SITTool/SITTool.vcxproj` / `.vcxproj.filters` | 仅第 1 轮：+1 `ClCompile`、+1 `ClInclude`；`Filter` 照抄 `MiniXml` 两条的实际值。**无 `CustomBuild`**（本类无 `Q_OBJECT`） |

合计：新增 3、修改 4、删除 0。`configs/PlatformProfile.xml` **刻意不登记 vcxproj**（见 §六.3）。

---

## 二、四个设计口径（这里不定死，后面一定吵）

### 2.1 地址门禁只拦"本次要用的点"

03 §2.5.4 字面是"任一 `Point/@addrSource != verified`"，若照字面实现，平台表里只要留着一个占位点（例如断点资源不足被舍弃的 PP4 纯观测点），软件就**永远下发不了**。

本实现取：**只看运行配置里 `PpItem.enable == true` 的点**。平台表中未启用的点只参与记录、不阻断。

> 这条要回修 03 §2.5.4 / 04 U8 的措辞，补一句"仅对本次运行配置中 `enable=true` 的点"。已在 04 号文 U8 判据行加注。

### 2.2 实机/脱机由入参决定，不由配置文件决定

`evaluatePlatformGates(profile, cfg, mode)`，`DcRunMode { DC_RUN_OFFLINE, DC_RUN_ON_TARGET }`，**默认 `ON_TARGET`（从严）**。

不放进 `PlatformProfile.xml` 的理由：文件是可改的，把开关写进文件等于"改配置就能关掉门禁"；入参由调用点（联调模式/脱机自测）决定，责任清楚。

脱机语义：地址门禁不判、不阻断，`timingProvisional` 保持 false，只记一条 `DC_E_GATE_SKIPPED_OFFLINE` 提示；**但配置文件本身坏掉时仍要报警**（降级进 `warnings`，避免"悄悄按默认值跑"）。

### 2.3 "缺省"一律取最不信任值

| 字段 | 缺省 | 理由 |
|---|---|---|
| `addrSource` | `DC_ADDR_SRC_UNKNOWN = 0` | 枚举 0 即默认值；"没写"与"写了假值"都要被拦 |
| `Timing/@provisional` | **true** | 未声明即视为拟定，不得作为验收依据 |
| `Point/@enable` | false | 未声明即不启用，宁可不采 |
| `BootBudgetUs` | 0 + `provisional=true`（仅属性缺失时） | 显式写 `provisional="false"` 时**尊重用户**，不再覆盖 |

### 2.4 地址的唯一来源是工程配置

`ProfilePoint::addr` 是唯一真值；运行配置 `PpItem::addr` 是派生值（U16 界面上只读）。两者不一致只发 `DC_E_PP_ADDR_MISMATCH` **warning**、不阻断 —— 它标出的是"平台地址改过但运行配置没重编"这种错位，正是"两次上电生效"最容易踩的坑。

比较**仅在 `addrSource == VERIFIED` 时做**：placeholder 的 `addr=0` 不是真地址，无条件比会每个点刷一条噪声。

---

## 三、关键实现

### 3.1 API（下游只认这几个）

```cpp
bool parsePlatformProfile(const std::string &xmlText, PlatformProfile &out,
                          std::vector<DcError> &errors);   // 只吃文本，文件 IO 留给 U16 的 QFile

ProfilePoint *findProfilePoint(PlatformProfile &p, uint8_t ppId);
const ProfilePoint *findProfilePoint(const PlatformProfile &p, uint8_t ppId);

uint32_t profileHookBudgetUs(const PlatformProfile &p);   // cycleUs * hookRatio，向下取整
uint32_t profilePreSegmentUs(const PlatformProfile &p);
uint32_t profilePostSegmentUs(const PlatformProfile &p);

DcGateResult evaluatePlatformGates(const PlatformProfile &profile, const DebugConfig &cfg,
                                   DcRunMode mode = DC_RUN_ON_TARGET);
std::string dcGateSummaryText(const DcGateResult &g);     // 一行中文，供 U16/U17 直接显示
```

`DcGateResult`：`addrGateBlocked` / `timingProvisional` / `errors` / `warnings` / `unverifiedPpIds` / `notInProfilePpIds` / `canBuildConfig()`。

### 3.2 门禁判定矩阵（`ON_TARGET`）

| cfg 里该点 | profile 里该点 | 结果 | 码 / field |
|---|---|---|---|
| `enable=false` | 任意 | **跳过** | — |
| 启用 | 不存在 | 阻断 | `PP_NOT_IN_PROFILE` / `ppId` |
| 启用 | 存在但 `enable=false` | 阻断 | `PP_NOT_IN_PROFILE` / `ppId` |
| 启用 | `addrSource != verified` | 阻断 | `ADDR_GATE_UNVERIFIED` / **`addrSource`** |
| 启用 | `verified` 且 `addr==0` | 阻断 | `ADDR_GATE_ZERO_ADDR` / **`addr`** |
| 启用 | `verified` 且 `addr!=0`、与 cfg 一致 | **通过** | — |
| 启用 | `verified` 且 `addr!=0`、与 cfg 不一致 | 通过 + 提示 | `PP_ADDR_MISMATCH`（warning） |

外加两条全局规则：
- `profile.loaded == false` → 阻断，`unverifiedPpIds` 填 **cfg 里全部启用点**（"视为全部未确认"）；
- `profile.timing.provisional == true` → `timingProvisional = true` + `TIMING_PROVISIONAL`（warning，不阻断）。

### 3.3 两个地址码为什么拆开

`ADDR_GATE_UNVERIFIED`（field 恒为 `addrSource`）与 `ADDR_GATE_ZERO_ADDR`（field 恒为 `addr`）**现场处置动作不同**：

- 前者 → 去找飞控方要地址、把 `addrSource` 改成 `verified`；
- 后者 → 地址表被手改坏了（或填了 `0` 却标了"已核对"），回去查文件。

合成一码后只能靠 `field` 反推，`LogUI` 检索与 U17 状态条都区分不出来。这层约定已写进 `PlatformProfile.h:193-208`（"下游必须知道的 5 条约定"）。

### 3.4 五条硬约束第 1 条落在配置加载期

03 §5.7.3 第 1 条：`insnKind=business_insn` 且 `ResumeStrategy=nop_skip` → **拒绝启动并报错**，且"必须在配置加载时交叉校验"。

`checkResumeInsnKind()`（`PlatformProfile.cpp:628-644`）在 `parsePoints` 之后、`loaded` 赋值之前调用，逐点报 `RESUME_INSNKIND_CONFLICT`（`group=POINTS`、`index=该点下标`、`field=insnKind`）。

判据是**严格等值比较**，所以 `insnKind` 缺失/空串/拼错都不算 `business_insn`，不会误拦正常文件。

> 为什么这条必须在上位机做：跳过业务指令 = 少执行一条控制律指令，**输出会变**。等目标机加载时才发现，现场只有一次上电窗口，代价极高。

### 3.5 `parseU32` 必须拒绝"负号"与"溢出"（跨步修复，两条旁路）

`MiniXml.cpp::parseULong` 用 `strtoul(base=0)`，有两条路径会把错值变成"合法地址"：

| 旁路 | 输入 | 修复前 | 修复后 |
|---|---|---|---|
| 负号折绕 | `"-1"` | `true`、`0xFFFFFFFF` | `false` |
| 高位溢出 | `"0x100000000"` / `"9999999999"` / `"4294967296"` | `true`、`0xFFFFFFFF` | `false` |
| 上界（**不能误伤**） | `"0xFFFFFFFF"` | `true` | `true` |

- 负号：`strtoul` 允许前导 `-` 取反 → 跳过前置空白后若首字符是 `-` 直接拒绝。
- 溢出：`strtoul` 溢出返回 `ULONG_MAX` 且置 `errno = ERANGE`；32 位 `unsigned long` 上 `ULONG_MAX == maxValue`，`v > maxValue` 恒为假 → 补 `errno == 0` + `|| errno == ERANGE`（详见 §5.3）。

两条都堵掉之后，`addr="-1"` 或 `addr="0x100000000"` 都表现为 `PROFILE_BAD_VALUE(field="addr")`、`addr` 保持 0、门禁阻断。影响面覆盖 `parseU32/parseU16/parseU8`，U7 的 `DebugConfigXmlIO` 一并受益（`+5` 仍按 5 接受，未误伤 `strtoul` 正号语义）。

---

## 四、判据验证（对照 04 号文第六节 U8 行）

| 判据（原文） | 结果 | 证据 |
|---|---|---|
| `addrSource != verified` 时即拦截并列出未确认点 | ✅ | QA A9 组 / A13-05..14：阻断 + `unverifiedPpIds` 精确集合 + `canBuildConfig()==false`；**反例**：只启用 verified 点时不误拦 |
| `provisional` 时置"时序为拟定值"标记 | ✅ | `timingProvisional==true` + `TIMING_PROVISIONAL` warning，且**不阻断**（全 verified 时 `canBuildConfig()==true`） |
| 新增配置实例 + 读取类（04 §五文件清单） | ✅ | `configs/PlatformProfile.xml` 存在、与示例**逐字节相同**、解析 `loaded=true`、5 点全 placeholder、实机模式被正确阻断、脱机模式正确放行 |
| 文件缺失/字段缺失 → 按"全部未确认"处理并告警，不启用默认地址 | ✅ | 空文本/垃圾/截断/根标签错 → `PROFILE_PARSE`；缺 `schemaVersion`/`Timing`/`Points`/`addrSource` → `MISSING_FIELD`；均 `loaded=false` 且门禁阻断 |
| ~~用示例配置打开配置页，地址列只读且全标"未确认"，下发按钮禁用~~ | **改由 U16** | 本步只做逻辑层；该判据依赖尚不存在的配置页，已在 04 号文 U8 判据行改注 |

### 4.1 分项验证数字

| 来源 | 断言数 | 结果 | 编译 |
|---|---|---|---|
| 工程师自测（`g++ -std=c++11 -Wall -Wextra`） | 224 | 224/224 PASS | 0 告警 |
| QA 独立（`-Wall -Wextra -Wpedantic`，另写，**终局**） | **538** | **538/538 PASS** | 0 告警 |
| QA 变异测试（`-DQA_MUTANT`） | 538 | 535/538、**exit 1** | 证明断言非恒真 |
| QA 双跑一致性 | — | 两次日志 `cmp` 逐字节相同 | — |

QA 套件版本：`md5(u08_qa.cpp) = 08e237c691decf44a7e5c0bb4c30cfae`（2500 行 / 538 条）。**任何后续改动都要用这个版本重跑**，不要用中间态副本。复跑前先 `md5sum -c` 校验 6 个源文件，跑后再校验一次（证明跑的过程中无人改文件）。

签收快照（md5，QA 终局冻结）：

| 文件 | md5 | 相对上一轮 |
|---|---|---|
| `PlatformProfile.h` | `96061bc394a57ee037043ad0954ed9d3` | 未变 |
| `PlatformProfile.cpp` | `b4421b819337f2350d04223291fb1feb` | 未变 |
| `DebugConfigValidator.h` | `227384dbeeea456a31bbefdac5e65b8c` | 未变 |
| `DebugConfigValidator.cpp` | `d2412898905a8b10820d619a92f26e51` | 未变 |
| **`MiniXml.cpp`** | **`8cd01a4a02f03639083ba881fc7240ad`** | **唯一变更**（10751 B，溢出补丁） |
| `configs/PlatformProfile.xml` | `ef43600a89b9a71409c30ffda6b8572f` | 未变 |

> 上表由 `md5sum` 实测。本表即 U8 的冻结基线：任何后续改动必须重跑 `u08_qa.cpp` 全套，否则签收失效。
> **变更面 = 1 个文件 + 3 行逻辑 + 1 个 include**，无夹带。

### 4.2 错误码序号权威表（U16/U17 做映射时只认这张）

`DcErrorCode` 共 **40** 项。序号由 `g++` 探针程序实测打印，不是数行数得来的：

| 码 | 序号 | 说明 |
|---|---|---|
| `DC_OK` | 0 | — |
| `DC_E_XML_BAD_VALUE` | 28 | U4～U7 旧码到此为止 |
| `DC_E_PROFILE_PARSE` | 29 | 文件缺失/无法解析 |
| `DC_E_PROFILE_MISSING_FIELD` | 30 | 缺必需元素/属性 |
| `DC_E_PROFILE_BAD_VALUE` | 31 | 属性值非法（含 `cycleUs=0` 的 warning 用法） |
| `DC_E_PROFILE_VERSION_UNSUPPORTED` | 32 | 是数字但 ≠ 2 |
| `DC_E_PP_NOT_IN_PROFILE` | 33 | 未登记 / 登记但 `enable=false` |
| `DC_E_ADDR_GATE_UNVERIFIED` | 34 | `field` 恒为 `addrSource` |
| `DC_E_GATE_SKIPPED_OFFLINE` | 35 | 脱机跳过（提示） |
| `DC_E_TIMING_PROVISIONAL` | 36 | 时序拟定（提示） |
| `DC_E_RESUME_INSNKIND_CONFLICT` | **37** | `business_insn` + `nop_skip`（阻断） |
| `DC_E_PP_ADDR_MISMATCH` | **38** | 地址不一致（提示） |
| `DC_E_ADDR_GATE_ZERO_ADDR` | **39** | `field` 恒为 `addr`，`verified` 但地址为 0（阻断） |

> **踩过的坑**：工程师交付时报过一版"权威映射表"，其中 `ADDR_GATE_UNVERIFIED=26`、`PP_NOT_IN_PROFILE=24`、`TIMING_PROVISIONAL=35`、`PROFILE_BAD_VALUE=16` 等 6 行全错（把不同批次的码混算了）；第二版只把 36～39 改对，33～35 仍错。**序号必须以编译探针实测为准**，不许数源码行数。探针在 `.workbuddy/tmp/u08_enum_probe.cpp`、全表 dump 在 `.workbuddy/tmp/u08_enum_dump.cpp`。

### 4.3 全表（程序输出原样，40 项）

```
 0  OK                             无错误
 1  CPU_ID_OUT_OF_RANGE            CPU 号超出范围（0～5 参与，BFCC 不参与）
 2  GO_MODE_INVALID                GO 放行方式非法（只能 auto 或 manual）
 3  TOO_MANY_ITEMS                 条目数超过上限
 4  PP_ID_OUT_OF_RANGE             程序点编号超出范围
 5  PP_ID_DUPLICATE                程序点编号重复
 6  PP_ADDR_UNRESOLVED             启用的程序点地址为 0（地址尚未确认）
 7  DUTY_MASK_INVALID              程序点功能掩码非法（不能为 0，且只能用低 3 位）
 8  PP_NOT_ENABLED                 引用了未启用或不存在的程序点
 9  DUTY_MASK_MISMATCH             该程序点未开启对应的功能位（采集/写回/注入）
10  VAR_ID_DUPLICATE               采集条目的变量编号重复
11  ADDR_ZERO                      变量地址为 0
12  VAR_TYPE_INVALID               变量类型非法（应为 0～10）
13  TYPE_WIDTH_MISMATCH            变量类型与字节宽度不一致
14  CYCLE_WINDOW_INVALID           周期区间非法（起始必须小于结束，且结束不为 0）
15  WAVE_TYPE_INVALID              波形类型非法（1 阶跃 / 2 三角 / 3 扫频）
16  WAVE_FREQ_INVALID              频率非法（不能为 0；扫频的终止频率必须给出且与起始不同）
17  INJECT_MODE_INVALID            注入方式非法（0 替换 / 1 叠加）
18  SLOT_CAPACITY_EXCEEDED         采集展开后的槽位总数超过容量
19  SLOT_ITEM_TOO_LARGE            单条变量展开后超过一组容量，无法装入回传帧
20  CFG_TOO_LARGE                  配置块超出容量上限
21  CFG_BAD_MAGIC                  配置块魔数不符（设备上不是本工具的配置）
22  CFG_BAD_VERSION                配置块版本号与当前程序不一致（需重新下发）
23  CFG_BAD_LENGTH                 配置块长度与自述长度不一致（被截断或串包）
24  CFG_BAD_CRC                    配置块 CRC 校验失败（内容已损坏）
25  CFG_TRUNCATED                  配置块在读取条目时越界（条目数或字段宽度不对）
26  XML_PARSE                      XML 语法错误，无法解析配置文件
27  XML_MISSING_ATTR               配置文件缺少必需属性
28  XML_BAD_VALUE                  配置文件里的属性值非法
29  PROFILE_PARSE                  平台参数配置文件缺失或无法解析（地址门禁按全部未确认处理）
30  PROFILE_MISSING_FIELD          平台参数配置缺少必需的元素或属性
31  PROFILE_BAD_VALUE              平台参数配置里的属性值非法
32  PROFILE_VERSION_UNSUPPORTED    平台参数配置的 schemaVersion 不受支持（当前只认 2）
33  PP_NOT_IN_PROFILE              运行配置引用了平台配置里未登记或未启用的程序点
34  ADDR_GATE_UNVERIFIED           程序点地址未确认（addrSource 不是 verified），禁止登记断点
35  GATE_SKIPPED_OFFLINE           脱机模式已跳过地址门禁（不设断点）
36  TIMING_PROVISIONAL             时序参数为拟定值，未实测，不得作为验收依据
37  RESUME_INSNKIND_CONFLICT       断点恢复策略 nop_skip 只能用于 nop_anchor 程序点（跳过业务指令会改变控制律行为）
38  PP_ADDR_MISMATCH               运行配置里的程序点地址与工程配置不一致（地址唯一来源应为工程配置）
39  ADDR_GATE_ZERO_ADDR            程序点声称地址已核对（verified）但地址为 0，自相矛盾，禁止登记断点
--  name(40) = UNKNOWN
```

### 4.4 U16/U17 展示规则（强制）

> **一律用 `码` + `field` + `条目下标` 三元组拼装，禁止只按 code 查文案。**

原因：`DC_E_PROFILE_BAD_VALUE` 一码两用 —— `field="cycleUs"` 是解析失败（进 `errors`，阻断）；`field="Timing/@cycleUs"` 是"未测定"（进 `warnings`，不阻断）。只看 code 会把它显示成同一条提示，把"配置写错了"和"周期还没测"混为一谈。

同理，两个地址码必须按 `field` 分辨：`ADDR_GATE_UNVERIFIED` → `field="addrSource"`（去飞控方要地址）；`ADDR_GATE_ZERO_ADDR` → `field="addr"`（地址表被填错/标错，回去改工程配置）。

本条规则已由 QA 的 A17-12..15 用"`field` 字符串精确相等"钉住——谁改掉任一 `field` 的值，断言立刻挂。

---

## 五、代码审查（四轮）

### 5.1 第 1 轮：工程师实现 → QA 独立验证判定「有条件 FAIL」

QA 另写 320 项断言，复现并发现 **2 个阻塞项**（均为"漏做"，非算法错）：

| 编号 | 问题 | 性质 |
|---|---|---|
| S1 | 03 §5.7.3 硬约束 1（`business_insn` + `nop_skip` 拒绝）完全未落地，实测被放行 | **阻塞**：放行即"跳过业务指令"，控制律输出会变 |
| S2 | `configs/PlatformProfile.xml` 未交付（04 §五文件清单明列于 U8） | **阻塞**：U16 打开配置页时无文件可读 |

另有 S3～S6（可选段 `mode` 空串、`BootBudgetUs` 覆盖显式 `provisional`、`parseU32` 负号、`cycleUs=0` 无提示）与疑点 4/7。

### 5.2 第 2、3 轮整改

| 编号 | 整改 | 结果 |
|---|---|---|
| F1 | `checkResumeInsnKind()`，逐点报错 | ✅ 关闭（含 3 条反例：全 `nop_anchor` / `insnKind` 缺失 / 拼错 `nop_skup` 均不误拦） |
| F2 | 交付配置实例（逐字节复制） | ✅ 关闭 |
| F3 | `parseULong` 拒负号 | ✅ 关闭（`"-1"`/`" -1"` 拒，`"+1"` 仍收，`0xFFFFFFFF` 上界不误伤） |
| F4 | `BootBudgetUs` 缺 `value` 时只置 0 | ✅ 关闭 |
| F5 | 四可选段 `mode` 空串兜底 | ✅ 关闭 |
| F6 | 地址门禁补 `verified+addr==0`（独立码）；`cycleUs==0` 告警 | ✅ 关闭 |
| 疑点 7 | `cfg.addr != profile.addr` → warning | ✅ 关闭（且断言"一致时 warnings 必须为空"，防噪声） |
| 新增 | `DcGateResult` 上方"下游必须知道的 5 条约定" | QA 逐条对照实现，全部成立 |

**审查结论：通过。** 无新增源码缺陷。

### 5.3 第 4 轮：QA 又挖出一条同类旁路（`parseU32` 高位溢出）

前三轮都盯着"负号折绕"这条路径，**没人测溢出**。QA 在按 F3 的要求给 `parseU32` 补直接单测时撞出来：

| 输入 | 修复前 | 应为 |
|---|---|---|
| `"0x100000000"`（多打一位） | `true`、值 `0xFFFFFFFF` | `false` |
| `"9999999999"` | `true`、值 `0xFFFFFFFF` | `false` |
| `"4294967296"`（2³²） | `true`、值 `0xFFFFFFFF` | `false` |
| `"0xFFFFFFFF"` | `true`、`0xFFFFFFFF` | **保持 `true`** |

**根因**：`strtoul` 溢出时返回 `ULONG_MAX` 并置 `errno = ERANGE`；而原判据只有 `v > maxValue`。32 位 Windows 上 `ULONG_MAX == 0xFFFFFFFF == parseU32 的 maxValue`，**这个判断恒为假**。`parseU8/parseU16` 逃过一劫，只因为它们的上限小于 `ULONG_MAX`。

**危害与 F3 完全同族**：`addr="0x100000000"` + `addrSource="verified"` → `addr != 0` 成立、`addrSource == verified` 成立 → **两道门禁全放行**。等于"堵了负号那头，高位这头还开着"。

**修复**（`MiniXml.cpp`，3 行逻辑 + 1 个 include）：

```cpp
errno = 0;
const unsigned long v = strtoul(text.c_str(), &end, 0);
if (end == text.c_str() || end == NULL || *end != '\0' || errno == ERANGE)
```

代码里留了注释说明"为什么不能只靠 `v > maxValue`"——这条注释比代码重要：判据看起来完全正确，错在它在这个类型宽度下恒为假，不写下来，下一个重构的人很容易把它"简化"掉。

**交叉验证（我另做的同类风险扫描）**：本模块 `strtoul/strtod` 家族共 4 个调用点，另 3 处免疫 —— 实体解码靠 `cp == 0 || cp > 0x10FFFF` 拦饱和（`ULONG_MAX` 必超限）；`parseRatioText` 用 `strtod` 且靠 `!(v>=0 && v<=1)` 拦 `±HUGE_VAL`；`parseU8/parseU16` 上限小于 `ULONG_MAX`。

**为什么不留到 U16**：它与刚修完的负号是同一行代码的同一类缺陷，现在改一次比回头再改一次便宜；且它是**唯一能绕过两道新门禁的已知路径**，带着它签收等于交付一个已知洞。

**QA 收尾时又做了两件超出要求的事**（记下来，这是正确的验证姿态）：

1. 我给的三处"免疫"是**推理结论**（实体解码有 `cp > 0x10FFFF`、`parseRatioText` 有 `[0,1]` 判、`parseU8/U16` 上限小于 `ULONG_MAX`），QA 把它变成了**15 条断言**（A17 段）：`&#xFFFFFFFF;` 必拒、`&#x10FFFF;` 必收且输出 4 字节 UTF-8、`ratio="1e400"` 必拒且 `hookRatio` 不被写成 inf、`ratio="1e-400"` 下溢接受为 0。理由正确：将来有人把 `strtoul` 改成 `atoi`，"推理安全"会静默失效，断言不会。
2. 把 §4.4 的三元组展示规则**钉成断言**：`cycleUs==0` 的 warning `field` 必须**恰好**是 `Timing/@cycleUs` 且不产生 error；`cycleUs="abc"` 的 error `field` 必须**恰好**是 `cycleUs` 且不产生 warning。理由是这条规则完全依赖两个字符串精确匹配，不钉住，U16 照规则实现时会踩空。

### 5.4 两条流程问题（已记录，影响文档与后续维护）

1. **交付申报与实现不符**（三次）：① 第 2 轮报"追加 2 个错误码"，实际 3 个；② 曾描述"`verified+0` 仍报 `ADDR_GATE_UNVERIFIED`"，与最终实现（独立码 `ADDR_GATE_ZERO_ADDR`）不符；③ 给 U16 的"权威映射表"序号错 6 行（第二版仍错 5 行）。代码本身正确，但**若按错的申报写 U16 映射会写错一整段界面文案**。→ 纪律：**申报的任何数字（码序号、行号、md5、断言数）必须贴实测输出，不许凭记忆复述。**
2. **"改完了"之后文件仍在变**：QA 核对期间 `PlatformProfile.h` 从 8806 B 涨到 10316 B（补注释），导致工程师给的行号全部失效；补丁落盘时也出现过"声明冻结中、实际已写入"的时间差。
3. **中间态测试副本被当基准**：工程师曾拿 QA 改到一半的 330 条副本跑出"324/330"，与 QA 的正式套件（538 条）不是同一份。

> 三条的解法是同一条：**交付即冻结；由主理人发 md5 → 验证方校验 md5 → 跑 → 报 md5**。U8 后半程改用这套口径后，再没出现认领错版本的情况。

---

## 六、遗留

### 6.1 建议 U16 前处理（**已全部闭环 → 见 `U08b-取值域白名单与条件必填.md`**）

> 2026-10-23 追加：下表 1、2 两项已在 **U8b** 批次实施并签收（613/613），详见 `U08b-取值域白名单与条件必填.md`。第 3 项（错误码口径同步 02/03 号文）转 U16 前文档任务。

| 序 | 遗留 | 影响 |
|---|---|---|
| 1 | `CycleHeartbeat mode="manual"` 缺 `entryPpId/exitPpId` 仍不报错（03 §2.5.3 写"必填"） | 心跳点绑不上 → `cycle_done` 永为 0 → 目标机死锁，属"到目标机才知道"的坑 |
| 2 | **6 个枚举属性的取值域白名单**（`insnKind`、`ResumeStrategy@mode`、`HookInstall@mode`、`WaveEncoding@mode`、`Go@mode`、`CycleHeartbeat@mode`）：非空但不在白名单 → `PROFILE_BAD_VALUE`；缺失/空串仍按 F5 取默认值、不报错 | **安全约束可被拼写错误绕过**：`insnKind="business_insn "`（尾随空格）/`"Business_Insn"` 会让 `nop_skip` 冲突检查静默失效，而配置照常 `loaded=true` |
| 3 | 错误码口径需同步到 02/03 号文（3 个新码 + 两码两 field + 一码两用） | 目标机 `sitdbg` 若按旧表实现会错位 |

**本批明确不做的两项**（写下来免得日后被当成漏项）：

| 属性 | 不做的理由 |
|---|---|
| `Point/@role`（`inject`/`write`/`sample`/`observe`） | 当前**没有任何代码消费**这个字段，是描述性元数据。过严校验只新增"合法配置被拒"的可能、无安全收益；而它恰是飞控方最可能扩展取值的字段 |
| `PcSemantics/@mode` | 整元素当前未解析，要校验得先加字段（改 API），超出"清理"范围 |

> 三个口径要点：
> 1. **白名单只校验"非空"值** —— 元素缺失、属性缺失、空串仍走 F5 的默认值路径，一行不改（F5 管"没声明怎么办"，白名单管"声明了但不在域内"，两件事正交）；
> 2. **必须与 QA 同步改断言** —— 会翻转现有 4～8 条 `mode="whatever"` 断言（从"原样收下"翻成"必须报 `BAD_VALUE`"），不同步必然被误判成回归；
> 3. **合法值从原文 grep 取、不凭记忆** —— 且注意 `grep 'role="'` 会命中 `PlatformProfile.example.xml:151-156` 里被注释的 `<Register role="addr"/"ctrl">`，那不是 `Point` 的合法值。

### 6.4 白名单批次施工说明（口径已裁定，待开批次时照此执行）

#### 6.4.1 六个落点与合法值（出处为实测行号）

| # | 属性 | 合法值 | 出处 |
|---|---|---|---|
| 1 | `Point/@insnKind` | `nop_anchor`、`business_insn` | example:72 |
| 2 | `ResumeStrategy/@mode` | `nop_skip`、`single_step_rearm`、`os_managed`、**`unresolved`** | example:59/61/63 + **:67** |
| 3 | `HookInstall/@mode` | `os_api`、`vector_patch`、`trampoline`、`unresolved` | example:45 |
| 4 | `WaveEncoding/@mode` | `fixed_q`、`soft_float`、`offline_table` | example:120-122 |
| 5 | `Go/@mode` | `auto`、`manual` | example:134-135 |
| 6 | `CycleHeartbeat/@mode` | `auto`、`manual` | 03 §2.5.3 |

> **⚠️ 最容易抄错的一条（我已实测核实）**：`ResumeStrategy` 的注释（example:59/61/63）**只列了 3 个值**，不含 `unresolved`；但 example:67 与随包实例 `SITTool/configs/PlatformProfile.xml:67` 实际写的就是 `mode="unresolved"`。
> **白名单必须纳入 `unresolved`**，否则我们自己的发布配置会被自己拒掉。这是"照文档抄不如照实测"的典型，抄表时以 example 的**实际属性值**为准，注释只是参考。

#### 6.4.2 `checkEnumAttr` 语义（一句话 + 三条约定）

**空/缺失 → 返回 true 且不报错（F5 默认值通路不变）；非空且不在表内 → 报 `PROFILE_BAD_VALUE` 并返回 false；命中 → true。**

```cpp
static bool checkEnumAttr(const XmlNode &node, const char *attrName,
                          const char *const allowed[], size_t allowedCount,
                          const char *field, std::vector<DcError> &errors,
                          DcGroup group = DC_GROUP_GENERAL, int index = -1);
```

- `field` 约定用 **`"元素/@属性"`** 形式（如 `"ResumeStrategy/@mode"`），与 §4.4 三元组展示规则一致；
- **不修改已解析字段**（非法值原样保留，供 U16 回显"你写的是什么"）；`errors` 非空 → `loaded` 自然为 false；
- **执行顺序**：先 `checkEnumAttr`，再走 F5 的 `if (mode.empty()) mode = <默认值>` —— 保证空串永远到不了报错分支。

#### 6.4.3 会翻转的断言（开批次时与 QA 同步改）

从「`loaded=true`、值原样保留」翻成「`loaded=false` + `PROFILE_BAD_VALUE`」：

| 触发输入 | `field` |
|---|---|
| 四段 `mode="whatever"` | `HookInstall/@mode` 等各自 |
| `CycleHeartbeat mode="whatever"` | `CycleHeartbeat/@mode` |
| `ResumeStrategy mode="NOP_SKIP"`（大小写） | `ResumeStrategy/@mode`（**且不得**报 `RESUME_INSNKIND_CONFLICT`，值不等于 `nop_skip` 冲突检查不命中） |
| `insnKind="business_insn "` / `"Business_Insn"` / `"business"` | `insnKind` |

**必须仍放行（不许翻转）**：六个属性各自的全部合法值 + **属性缺失** + **空串**；另外 `Point/@role="whatever"` 仍须 `loaded=true`（本批不锁 role）。

#### 6.4.4 施工顺序

1. **与「`CycleHeartbeat mode=manual` 时 `entryPpId/exitPpId` 条件必填」同批**（都在 `parseOptionalSections` 的 CycleHeartbeat 段，分两次要改两遍同一函数）；
2. 落盘前先把 6.4.3 的翻转清单发 QA 确认 → 落盘 → 立刻报 `md5` → QA 复跑；
3. 白名单表放 `.cpp` 匿名命名空间，**预计只改 `PlatformProfile.cpp`**（`.h` md5 不变）。

### 6.2 可长期保留（6 项）

`sourceNote` 单字段后者覆盖前者（`errors[]` 已能定位）；阻断态摘要吞掉"时序拟定"标记；`schemaVersion`/`id` 接受 `0x` 前缀；`declaredPointCount` 非法时置 0、无法区分"未声明"与"非法"；`out.points.push_back(parseOnePoint(..., out.points))` 的别名传参（当前正确但脆弱）；注释里"规则 N"编号跳号。

### 6.3 单开工单（既有问题，非 U8 引入）

| 序 | 问题 | 处置时点 |
|---|---|---|
| 1 | **`configs/` 目录没有任何随包机制**：`vcxproj` 无 `PostBuildEvent`/`xcopy`，仓库无部署脚本，`x64\Debug\SITTool\configs\` 下 10 个文件全靠手工拷 | 打包阶段。**联调前必须手工把 `SITTool/configs/PlatformProfile.xml` 拷到运行目录 `configs\`**，已列入 U20 发布核对项 |
| 2 | `vcxproj` 仅 `Debug\|x64` 配了 `.\..\shared\proto`，另 3 个配置没有（现因 include 全是相对路径未爆） | **U9**（该步要动通信层与 proto 常量，四个配置一次补齐） |
| 3 | `debugconfig/` 内 BOM 风格不统一（`MiniXml.*`/`Compiler.*`/`XmlIO.*` 无 BOM，其余有） | 统一转码时一起做；本步按纪律**未改既有编码** |

---

## 七、与下一步的接口

U9（分片 + 停等重传）会直接消费本步产物：

- `DcGateResult::canBuildConfig()` —— 下发前置条件，**为 false 时 U9/U17 不得发出任何分片**；
- `profileHookBudgetUs()` / `profilePreSegmentUs()` / `profilePostSegmentUs()` —— 超时阈值初值（`200 ms` 片超时、`2 s` 整包回执）的合理性校验基准；
- `DC_E_*` 三码 —— `ConfigTransmitter` 的失败分类要沿用同一套码，不另立。

- 下一施工步：**U9 `ConfigTransmitter` 骨架（分片 + 停等重传，纯逻辑、不含 socket）**。
