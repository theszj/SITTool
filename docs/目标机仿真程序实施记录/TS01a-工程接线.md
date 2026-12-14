# TS01a 工程接线 · 执行记录

- 日期：2026-11-11 10:50
- 对应：`00-目标机仿真程序实施步骤.md` TS01（拆为 TS01a / TS01b）
- 性质：**只做工程接线，不改界面、不改业务逻辑**
- 结论：`shared/proto` 已接入四配置；`crc16.c` 已登记编译；`winmm.lib` 已加；`main.cpp` 已调 `timeBeginPeriod(1)`；新增 `TargetSim/TsTypes.h`。XML 合法、条目唯一、g++ 自检通过。**MSVC 编译待用户执行一次。**

---

## 一、本步为什么单独拆出来

TS01 原计划一次动 `.ui`、`.h/.cpp`、`main.cpp`、`.vcxproj`。本机**不能代跑 MSVC**，一次改太多会让编译错误混在一起。拆成：

| 子步 | 内容 | 风险 |
|---|---|---|
| **TS01a（本步）** | 只动工程文件 + `main.cpp` + 新增纯头文件；**零界面改动** | 低；行为只多一个计时精度设置 |
| TS01b（下一步） | 重写主窗口 `.ui/.cpp`，停建旧 8+8 线程 | 中；需要用户编译确认 |

---

## 二、改动清单

| 文件 | 改动 | 说明 |
|---|---|---|
| `UMSim_Convert.vcxproj` | 4 个配置的 `AdditionalIncludeDirectories` 追加 `..\shared\proto` | Debug/Release × Win32/x64 各一次 |
| 同上 | 4 个配置的 `AdditionalDependencies` 追加 `winmm.lib` | `timeBeginPeriod` 需要 |
| 同上 | 新增 `<ClCompile Include="..\shared\proto\crc16.c" />` | 与上位机共用同一份 CRC 实现 |
| 同上 | 新增 `<ClInclude Include="TargetSim\TsTypes.h" />` | 仅登记，供 VS 显示 |
| `UMSim_Convert.vcxproj.filters` | 新增 `Header Files\TargetSim`、`Source Files\TargetSim` 两个筛选器 | GUID 见文件 |
| 同上 | `crc16.c` → `Source Files\TargetSim`；`TsTypes.h` → `Header Files\TargetSim` | 筛选器已定义 |
| `main.cpp` | 顶部加 `NOMINMAX` + `<windows.h>` + `<mmsystem.h>`；`main()` 首尾加 `timeBeginPeriod(1)` / `timeEndPeriod(1)` | **保持 GBK 无 BOM + CRLF**，中文注释原样 |
| `TargetSim/TsTypes.h` | 新增：大端读写 helper、`ParseResult`/`Result` 枚举与文本 | **UTF-8 with BOM + CRLF**；不含 Qt、不含 `proto_def.h` |

### 2.1 为什么 `TsTypes.h` 不 include `proto_def.h`

本工程是「逐文件写 moc 命令行」，196 条 moc 命令里**没有** `-I..\shared\proto`（见 `UMSim_Convert.vcxproj:405` 等）。如果 `TsTypes.h` include 了 `proto_def.h`，将来被带 `Q_OBJECT` 的 `TsInstance.h` 包含时，moc 会找不到头文件。所以：

- `TsTypes.h`：只依赖 `<stdint.h>/<stddef.h>`，放通用大端读写与结果码；
- **协议常量只在 `.cpp` 里引用**（TS02 起）；
- 与 04 号文 D3 的硬约束一致，不改任何 moc 命令行。

---

## 三、验证结果

### 3.1 工程文件

| 检查 | 命令/方法 | 结果 |
|---|---|---|
| XML 合法性 | `xml.etree` 解析 vcxproj 与 filters | ✅ 两个文件均 `XML OK` |
| include 追加次数 | `grep -c '..\shared\proto;%(AdditionalIncludeDirectories)'` | ✅ 4/4 |
| 库追加次数 | `grep -c 'winmm.lib;%(AdditionalDependencies)'` | ✅ 4/4 |
| `crc16.c` 登记 | `grep` vcxproj + filters | ✅ 各 1 条 |
| `TsTypes.h` 登记 | `grep` vcxproj + filters | ✅ 各 1 条 |
| 重复条目 | `ClCompile`/`ClInclude` 去重 | ✅ 0 条重复 |
| 筛选器定义 | `Header Files\TargetSim` / `Source Files\TargetSim` | ✅ 各 1 条 |

四个配置的实际值：

```
QtXml;..\shared\proto;%(AdditionalIncludeDirectories)     ×4
Qt5Xmld.lib;winmm.lib;%(AdditionalDependencies)           ×2（Debug）
Qt5Xml.lib;winmm.lib;%(AdditionalDependencies)            ×2（Release）
```

### 3.2 `TsTypes.h` 独立自检（g++，不依赖 Qt/MSVC）

测试程序 `.workbuddy/tmp/ts01a_test.cpp`：BE16/32/64 读写、BE32 从 BE64 取高位、CRC16 参考向量、`parseResultText` 非空。

```bash
gcc -std=c99 -Wall -Wextra -c shared/proto/crc16.c -o crc16.o
g++ -std=c++11 -Wall -Wextra -pedantic \
    -I UMSim_Convert -I shared \
    ts01a_test.cpp crc16.o -o ts01a_test.exe
```

输出：

```
TS01a selftest: OK (crc=0x29B1)
```

- `-Wall -Wextra -pedantic` 零告警；
- CRC16 参考向量 `"123456789"` → `0x29B1` 正确；
- 大端读写与线上口径一致。

### 3.3 编码与换行

| 文件 | 编码 | 换行 | 结果 |
|---|---|---|---|
| `main.cpp` | GBK 无 BOM | CRLF（67 行） | ✅ 与改前一致，中文注释未破坏 |
| `TargetSim/TsTypes.h` | **UTF-8 with BOM** | CRLF（153 行） | ✅ 符合工程红线 |
| `UMSim_Convert.vcxproj/.filters` | UTF-8 with BOM | 原样 | ✅ 未被转码 |

> `main.cpp` 是 **GBK**（不是 UTF-8），直接用按 UTF-8 工作的编辑器改会毁掉中文注释。本步用 Python 以 GBK 解码/编码做替换，改后重新解码验证通过。

---

## 四、判据对照

| TS01a 判据 | 结果 |
|---|---|
| 四个配置都加 `..\shared\proto` | ✅ 4/4 |
| `crc16.c` 进入编译 | ✅ ClCompile + filters |
| `winmm.lib` 进入链接 | ✅ 4/4 |
| `main.cpp` 调 `timeBeginPeriod(1)` | ✅ 第 24 行；`timeEndPeriod(1)` 第 65 行 |
| 程序行为零变化 | ✅ 除计时精度外无逻辑改动；界面与线程未动 |
| 编译通过 | ⏳ **待用户 VS2015 执行**（本机不能代跑 MSVC） |

---

## 五、审查结论

| 审查项 | 结论 |
|---|---|
| 是否改动 UI/业务 | ❌ 未改；`UMSim_Convert.ui/.cpp/.h` 原样 |
| 是否改动 moc 命令行 | ❌ 未改；符合 04 D3 |
| 是否引入重复条目 | ✅ 0 条 |
| 是否破坏中文编码 | ✅ `main.cpp` GBK 原样；`TsTypes.h` BOM+CRLF |
| 是否可独立回滚 | ✅ 只动 4 个文件，回滚 `UMSim_Convert_old` 对应文件即可 |

**审查通过。** 但**必须等用户用 VS2015 编译一次**（Debug|x64）确认 `timeBeginPeriod` 与 `crc16.c` 链接无误，再进 TS01b。

---

## 六、编译时请重点看两处

| 位置 | 期望 | 若报错 |
|---|---|---|
| `main.cpp` | `timeBeginPeriod`/`timeEndPeriod` 已声明 | 检查 `<mmsystem.h>` 与 `winmm.lib` 是否都生效 |
| `crc16.c` | 作为 C 编译，无 `C2059`/链接重复 | 确认没有被当成 C++（本工程无 `/TP`，按扩展名走 C） |

> 附带事实：本工程 `Debug|Win32`/`Debug|x64` 的 `<SubSystem>` 是 **Console**，`Release` 才是 Windows。所以 Debug 版可以直接看到 `printf` 输出，TS02 的 `--selftest` 调试会更方便。

---

## 七、下一步

**TS01b 主窗口壳**：重写 `UMSim_Convert.ui`（左侧 6 卡容器 + 右侧日志/变量/报文/故障 Tab + 顶部工具条）、`UMSim_Convert.cpp` 停建旧 8+8 线程并改 `initTargetSim()` 空实现。等你确认本步编译通过后再开始。
