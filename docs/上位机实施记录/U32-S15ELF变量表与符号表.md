# U32 · S15 ELF 变量表与符号表对不上（Q-01 / Q-03）

- 日期：2026-11-05
- 对应步骤：`00d-未完成项实施步骤` S15
- 台账项：Q-01（树里能选到 ELF 里没有的符号）、Q-03（4179 个符号只解析出 82 个 `<VarName>`）
- 性质：**解析口径修正 + 诊断增强**，不改协议、不改界面布局

---

## 一、先把账算清：4179 → 82 不是"丢了 4097 个"，是四层筛下来只剩这些

实测对象：`configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf`（12,302,408 B，ELF64 / AArch64），
工具用工程自带的 `configs/Setting/readelf.exe`、`configs/Setting/gdb.exe`。

```
readelf -s CPU1_CL.elf   → Symbol table '.symtab' contains 4178 entries
```

| 层 | 剩余 | 被谁筛掉 | 说明 |
|---|---|---|---|
| 符号表条目 | **4178** | — | 台账写的 4179 是"含表头那一行"的数法 |
| Type == OBJECT | **518** | 3660 | FUNC 2505 / NOTYPE 986 / FILE 133 / SECTION 36 —— **本来就不是变量** |
| Bind == GLOBAL | **90** | 428 | LOCAL 104（`static` 文件作用域）、WEAK 324（C++ RTTI/vtable）—— **这一步是本步的主错** |
| gdb `ptype` 成功 | **82** | 8 | 2 个 UND 无地址、3 个名字被 readelf 截断到 25 字符、3 个带 `@@GLIBC` 版本后缀 |

所以"4179 个符号只出来 82 个"的真实结构是：**只有 90 个进入了 gdb，其中 8 个还因为名字不完整被 gdb 判为 "No symbol"**。
台账把它当"少解析了 4097 个"，其实是把函数、节、文件名全算进去了。

### 1.1 主因之一：`readelf -s` 把符号名截到 25 字符

`ReadElfTool::start()` 原来只传 `-s`，readelf 默认按 80 列排版：

```
_ZN3zmq5ctx_t13max_socket            ← 实际是 ...5ctx_t13max_socket_idE
_ZTIN10__cxxabiv115__forc            ← 实际是 ...__forced_unwindE@@CXXABI_1.3.2
```

截断后的名字丢给 `gdb ptype` 必然失败：

```
(gdb) ptype _ZN3zmq5ctx_t13max_socket
No symbol "_ZN3zmq5ctx_t13max_socket" in current context.
```

实测该 ELF 里**名字超过 25 字符的 OBJECT 符号有 214 个**（LOCAL 49 / WEAK 162 / GLOBAL 3）。
在这个 ELF 上它们恰好都是 C++ 运行库符号，所以"没感觉到丢"；换成控制律 ELF（`g_CtrlLaw_Vote_Out_LeftAileron...` 这种名字）
就是**成片静默丢失**——变量名越长越取不到，而且不报错。

### 1.2 主因之二：只收 `GLOBAL`

`SymbolTableInfo::getGVNameList()` 原来是 `item.isObject() && item.isGlobal()`。
嵌入式 C 工程里 `static int g_xxx;`（文件作用域）是常态，它的 Bind 是 **LOCAL**，于是整片进不来：

| 符号 | Bind | 类型 | 旧规则 | 新规则 |
|---|---|---|---|---|
| `g_is_runing_alone` | LOCAL | `_Bool` | ✗ | ✓ |
| `g_notify_msg` | LOCAL | `sync_msg_t` | ✗ | ✓ |
| `g_sem` | LOCAL | `union {...}` | ✗ | ✓ |
| `g_tick_handler` / `g_tick_timer_id` / `g_sync_mq_id` | LOCAL | 指针/整型 | ✗ | ✓ |
| `is_process_terminate` | LOCAL | `_Bool` | ✗ | ✓ |

`ptype` 与 `p &()` 对 LOCAL 一样有效（实测地址与 readelf 完全一致）：

```
$1 = (_Bool *) 0x49f948 <g_is_runing_alone>
$1 = (sync_msg_t *) 0x49f950 <g_notify_msg>
```

### 1.3 Q-01 的证据复盘：`addrin` / `AlisubMsgTable` 不在解析产物里

| 台账说法 | 实测 |
|---|---|
| 树里能选到 `addrin` | `readelf -sW \| grep -i addrin` 只有 `getaddrinfo@@GLIBC_2.17` / `freeaddrinfo@@GLIBC_2.17`（FUNC）。**当时的证据是子串搜索的误判** |
| 树里能选到 `AlisubMsgTable` | 全部 17 份 `configs/ElfFile/ParseXML/*.xml` 里**一次都没出现**；ELF 里也只有 `AllSubMsgTable` |
| 树与 ELF 不一致 | 树的行来自 `m_gvNameList`，它就是 `m_gvNameInfoList` 的投影，后者只由 gdb `ptype` 成功的符号填充 —— **结构上不可能出现 ELF 里没有的名字** |

结论：Q-01 是"旧缓存 + 手误读证据"叠出来的假象，真正的缺口是 Q-03 的漏收。

---

## 二、改法

### 2.1 抽出唯一筛选层 `Elf/ElfData/ElfSymbolFilter.{h,cpp}`（纯 C++）

与 S14 的 `ElfAbiProbe` 同思路：规则单独一层，无 Qt、无 Q_OBJECT，可 `g++` 独立单测。
`SymbolTableInfo.cpp` 是既有 **GBK** 文件，规则写在那里既难改也难测，本步只留三行调用。

判定顺序（同时就是计数顺序）：

| # | 规则 | 理由 |
|---|---|---|
| 1 | Type != OBJECT | 函数/标号/节/文件名都不是变量 |
| 2 | 名字为空 | 无法 `ptype` / `p &()` |
| 3 | Ndx 是 UND/ABS/COM 或地址 0 | 没落段，取不到地址 |
| 4 | Size <= 0 | 没宽度，读写长度无从确定（`__dso_handle`、`__TMC_END__` 都是 0） |
| 5 | 名字以 `_Z` 开头 | C++ mangled（RTTI/vtable/typeinfo） |
| 6 | 名字含 `@` | 符号版本（`stdout@@GLIBC_2.17`），gdb 不认这种写法 |
| 7 | 名字含 `.` | C 标识符不含点；带点的是编译器生成（`completed.7761`、`DW.ref.*`） |
| 8 | 名字以 `__` 开头 | 工具链内部符号 |
| 9 | 同名重复 | 保留第一个并计数（static 跨编译单元可能重名） |

**两种绑定都收**（GLOBAL / LOCAL），这是本步的核心修正。
本层只看语法特征、不猜语义；"有没有调试信息"仍由 gdb `ptype` 决定，失败会计数留名。

### 2.2 `ReadElfTool` 改 `-sW`

关掉 80 列排版，名字原样输出。

### 2.3 解析统计打通到日志与界面

| 位置 | 内容 |
|---|---|
| `ElfParseTool::slotReadElfFinished` | 打一行"ELF 符号筛选：条目 4178，候选 103（跳过 非OBJECT 3660 / 未落段 2 / 宽度0 7 / C++mangled 397 / 版本后缀 3 / 带点 6 / 工具链 0 / 同名 0）" |
| `GdbParseVarTypeTool` | 新增 `requestCount / parsedCount / failedCount / failedNameList`；结尾打"候选 → 取到类型 → 失败 → 最终可用"，失败名字列前 10 个 |
| `DcVarPickerDialog` | 顶部由"实际 ELF / 变量 N 个"改成"实际 ELF / **符号 4178 / 候选 103 / 可用 N**"，差在哪一步一眼可见 |

### 2.4 解析产物加版本号（否则改了代码也看不到变化）

`ElfFileChoiceUI` 原来只比"ELF 修改时间 + 路径"。**解析规则改了但 ELF 没改**时，缓存时间戳照样对得上
→ 永远不重建 → 界面还是旧的 82 个。这就是 Q-03"改了也白改"的机制。

- `ElfFileBaseInfo` 新增 `m_parserVersion`，落进 `BaseInfo@parserversion`
- `CurrentElfParseVersion = 2`（1/0 = 本步之前）；版本不符即视为过期，删缓存重建

### 2.5 顺带修掉两个会把重建流程炸掉的 bug（同一个函数）

重建一旦真的发生，这两处就会踩到：

| 问题 | 原代码 | 后果 |
|---|---|---|
| map 的 key 用错 | `m_elfFileDataProcMap[cpuName].contains(fileInfo.fileName())`，键实际是**不带扩展名**的 `CPU1_CL` | 永远查不到；而且查到后立刻 `->deleteLater()`，`nullptr` 解引用 → **崩** |
| `break` 打断 ELF 列表 | 查到后 `break` 跳出 `for (j...)` | 同一 CPU 的第 2 个 ELF（`CPU1_hello`）被整个跳过 |
| 过期清理过宽 | `m_elfFileDataProcMap.remove(cpuName)` | 把同 CPU 另一份 ELF 的解析结果一起从内存抹掉，本轮又只重建这一份 → 那份丢了 |

### 2.6 修掉编译阻塞的相对 include（不修则 S17 编不过）

`Elf/ElfFileChoiceUI.cpp`、`SolidifyUI/SolidifyTabUI.cpp` 里各有一对**多两层**的 `../`：

```cpp
#include "../../data/DataManager.h"   →  ../data/DataManager.h
#include "../../SITTool.h"            →  ../SITTool.h
```

从 `SITTool/Elf/` 出发 `../../` 已经到工程根之外（`E:/Project/VS_Project/data/...`），
连同 `.\GeneratedFiles` 这条 include 目录也兜不住（`GeneratedFiles\..\..\data` 同样出界），
所以这两个文件**当前状态编不过**。

顺带说明：全仓另有 **20 处**"多一层"的 `../`（`Elf/ElfData/*`、`UI/DockWidget/*`、`PlotUI/graph/BaseGraphUI.h` 等）。
它们靠 MSVC 把 `/I .\GeneratedFiles` 当基准再拼相对路径（`GeneratedFiles\..\data\…`）恰好能命中，
所以一直能编过 —— 属于"能跑但语义脆弱"，统一整理留到 S17，不在本步扩大改动面。

### 2.7 S14 遗留：新增文件漏 BOM

`data/ElfAbiProbe.h/.cpp` 含中文却没有 BOM。MSVC 无 `/utf-8` 时按代码页 936 解析，
UTF-8 中文串会被读成 GBK 双字节 → `C2001 常量中有换行符` 一类连锁错误。本步补上 BOM（内容零改动）。

---

## 三、改动清单

| 文件 | 改动 |
|---|---|
| **`Elf/ElfData/ElfSymbolFilter.h/.cpp`** | **新增**（纯 C++）：9 条筛选规则 + 分支计数 + 中文短名 |
| `Elf/ElfData/SymbolTableInfo.h/.cpp`（**GBK**） | `getGVNameList(SymbolFilterStat*)` 改为调用筛选层并回填计数；保留 `isObject/isGlobal` |
| `Elf/ElfData/ReadElfTool.cpp` | `-s` → `-sW` |
| `Elf/ElfData/ElfParseTool.cpp` | 解析符号表后打筛选统计日志 |
| `Elf/ElfData/GDB/GdbParseVarTypeTool.h/.cpp` | 候选/成功/失败计数 + 失败名单 + 结尾汇总日志；`type` 变量初值显式化为 0 |
| `Elf/ElfData/ElfFileInfo.h/.cpp` | `CurrentElfParseVersion` + `m_parserVersion` + XML `parserversion` 读写 |
| `Elf/ElfFileChoiceUI.cpp` | 版本比对　+　修 key/`break`/清理范围三个 bug　+　两处相对 include |
| `DebugConfigUI/DcVarPickerDialog.cpp` | 顶部三个数字；旧版本解析结果给出重建提示 |
| `SolidifyUI/SolidifyTabUI.cpp` | 两处相对 include（编译阻塞） |
| `data/ElfAbiProbe.h/.cpp` | 补 BOM（S14 遗留） |
| `SITTool.vcxproj` + `.filters` | 登记 `ElfSymbolFilter.h/.cpp`（无 Q_OBJECT → 只 ClInclude/ClCompile，筛选器 `…\Elf\ElfData`） |
| `docs/上位机实施记录/test_elfsymfilter.cpp` | **新增**单测（41 条断言 + 可选真实数据统计） |

---

## 四、验收

| 项 | 判据 | 结果 |
|---|---|---|
| `test_elfsymfilter.cpp` | 全过 | ✅ **41/41** |
| 真实数据 `CPU1_CL.elf` | 4178 → 103（82 GLOBAL + 21 LOCAL），分支之和 == total | ✅ |
| 这 103 个候选逐个 `gdb ptype` | 全部取到类型（0 失败、0 no-debug-info） | ✅ **103/103** |
| 新收的 LOCAL 变量取地址 | `p &(g_is_runing_alone)` → `0x49f948`，与 readelf 一致 | ✅ |
| 真实数据 `CPU1_hello.elf` | 613 → 21（旧规则 15 GLOBAL → 12 条 `<VarName>`） | ✅ |
| `g++ -fsyntax-only` | 9 个改动 .cpp 全过 | ✅ |
| 工程文件 | XML 合法 / 无重复登记 / 筛选器引用已定义 | ✅ |
| 编码三查 | 16 个 UTF-8 文件均 BOM+CRLF；2 个 GBK 文件仍 GBK 无 BOM+CRLF | ✅ |
| 对话框数字一致 | 树行数 == `m_gvNameList.size()` == "可用"（同一容器，结构上恒等） | ✅ 代码级 |

### 新旧口径对照（同一份 ELF）

| | 旧 | 新 |
|---|---|---|
| 符号表条目 | 4178 | 4178 |
| 进 gdb 的候选 | 90 | **103** |
| 关键变量 | 只到 GLOBAL | **含 `static`（LOCAL）** |
| 名字长度 | 25 字符截断 | 原样（`-sW`） |
| 失败可追溯 | 无（只打一行 warn） | 计数 + 名单 + 日志汇总 |
| 规则变化后 | 旧缓存继续用 | 版本号不符即重建 |

> 注：本步**没有**重新生成 `configs/ElfFile/ParseXML/*.xml`（那需要跑 GUI 里的 gdb 解析流程）。
> 首次打开 ELF 解析对话框（同步调试 → 构型管理 →「ELF 变量表」）时，
> 版本号 0 ≠ 2 会触发 8 个 CPU 的 CL/hello 共 16 份缓存重建，
> 重建完成后「调试配置 → 选变量」顶部的数字才会从 82 变成新的值。

---

## 五、已知限制

| # | 项 | 说明 |
|---|---|---|
| 1 | 同名 LOCAL 变量 | 两个编译单元各有 `static int flag;` 时，树里只留第一个；gdb `ptype`/`p &()` 取到的也是同一个。**不会混值，但看不到第二个**。真要区分得把地址并进显示名，属可用性问题而非正确性问题 |
| 2 | 只读 .rodata 常量也会进树 | 如 curve25519 的 `D2/X/Y/K/iv`（LOCAL，有类型有地址）。它们是真实变量，只是业务上无意义；筛选层不猜语义 |
| 3 | 名字以单个 `_` 开头 | 保留（`_IO_stdin_used`、`_9`、`_0`），因为无法从语法上判定"是不是用户变量"。双下划线与 `_Z` 已排除 |
| 4 | 地址宽度 | `SymbolItem::m_address` 仍是 `unsigned int`。本 ELF 全在 `0x46xxxx~0x4bxxxx`，无影响；若将来链接到 4 GB 以上会整条被 `toUInt` 判失败而丢符号（与 Q-02 同类，属隐患） |
| 5 | 树仍只到顶层 | 结构体成员靠展开、数组靠下标，没做成"一行一个叶子"；不影响本步判据（"可用"= 顶层行数） |
| 6 | 旧 XML 未预生成 | 见上注：需要打开一次 ELF 对话框；若不打开，`DcVarPickerDialog` 会显示"旧规则生成"提示 |
| 7 | 全仓还有 20 处相对 include 多一层 | 本步只修了会立刻阻塞编译的 4 处（`ElfFileChoiceUI.cpp`、`SolidifyTabUI.cpp` 各 2 处）。其余 20 处靠 `.\GeneratedFiles` 追加相对路径兜住、能编过，留 S17 统一核 |

---

## 六、00d 验收条目对照

| 00d 要求 | 状态 |
|---|---|
| 查 `GdbParseVarTypeTool` 的取值范围与正则 | ✅ 取值范围来自 `SymbolTableInfo::getGVNameList` 的 `OBJECT && GLOBAL`（已放宽）；"正则"实为 readelf 25 字符截断（已用 `-sW` 消除） |
| 树改为只渲染真正解析到的符号 | ✅ 本来如此（`m_gvNameList` ← `m_gvNameInfoList` ← ptype 成功），本步补了"结构上恒等"的说明与三数字对照 |
| 对话框顶部"实际 ELF / 变量 N 个"与树行数一致 | ✅ 改为"符号 / 候选 / 可用"三数字；"可用"与树行数同源同一容器 |
| 台账 Q-01 | ✅ 证据复盘为假象（见 §1.3），并加了版本号防"旧缓存冒充" |
| 台账 Q-03 | ✅ 4178 → 103 候选（+21 LOCAL、名字不再截断），103/103 取到类型 |

---

## 七、复现命令

```bash
# 1) 取符号表（必须 -W，否则名字截断）
configs/Setting/readelf.exe -sW configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf > readelf_sW.txt

# 2) 跑筛选单测（顺带打印真实数据统计）
cd "docs/上位机实施记录"
g++ -std=c++11 -O0 -o test_elfsymfilter.exe test_elfsymfilter.cpp ../../SITTool/Elf/ElfData/ElfSymbolFilter.cpp
./test_elfsymfilter.exe readelf_sW.txt

# 3) 单个符号核对类型与地址
configs/Setting/gdb.exe -batch -ex "ptype g_is_runing_alone" -ex "p &(g_is_runing_alone)" configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf
```

---

## 工程卡

```
📦 U32 · S15 ELF 变量表与符号表对不上
- 本次已交付：ElfSymbolFilter（9 条规则 + 计数）+ readelf -sW + 三数字诊断 + 解析版本号 + 3 个缓存 bug
- 单测 41/41；真实数据 4178 → 103（103/103 取到类型）；g++ 9 个 .cpp 全过；编码 16/16
- 坑：
    ① readelf 不加 -W 会把符号名截到 25 字符（214 个 OBJECT 受影响）→ 名字长的变量成片静默丢失
    ② 只收 GLOBAL 会漏掉所有 static 文件作用域变量（LOCAL），这是 Q-03 的主因
    ③ 解析缓存只比"ELF 修改时间"，规则改了永远不重建 → 改代码等于没改，故加 parserversion
    ④ ElfFileChoiceUI 里 map key 用错（fileName vs baseName）+ 查到后 break，重建时会崩/漏
- 下次/待办：
    ① VS2015 编译（本次 9 个 .cpp + 2 个新文件）
    ② 打开一次「同步调试 → 构型管理 → ELF 变量表」→ 8 个 CPU × 2 份缓存重建
       → 看"候选 103 / 可用 N"
    ③ S16（编码 / BinConfigs 路径 / 大数组拆分）
```
