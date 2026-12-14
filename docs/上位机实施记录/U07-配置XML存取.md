# U07 配置 XML 存取 · 执行记录

- 日期：2026-10-23
- 对应：`docs/技术实现改进方案/04-上位机详细实施步骤.md` U7 / 03 号文 §3.1.2 注（显示属性只存 XML）
- 性质：新增 4 个文件；**42 项断言本机跑通，零编译告警**

---

## 一、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `data/debugconfig/MiniXml.h/.cpp` | 极小 XML 文档（属性型子集）：`XmlNode` 树 + 解析 + 序列化 + 转义 + 数字解析 |
| 新增 | `data/debugconfig/DebugConfigXmlIO.h/.cpp` | `DebugConfigDocument`（模型 + 显示属性）↔ XML 文本 |
| 修改 | `DebugConfigValidator.h/.cpp` | 追加 3 个错误码：`XML_PARSE` / `XML_MISSING_ATTR` / `XML_BAD_VALUE`（追加在尾部） |
| 修改 | `SITTool.vcxproj` / `.filters` | +2 ClCompile、+2 ClInclude |

---

## 二、为什么自己写一个"极小 XML"，而不用 QDomDocument

工程里所有 XML 都是 `QDomDocument` 读的（`ConfigInfo.cpp`、`TestRunConfigInfo.cpp`）。本步却另写了一个 `MiniXml`，理由只有一条，但足够硬：

> **这一步唯一要验的是"模型 ↔ 文本"的保真度。依赖 Qt 就只能在你开着 VS 的机器上验。**

所以做了这个切分：

| 层 | 依赖 | 职责 |
|---|---|---|
| `MiniXml` + `DebugConfigXmlIO` | 纯 C++（`<string>`/`<vector>`） | 模型 ↔ 文本，**可在本机单测** |
| 上层（U16） | Qt | `QFile::readAll()` / `write()` 两行，不参与任何映射逻辑 |

代价与限制写清楚，免得以后有人拿它读外部文件：

| 支持 | 不支持（遇到直接报错，不猜） |
|---|---|
| XML 声明、注释 | 文本节点（数据全在属性里） |
| 元素、自闭合元素 | CDATA、DTD、命名空间、处理指令 |
| 双引号属性值、5 个预定义实体、`&#NN;` / `&#xNN;` | 单引号属性值、多根元素 |

顺带一个实际收益：U16 的文件读写用 `QFile` 而不是 `std::ofstream`，**中文路径不会踩 ANSI 编码坑**。

---

## 三、XML 结构

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- W5000 调试运行配置。显示名/单位/备注只在本文件，不进入下发字节流。 -->
<DebugConfig schema="1" name="3 号试验·纵向通道" note="..." cpuId="2">
  <Points>
    <Point ppId="0" addr="0x00001000" enable="1" prio="0" triggerCycle="0" dutyMask="7" name="表决前"/>
  </Points>
  <Samples>
    <Sample varId="10" addr="0x00002004" type="6" width="4" cpuId="2" ppId="0" name="俯仰角速率" unit="deg/s"/>
  </Samples>
  <Writes>
    <Write addr="0x12345678" type="2" width="4" targetValue="0xA1B2C3D4" startCycle="0" endCycle="100" ppId="0" name="配平量" unit="rad"/>
  </Writes>
  <Waves>
    <Wave waveType="3" targetType="6" targetWidth="4" amp="0x000003E8" freq="10" freqEnd="50"
          startCycle="0" endCycle="200" targetAddr="0x00003000" injectMode="1" ppId="0" name="俯仰扫频"/>
  </Waves>
  <Go mode="0" autoGoCycle="33"/>
</DebugConfig>
```

四个口径：

1. **`slot` 不进 XML** —— 它是编译期分配的派生量，写进文件只会出现"文件里的槽位和实际分配不一致"的双源问题。所以 `debugConfigFromXml` 返回的 `slot` 全是 0，编译时重新算。
2. **`cpuId` 必须进 XML** —— 因为它**不在**字节流里（U6 已确认：逐 CPU 各一份，CPU 号由"发给谁"隐含）。不存就丢了。
3. **地址用 `0x%08X` 写、十进制与 `0x` 都能读** —— 便于人工核对地址，也容忍手改。
4. **`schema="1"` 只接受 1** —— 读到 `schema="2"` 直接报错，避免把高版本文件读成半截（比"尽力解析"安全）。

### 3.1 显示属性的对齐规则

`pointMeta` / `sampleMeta` / `writeMeta` / `waveMeta` 与模型容器**按下标对齐**：

- 条目数 > meta 数 → 缺的按空串处理（**不报错**）。理由：界面上刚点"新增一行"还没填名字，不该保存失败；
- meta 数 > 条目数 → 多的忽略。

这条写进了头注释，因为它是"隐式契约"，不写下来半年后会有人问"为什么我的名字丢了"。

---

## 四、判据验证（42 项，本机实跑）

| 类别 | 断言 |
|---|---|
| 转义 | 5 个实体往返还原；`&#x4E2D;`→"中"；输出里无裸 `& < > "` |
| 数字 | `0x1F`→31、`"31"`→31、`0x100` 超 u8 拒绝、空串拒绝、带垃圾后缀拒绝 |
| 解析 | 嵌套/自闭合/注释/实体都支持；根属性与子节点计数正确 |
| 语法错 | 未闭合标签、文本节点、单引号属性均被拒；错误信息**带行号** |
| 往返 | 模型全字段一致（忽略 slot）；配置名/备注/四组显示名与单位一致（含 `&`、含空单位） |
| **核心判据** | 存 → 读 → 再编译，**字节流逐字节相同**；组表也相同 |
| **显示属性隔离** | 只改配置名/变量名/单位：**字节流不变**，但 XML 文本确实变了 |
| 缺属性 | 删 `cpuId` → `XML_MISSING_ATTR` |
| 值非法 | `type="abc"` → `XML_BAD_VALUE`；`schema="2"` → `XML_BAD_VALUE` |
| 语法错码 | 半截 XML → `XML_PARSE` |
| 容错 | BOM + CRLF 可解析；未知元素被忽略（向前兼容）；meta 少于条目可读写 |
| 空配置 | 往返成功 |
| 落盘 | 写入临时文件再读回，解析成功且模型一致 |

---

## 五、代码审查

| 审查项 | 结论 |
|---|---|
| 是否引入 Qt 依赖 | ✅ 两个新文件均无 Qt，只用 `<string>`/`<vector>`/`<stdio.h>`/`<stdlib.h>` |
| 解析是否会越界 | ✅ 全部按 `pos < size` 判断；`text[pos]` 访问前均有边界检查 |
| 是否会死循环 | ✅ 每个分支要么 `advance()` 要么 `return`；`skipUntil` 逐字符前进 |
| 错误能否定位 | ✅ 所有语法错误带行号；属性错误带 `(组别, 条目下标, 字段名)` |
| 未知元素策略 | 忽略（向前兼容）——已在头注释与测试里明确，不是"忘了报错" |
| 是否静默修正数据 | ✅ 不修正：缺属性、值越界一律报错，不做默认值填充 |
| 数字解析是否接受负数/超范围 | ✅ `strtoul` + 全串消费校验 + 上限检查；负数会被 `-` 拒绝 |
| `schema` 策略 | 只认 1，读到更高版本直接拒（不留"尽力解析"的灰区） |
| 编码/行尾 | ✅ 新文件 UTF-8 BOM + CRLF；XML 输出为 UTF-8（内容原样透传，不转码） |
| 是否影响 U6 判据 | ✅ U6 的 44 项仍应通过（编译器未改，只加了错误码）；本步未触碰 `compileDebugConfig` |

**审查结论：通过**。

---

## 六、遗留

| 序 | 遗留 | 时点 |
|---|---|---|
| 1 | 文件读写（`QFile` + `QString` 路径）未实现 —— 刻意留给 U16，避免 `std::ofstream` 在中文路径下踩 ANSI 编码 | U16 |
| 2 | `MiniXml` 不支持文本节点。如果将来配置里要放"多行说明"，得改成支持文本（或把说明拆成多条属性） | 按需 |
| 3 | `schema` 升级策略：目前只认 1。若将来加字段，需要写"1→2 迁移" | 字段变更时 |
| 4 | 显示属性里的"缩放系数/量纲换算"（如 `scale`）尚未定义 —— 03 号文只提到"显示名、单位"，未提换算 | 待定，U16 前确认 |

- 下一施工步：**U8 `PlatformProfile` 读取 + 两条门禁**（地址门禁 `addrSource != verified`、时序门禁 `provisional`），这是"防止拟定值被当成真值用"的关键一步。
