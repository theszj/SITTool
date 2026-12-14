# U22 采集/写回接入 ELF 选变量 · 执行记录

> 所在整体计划的进度、未闭环问题与决策记录见 **`00-进度与问题台账.md`**。

- 日期：2026-10-27
- 对应：调试配置页重构第 2 步
- 性质：新增 4 文件（1 组纯逻辑 + 1 组对话框）+ 改 4 文件 + 工程登记 4 条；纯逻辑与 UI 均通过编译检查

---

## 一、先说一个必须记录的发现：`m_typeSize` 不可信

`PrimitiveTypeTool.cpp:13` 是这样定义类型大小的：

```cpp
#define PTDef(name) PTInfo(#name, sizeof(name))
```

即 **`m_typeSize` 是上位机编译器的 `sizeof`**。而目标 ELF 实测是：

```
$ readelf -h configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf
  Class:   ELF64
  Machine: AArch64
```

| C 类型 | 目标机 AArch64（LP64） | 上位机 Windows（LLP64） | 后果 |
|---|---|---|---|
| `long` | **8** | 4 | 按 4 字节采 → 少读 4 字节，后续槽位全错位 |
| `long double` | **16** | 8 | 同上，且协议只有 f64 |
| char/short/int/long long/float/double | 1/2/4/8/4/8 | 同左 | 无影响 |

**所以本层不采信 `m_typeSize`**，改为按目标 ABI 自己算尺寸（`DcVarMapper.cpp` 的 `dcTargetTypeSize`），`m_typeSize` 只用于"偏差提示"。

> ⚠️ **这个缺陷不只影响调试配置**：同步调试、绘图、固化都按 `m_typeSize` 解析回传数据。
> 只要控制律里有 `long` / `long double` 变量，那些界面拿到的数也是错的。
> 建议单独立项修（改 `ElfDataManager` 的三处 `m_typeSize = ptInfo.m_size`，或在 `PTInfo` 里区分"上位机 sizeof"与"目标 ABI"）。
> 本期**没有动**它，因为影响面超出调试配置页。

---

## 二、协议装不下的类型（必须让用户看见）

`sit_var_type_t` 只到 f64（8 字节），**没有 8 字节整型**。所以在 AArch64 上：

| 类型 | 能否采集/写回 | 原因 |
|---|---|---|
| `u8/i8/u16/i16/u32/i32/float/double` | ✅ | 直接映射 |
| `long` / `long long`（含 signed/unsigned 全部写法） | ❌ | 8 字节整型，协议无对应 |
| `long double` | ❌ | 16 字节，协议只到 f64 |
| 指针 | ❌ | 采的是地址值，几乎必为误操作 |
| 位域 | ❌ | 协议按字节取，位域没有字节边界 |
| 整个结构体 | ❌ | 请展开选成员（对话框里会提示） |
| 数组整块 `a[]` | ✅（≤56 B） | 单条不能超过一组（14 槽 × 4 B） |

失败原因全部给中文文案，且在**选择时**就显示（右侧列表的"下发宽度"列直接标红"不可用"），不等到下发前校验。

---

## 三、改动清单

| 类型 | 文件 | 内容 |
|---|---|---|
| 新增 | `data/debugconfig/DcVarMapper.h/.cpp` | 纯 C++ 映射层：`dcMapVarToSit()` / `dcTargetTypeSize()` / `dcMaxVarBytes()` |
| 新增 | `DebugConfigUI/DcVarPickerDialog.h/.cpp` | 选变量对话框（**锁死 CPU/ELF**，不给切换） |
| 修改 | `DebugConfigUI/DebugConfigUI.h/.cpp` | +「选择变量」按钮、`slotPickVariables`、`appendPickedVars`、`cpuFullNameOfConfig`、`nextSampleVarId` |
| 修改 | `data/debugconfig/DebugConfigTableModel.h/.cpp` | 只读列由"每组一列"改为**多列累积**（采集组需要同时锁 varId 与 cpuId） |
| 修改 | `SITTool.vcxproj` / `.filters` | +2 ClCompile / +2 ClInclude |

**关键设计选择**：

| 决策 | 理由 |
|---|---|
| 不用现成的 `GVNameTypeSelectUI` / `SynchroSettingAndGVSelectUI`，自写对话框 | 那两个都允许在框内切 CPU；调试配置逐 CPU 存盘，切过去就会选出属于别的机器的地址（正是要消灭的静默错配） |
| 采集组 `varId`、`cpuId` 设为只读 | `varId` 是槽位排序键，手改只会造出重复/跳号；`cpuId` 恒等于当前编辑 CPU，否则回填错位 |
| 地址在「确定」时批量解析，不是每选一个就查 | 地址缓存缺失时会调 gdb 解析 12 MB ELF，逐次触发会卡界面 |
| 数组整块查地址前先 `varNameRemoveArrayInfo` | 地址表 key 是变量名本身，`a[]` 精确匹配必然落空；`getVarAddress` 是精确比较（`GVAddressInfo.cpp:118`），不做去数组处理 |
| 「选择变量」入口先检查有没有启用的程序点 | 条目必须挂在已启用的点上，否则加进来必然被 `PP_NOT_ENABLED` 拦；先拦住省得白选 |

---

## 四、判据验证

### 4.1 纯逻辑（g++ 8.1, `-Wall -Wextra`）

| 测试 | 内容 | 结果 |
|---|---|---|
| `u22_var_mapper_test`（新增） | 目标 ABI 尺寸（重点 long=8 / long double=16）、8 种基础类型映射、long/long long/long double/void 全拒、指针/位域/结构体拒绝且给原因、数组 56 字节边界、ABI 偏差只提示 | **37/37** |
| `u21_write_value_test` | 写回工程量（第 1 步） | 63/63 |
| `u16b_test` | Codec 往返 | 48/48 |
| `u16_test` | 表格模型（含多列只读改动） | 28/28 |
| `test_dc_validator` | 校验器 | 28/28 |
| `u17_test` | 下发区状态机 | 38/38 |
| `u20_selftest` | 03 §3.8 十项自测 | 35/35 |
| **合计** | | **277/277** |

### 4.2 UI 层（本机无 MSVC，用 Qt 5.9.9 头 + g++ 做编译检查）

```
g++ -fsyntax-only -std=c++11 -Wall -Wextra \
    -isystem <Qt>/include ... -isystem E:/Project/common/{QtADS,QtitanRibbon4.8.0,QtXlsx,...}/include \
    -I SITTool -I SITTool/Elf -I SITTool/data/debugconfig -I shared/proto
```

| 文件 | 结果 |
|---|---|
| `DcVarPickerDialog.cpp` | 零错误；仅外部库的 `#pragma comment` 与 `auto_ptr` 弃用警告 |
| `DebugConfigUI.cpp`（含 200 行新增） | 同上，**无一条警告来自本工程代码** |

> 注：`#include "../../../common/QtADS/QtADS_Qt5.11.3.h"` 内部的 `"../include/DockManager.h"`，
> 需同时提供 `-I <common>/QtADS/include` 才能归一回原位解析。这是本机做离线检查的关键一步。

**仍未验证**：真正的 MSVC 编译与链接（本机无 VS 产品，`vswhere` 返回空）。

### 4.3 首次 MSVC 编译失败与修复（编码问题，**不是逻辑错误**）

第一次在开发机编译时，报了三类错误，全部来自**同一个根因**：

```
warning C4819: 该文件包含不能在当前代码页(936)中表示的字符
error C2001: 常量中有换行符
error C2039: "isArray": 不是"DcVarSource"的成员
```

| 现象 | 真相 |
|---|---|
| C4819 | 新建的 4 个文件**没有 UTF-8 BOM**，MSVC 按 GBK(936) 读 |
| C2001「常量中有换行符」 | UTF-8 中文字节在 936 下被拆成乱码，其中 0x5C(`\`) 变成行尾续行、0x22(`"`) 提前闭合字符串 |
| C2039「某个成员不存在」 | **连带错误**：乱码造成续行后，结构体里 `bool isArray = false;` 这类声明被吞掉，成员根本没被声明 |

也就是说：**代码逻辑是对的，`DcVarSource` 本身没有问题**，只是文件头少了 3 个字节。

**修复**：4 个新文件统一改成 **UTF-8 BOM + CRLF**；同时把 GBK 表示不了的符号换掉
（`↔` → `与`／`互转`，`↕` → `↑↓`）。

**交付前必查（固化成脚本，别再靠眼力）**：

```python
raw = open(f, 'rb').read()
bom  = raw[:3] == b'\xef\xbb\xbf'          # 必须 True
body = raw[3:] if bom else raw
crlf = body.count(b'\r\n'); lf = body.count(b'\n')   # 必须 crlf == lf
body.decode('utf-8').encode('gbk')          # 必须不抛异常（窄字符串要按 936 转码）
```

> 仓库里另有 19 个既有文件编码不统一（4 个**无 BOM**：`DebugConfigCompiler.*`、`DebugConfigXmlIO.*`；
> 15 个 BOM + 纯 LF）。它们的中文只出现在注释里，没触发 C2001，所以一直能编。
> **本次没有动它们**（会污染 diff），建议单独立项统一。

### 4.4 试运行反馈的三个问题（已修）

| # | 现象 | 根因 | 修复 |
|---|---|---|---|
| 1 | 地址列显示 `£ É Ê ¼ y alot ©` | `refreshListTable` 里写了 `QString::fromLatin1("（确定时解析）")`——中文用 `fromLatin1` 必然乱码 | 改 `fromLocal8Bit`；并在 `resolveAddresses()` 后 `refreshListTable()`，**点确定前就能看到真实地址**（未解析标红） |
| 2 | 结构体成员选不了，提示"整个结构体，请展开后选成员"，但已经展开了 | 用 `m_gvNameModeMap[gvName]` 判断，而那是**顶层全局变量**的属性：`AlisubMsgTable[].field` 的 gvName 是 `AlisubMsgTable`（struct）→ 所有成员都被误判 | 改用 `isVarNameStruct(varName, …)`——它内部先 `varNameRemoveArrayInfo` 再逐段查成员类型（`ElfDataProc.cpp:304-331`），对 `AlisubMsgTable[3].field` 返回 false |
| 3 | 数组只能整块选，`bufddis[513]` 直接"不可用" | 只实现了整块 `a[]`，没有下标入口 | 新增 `askArrayIndex()`：选中带维度的节点后弹框填下标 |

**数组下标交互**：

| 输入 | 结果 |
|---|---|
| `3`（一维） | `bufddis[3]` → char / 1B |
| `1,2`（多维） | `a[1][2]` |
| 留空 | 整块 `a[]`（**仅当整块就是变量本身**，即模板以 `[]` 结尾；带成员路径时必须给下标） |
| 取消 | 放弃这一项，不影响同批其他变量 |

- 整块超 56 字节时，"下发宽度"列标红"不可用"，tooltip 里明确提示**可以重新选并输入下标**；
- 指针显示是 `*INPUT`，`itemToVarPath` 把它剥成 `INPUT` 并记 `hasPointer`（映射层据此拒绝，不依赖类型查询）；
- `isArray` 的口径改了：**只看名字里有没有 `[]`**。`a[3]` 是单元素，按标量处理（否则会按 513 字节去算宽度）。

**教训（写进交付前检查）**：中文字面量一律 `QString::fromLocal8Bit`，
`fromLatin1` 只用于纯 ASCII（`"u8"`、`"0x"`）。

### 4.5 地址全部"未解析"（既有缺陷，非本次新增逻辑）

**现象**：选 `g_char_var`、`g_array[0][0]` 后两个都显示"未解析"；而同步调试的动态分析里 CPUID 有地址。

**为什么动态分析"能解析"**：它显示的是 `GlobalVarNameAddress.xml` 里**早就缓存过**的地址，不是现查的。

**根因链**（四步，缺一不成立）：

```
① 解析产物 ParseXML/<CPU>/*.xml 的 <BaseInfo> 存的是绝对路径：
     F:/Project/VS_Project/SITTool/.../FCCCPU1_ELF/CPU1_hello.elf
② 工程已搬到 E: 盘 → 该路径不存在（实测 QFile::exists == false）
③ ElfParseTool::extractAddressInfo 第一步就查文件存在 → 返回 false
④ getElfVarProtocolInfoMap 遇到 false 直接 return false
   → 但它在开头已经 clear 过输出 map，于是**连缓存里读到的地址也一起丢了**
   → 调用方拿到空表 → 所有变量都"未解析"
```

**实测证据**：gdb 手动查是有地址的——

```
$ gdb -batch -ex "p &(g_array[0][0])" .../CPU1_hello.elf
$1 = (int *) 0xfca0 <g_array>
$ gdb -batch -ex "p &(g_char_var)" .../CPU1_hello.elf
$3 = 0xfc90 <g_char_var> "A"        # 与符号表 address=64656 一致
```

**修复两处**（`Elf/ElfData/ElfDataManager.cpp`）：

| 位置 | 改动 |
|---|---|
| `getElfFilePath()` | 记录的绝对路径不存在时，按 `"<当前 configPath>/ElfFile/<原路径末级目录名>/<文件名>"` 重新定位；仍找不到才返回 false，并保留原值供日志显示。顺带补了 `elfDataProc` 空指针判断（原实现会崩） |
| `getElfVarProtocolInfoMap()` / `resetElfVarProtocolInfoMap()` | gdb 失败时**不再 return**，改为记日志后继续用已读到的缓存填充。否则"一个变量查不到"会连累"全部变量" |

**影响面**：这两处不只服务调试配置页——同步调试、绘图选**新**变量走的是同一条路径，之前同样会失败（只是没人注意到，因为选的都是缓存里的老变量）。

**后续建议**（本次未做）：
1. `configs/ElfConfigs.xml` 里的 `elfPath` 也还指向 F: 盘，重新解析 ELF 前应先改掉，否则新解析产物会写回老路径；
2. 更彻底的做法是解析 XML 只存**相对路径**（相对 `configPath`），从根上避免换机器就失效。

### 4.6 配置路径改为相对路径（已做）

按上一条建议落实：

| 文件 | 改动 |
|---|---|
| `SITTool/configs/ElfConfigs.xml` | 8 条 `elfPath` 由 `F:/Project/.../configs/ElfFile/XXX` 改为 `ElfFile/XXX` |
| `x64/Debug/SITTool/configs/ElfConfigs.xml` | 同上（运行时副本） |
| `data/DataManager.cpp` | `initElfDirMap()` / `initBinDirMap()` 增加 `resolveConfigRelativePaths()`：非绝对路径按 `configPath` 解析成绝对；**绝对路径原样保留**（向后兼容，且界面用文件对话框选出的路径仍是绝对） |

验证（模拟 `QDir(configPath).absoluteFilePath()`）：

```
E:\Project\VS_Project\SITTool\x64\Debug\SITTool\configs\ElfFile\FCCCPU1_ELF   存在
E:\Project\VS_Project\SITTool\x64\Debug\SITTool\configs\ElfFile\FCCCPU2_ELF   存在
```

现在有两层保护：
1. 配置写相对路径 → 换机器/换盘符自动适配；
2. `getElfFilePath()` 的回落逻辑 → 即使有人又把绝对路径写回去，只要文件名和末级目录名没变，仍能定位。

**仍未处理**：`x64/Debug/SITTool/configs/BinConfigs.xml` 里还有 `F:/.../bin/wine.bin`（固化功能用）。
它不在本次链路里，且固化的 bin 目录布局与 configs 不同（相对路径应写成 `../bin/wine.bin`），需要单独确认后再改。

### 4.7 仍然"未解析"：两件事，一件是我的 bug，一件是数据源

**① 我上一轮的回落逻辑写错了**

```cpp
QFileInfo(recordedPath).fileName()     // 对文件路径返回的是"文件名"！
```

于是候选路径拼成了 `<configPath>/ElfFile/CPU1_CL.elf/CPU1_CL.elf`（永远不存在），
`getElfFilePath` 返回 false，**gdb 那一步根本没被走到**。

改为取父目录名：`QFileInfo(recordedPath).dir().dirName()` → `FCCCPU1_ELF`，
候选变成 `<configPath>/ElfFile/FCCCPU1_ELF/CPU1_CL.elf`（实测存在 ✅）。

**② 更要紧的：这个变量根本不在这个 ELF 里**

用户选的是 `CPU: FCC1CPU1 / ELF: CPU1_CL` 下的 `addrin.sin_port` 与 `addrin.sin_zero[1]`。
用 readelf 直查该 ELF：

```
$ readelf -sW CPU1_CL.elf | grep -iE "alisub|addrin"
   83: FUNC  UND  freeaddrinfo@GLIBC_2.17     ← 只有函数
  134: FUNC  UND  getaddrinfo@GLIBC_2.17
 2046: FUNC  ... resolve_getaddrinfo(...)
```

**没有任何名为 `addrin` 的变量，也没有 `AlisubMsgTable`。**
`gdb` 的 `No symbol "addrin" in current context` 与此一致。

而 `ParseXML/FCC1CPU1/CPU1_CL.xml` 里 `<VarName>` 只有 82 个，同样不含这两个名字。
所以界面树显示的变量集与该 ELF **不匹配**——这一点靠改代码解决不了，需要先定位数据源
（诊断入口见下）。

**③ 地址解析不再依赖 gdb：符号表优先**

`readelf` 解析出的符号表本来就在内存里（`ElfFileInfo::m_symbolTableInfo`），每个 `SymbolItem`
都带 `address`。目标 ELF 是 `Type: EXEC`（非 PIE），**符号地址就是运行地址**。

`resolveAddresses()` 改为三级：

| 顺序 | 来源 | 覆盖 | 代价 |
|---|---|---|---|
| 1 | **ELF 符号表**（新增） | 顶层变量 | 一次线性查找，无外部进程 |
| 2 | 地址缓存 XML | 之前查过的任意名字 | 读一个小文件 |
| 3 | gdb | struct 成员、数组元素、非 OBJECT 符号 | 起进程 + 加载 ELF（CL 有 12MB，数秒） |

`symbolAddressOf()` 只对"名字里没有 `.` 也没有 `[`"的变量生效——符号表只有符号地址，
struct 成员和数组元素要再算偏移，那部分仍交给 gdb。
这样 `CPUID`、`bufddis` 这类常用变量**秒出**，不用等 gdb。

**④ 加了数据源诊断**

对话框顶部现在显示：

```
实际 ELF：CPU1_CL.elf　　变量 82 个　　可选：标量、结构体成员（展开选叶子）、数组（选中后可指定下标）
```

变量数与树里能看到的行数对不上时，就说明加载的解析产物与预期不符（换过 ELF、解析产物陈旧、
或同一 basename 被不同 CPU 的产物占位）。

**⑤ 未解析提示改成可执行的信息**

原来只说"缓存缺失，或需要 gdb"——现在会列出具体变量名，并指出两种真实原因
（变量不属于当前 ELF / 被优化掉），避免用户以为是工具没调 gdb。

---

## 五、已知行为（不是 bug，但要知道）

| 现象 | 说明 |
|---|---|
| 写回新行的「目标值」为空 → 该行立刻标红 | 存量行为：空串无法解析成位模式。填了值再校验即可 |
| 写回新行「结束周期」为 0 → `CYCLE_WINDOW_INVALID` | 不替用户编造周期，必须自己填（`endCycle != 0` 且 `start < end`） |
| 新行 `ppId` 取"当前选中行引用的点"，否则取"第一个已启用的点" | 都不合适时用户自己改 ppId 列 |
| 变量地址查不到时仍可加入 | 会二次确认；加入后 `addr=0`，校验器 `ADDR_ZERO` 拦住保存 |

---

## 六、遗留

| 序 | 遗留 | 时点 |
|---|---|---|
| 1 | **`m_typeSize` 的上位机 ABI 缺陷**（影响同步调试/绘图/固化，不只是本页） | 建议单独立项 |
| 2 | 数组超过 56 字节无法一条采完（协议限制），未提供自动拆分 | 待需求确认 |
| 3 | 变量名前缀未落 XML：配置里只有 addr，看不出是哪个变量（建议 `<Sample varName="...">` 只存 XML） | 第 3 步之后 |
| 4 | 「程序点」表改成自动推导 + 只读预览 | ✅ 已完成，见 **U23** |
| 5 | Tab 改名（变量采集 / 常值写回 / 波形注入） | ✅ 已完成，见 **U23** |
| 6 | 「应用到其他 CPU」按钮 | 第 5 步 |
