# U31 · S14 目标 ABI 类型宽度（Q-02）

- 日期：2026-11-05
- 对应步骤：`00d-未完成项实施步骤` S14
- 台账项：Q-02（`m_typeSize` 用上位机 ABI）
- 性质：**纯技术债修正**，不改任何对外行为；单独立项提交

---

## 一、问题

`data/PrimitiveTypeTool.cpp` 原来这样建类型表：

```cpp
#define PTDef(name) PTInfo(#name, sizeof(name))
```

`sizeof` 取的是**上位机** ABI。本机是 Windows x64（**LLP64**：`long` = 4、`long double` = 8），
目标是 AArch64 Linux（**LP64**：`long` = 8、`long double` = 16）。

| 类型 | 上位机 sizeof | 目标实际 | 偏差 |
|---|---|---|---|
| `long` / `unsigned long` / `long int` / `signed long` / `long unsigned int` | 4 | **8** | 少 4 字节 |
| `long double` | 8 | **16** | 少 8 字节 |
| `char/short/int/long long/float/double` | 1/2/4/8/4/8 | 同 | 一致 |

后果：`ElfVarProtocolInfo.m_typeSize` 对 `long` 类变量报 4，任何按该宽度推进的
槽位计算都会**静默错位**，后续变量全部取错值（不报错，只是数据不对——最坏的一种 bug）。

**实测依据**：`readelf -h configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf` → `Class: ELF64`、`Machine: AArch64`。

---

## 二、改法

### 2.1 抽出唯一真相层 `data/ElfAbiProbe.{h,cpp}`（纯 C++）

| 接口 | 作用 |
|---|---|
| `elfProbeBuffer(data, len)` / `elfProbeFile(path)` | 读 ELF 头前 20 B：`e_ident[4]`(EI_CLASS)、`e_ident[5]`(EI_DATA)、`e_machine`，判定 LP64 / ILP32 |
| `elfAbiTypeSize(elfTypeInt, model)` | 目标 ABI 下 0~24 各原始类型的字节数（**唯一宽度表**） |
| `elfTargetIntModel()` / `elfSetTargetIntModel()` | 进程级当前模型（默认 LP64），非法值忽略 |
| `elfIntModelName(model)` | 日志用中文名 |

判定规则：
- `EI_CLASS == 2`（ELF64）→ **LP64**（x86-64 / AArch64 / RISC-V64 的 Linux ABI 都是 long=8）
- `EI_CLASS == 1`（ELF32）→ **ILP32**
- 不是 ELF / 长度不足 20 / EI_CLASS 或 EI_DATA 非法 → `ok=false`，调用方沿用当前模型

> 不引 `<elf.h>`：MinGW 与 MSVC 都没有完整实现，直接按偏移读。

### 2.2 `PrimitiveTypeTool` 改为按模型取宽度

- `initPTNameInfoMap()` 不再用 `PTDef` 宏，改成 25 个名字的常量表 + 下标即 `m_intValue`，
  宽度取 `elfAbiTypeSize(i, elfTargetIntModel())`
- 新增 `setTargetIntModel / targetIntModel / probeTargetIntModelFromElf`（转发到 `ElfAbiProbe`）
- 模型切换时清空 `g_ptNameInfoMap`，下次查询按新模型重建

### 2.3 `DcVarMapper::dcTargetTypeSize` 改为委托

原来它自维护一张 LP64 表（与 `PrimitiveTypeTool` 是**两套**真相）。现在统一委托
`elfAbiTypeSize(elfTypeInt, elfTargetIntModel())`。

**唯一的语义差异要特判**：`PrimitiveTypeTool` 里 `"void"` 沿用历史占位宽度 4
（只填 `m_typeSize`，无取值含义）；而 `dcTargetTypeSize` 用 **0** 表示「不可映射」。
所以 `dcTargetTypeSize` 对 `elfTypeInt == 24` 单独返回 0，不跟共享表的 4 走。

> 这个差异是复跑 U22 回归测试时发现的（`V1-10 void=0` 失败），不是设计出来的。

### 2.4 探测接入点

`ElfDataManager::addElfVarProtocolInfoMap(cpuName, elfFilePath)` 开头调用
`probeTargetIntModelFromElf(elfFilePath)` —— 这里有现成的 ELF 绝对路径。
探测失败只 `Log::warn` 并沿用当前模型（默认 LP64，与实际目标一致），不阻断。

---

## 三、改动清单

| 文件 | 改动 |
|---|---|
| **`data/ElfAbiProbe.h/.cpp`** | **新增**（纯 C++）：ELF 头探测 + 目标 ABI 宽度表 + 模型状态 |
| `data/PrimitiveTypeTool.h/.cpp` | 去掉 `sizeof` 宏；按模型取宽度；新增 3 个模型接口 |
| `data/debugconfig/DcVarMapper.cpp` | `dcTargetTypeSize` 委托共享表（void 特判 0） |
| `Elf/ElfData/ElfDataManager.cpp` | `addElfVarProtocolInfoMap` 开头探测 ABI |
| `SITTool.vcxproj` + `.filters` | 登记 `ElfAbiProbe.h/.cpp`（无 Q_OBJECT → 只 ClInclude/ClCompile） |

---

## 四、验收

| 项 | 判据 | 结果 |
|---|---|---|
| `test_elfabi.cpp` | 全过 | ✅ **47/47** |
| 真实 ELF 实测 | 读出 `class=2, machine=183` → LP64 | ✅ |
| DcVarMapper 回归（`u22_var_mapper_test`） | 37/37 不退化 | ✅ **37/37** |
| `g++ -fsyntax-only` | 4 个 .cpp 全过 | ✅ |
| 工程文件 | XML 合法 / 无同筛选器重复 / 无未定义筛选器 | ✅ |
| 编码 | BOM + CRLF + UTF-8 | ✅ 7/7 |

### 单测覆盖（13 组）

| 测试 | 内容 |
|---|---|
| T1–T4 | ELF64+AArch64→LP64；ELF64+x86-64→LP64；ELF32+ARM→ILP32；ELF32+i386→ILP32 |
| T5 | 大端机器号字节序正确 |
| T6 | 非 ELF / 太短 / 空 / 非法 EI_CLASS / 非法 EI_DATA 全部被拒 |
| T7 | **LP64 宽度：`long`=8、`long double`=16**（原实现给 4/8） |
| T8 | ILP32 宽度：`long`=4、`long double`=8、`long long`=8 |
| T9 | 越界 typeInt → 0 |
| T10 | 模型状态默认 LP64；非法值被忽略 |
| T11 | 模型名非空 |
| **T12** | **真实 ELF `CPU1_CL.elf` → class=2 machine=183 LP64** |
| T13 | 不存在的文件 / nullptr → ok=false |

---

## 五、已知限制

| # | 项 | 说明 |
|---|---|---|
| 1 | 只区分 LP64 / ILP32 两种 | 未覆盖 LLP64 目标（Windows 不产生 ELF）；x32 ABI（ILP32 on x86-64）也不在列，本项目无此目标 |
| 2 | `long double` 的 16 是「存储宽度」 | AArch64 上 `long double` 是 IEEE 128-bit，占 2 个 8 字节对齐单元；本工具按 16 算宽度，但**不支持解析**它的值（`DcVarMapper` 本来就拒绝） |
| 3 | 探测点只接了 `addElfVarProtocolInfoMap` | `getElfVarProtocolInfoMap` 没有直接路径参数，未探测；若将来接 32 位目标，需在那里也补一次（默认 LP64 时无影响） |
| 4 | 模型是进程级全局状态 | 同一进程内混用 32/64 位 ELF 会互相覆盖。本项目所有 CPU 用同一目标，无此场景；真要支持需把模型下放到每次解析的上下文 |
| 5 | `m_typeSize` 的实际消费面很窄 | 全仓只有 `DcVarMapper` 拿它做「不一致提示」；本步是**修正数据源**，不是修一个当前正在错的显示 |

---

## 六、S14 验收条目对照

| 00d 要求 | 状态 |
|---|---|
| 按 ELF 的 class/ABI 取宽度，不再 `sizeof(name)` | ✅ `ElfAbiProbe` + `PTInfo` 重建 |
| 影响同步调试/绘图/固化三处回传解析 | ✅ 三处 `m_typeSize = ptInfo.m_size` 自动变正确（同一数据源） |
| `long` / `long double` 变量回传值正确 | 🟡 宽度已正确；**值解析**仍受「单槽 4 字节」限制（8/16 字节类型本就不可单槽承载，属既有设计约束） |
| 单独立项提交 | ✅ 本步只改类型宽度，不混其他功能 |

---

## 工程卡

```
📦 U31 · S14 目标 ABI 类型宽度
- 本次已交付：ElfAbiProbe（ELF 头探测 + 唯一宽度表）+ PrimitiveTypeTool 按模型取宽 + DcVarMapper 统一委托
- 单测 47/47（含真实 ELF 实测）；U22 回归 37/37；g++ 4 个 .cpp 全过；编码 7/7
- 坑：void 在两层语义不同（PTInfo 占位 4 vs dcTargetTypeSize 不可映射 0），已特判并写进注释
- 下次/待办：
    ① VS2015 编译
    ② 用含 long 变量的 ELF 走查：变量表里 long 的宽度应为 8（原 4）
- 注：本步不改对外行为，可与 S15 一起提交
```
