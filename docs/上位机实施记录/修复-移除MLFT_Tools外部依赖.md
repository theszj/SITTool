# 构建修复：移除 MLFT_Tools 外部项目依赖

- 日期：2026-10-23
- 问题：`SITTool.vcxproj` 引用 `E:\Project\common\MLFT_Tools\` 下的 `UDPOperWorker.h/.cpp` 与 `UDPSettingInfo.h/.cpp`，该目录属于另一项目（MLFT_Tools），且实际不存在 → moc 报 `No such file`
- 修复：在 SITTool 项目内创建替代文件，彻底切断外部引用

---

## 一、问题根因

| 引用路径 | 影响 |
|---|---|
| `ClCompile`: `..\..\..\common\MLFT_Tools\Communication\UDPOperWorker.cpp` | 编译找不到文件 |
| `ClCompile`: `..\..\..\common\MLFT_Tools\UDPSettingInfo.cpp` | 同上 |
| `CustomBuild`(moc): `..\..\..\common\MLFT_Tools\Communication\UDPOperWorker.h` | **moc 报错（本次构建错误的直接原因）** |
| `ClInclude`: `..\..\..\common\MLFT_Tools\UDPSettingInfo.h` | 头文件找不到 |
| `AdditionalIncludeDirectories`: `.\..\..\..\common\MLFT_Tools` | include 搜索路径指向外部 |
| moc 命令行 `-I` 参数：`"-I.\..\..\..\common\MLFT_Tools"` | 同上（49 处） |

---

## 二、修复内容

### 2.1 新建项目内替代文件

| 新文件 | 替代原文件 | 内容 |
|---|---|---|
| `SITTool/data/UDPSettingInfo.h` | `common/MLFT_Tools/UDPSettingInfo.h` | UDP 配置数据类（PTP/Multicast 参数） |
| `SITTool/Communication/UDPOperWorker.h` | `common/MLFT_Tools/Communication/UDPOperWorker.h` | UDP 通信工作线程（Q_OBJECT，slotStartDeal/slotStopDeal） |
| `SITTool/Communication/UDPOperWorker.cpp` | `common/MLFT_Tools/Communication/UDPOperWorker.cpp` | 实现 |

### 2.2 vcxproj / filters 清理

| 操作 | 数量 |
|---|---|
| 移除 `AdditionalIncludeDirectories` 中的 MLFT_Tools 路径 | 1 处 |
| 替换 `ClCompile` 引用为本地路径 | 2 处 |
| 替换 `ClInclude` 引用为本地路径 | 1 处 |
| 替换 `CustomBuild`(moc) 引用为本地路径 | 1 处 |
| 清除 moc 命令行 `-I` 参数中的 MLFT_Tools | 49 处 |
| 清除 filters 中的 MLFT_Tools 引用 | 8 处 |
| **总计清理** | **62 处** |

---

## 三、验证

| 检查项 | 结果 |
|---|---|
| vcxproj 中 `MLFT_Tools` 出现次数 | **0** |
| filters 中 `MLFT_Tools` 出现次数 | **0** |
| vcxproj XML 有效性 | ✅ |
| filters XML 有效性 | ✅ |
| 本地文件存在性 | ✅ 3/3 |

---

## 四、接口兼容性

替代文件保持与原接口一致：

**UDPSettingInfo**：`m_udpType` / `m_ptpRemoteIp` / `m_ptpRemotePort` / `m_ptpLocalPort` / `m_multicastIp` / `m_multicastPort`

**UDPOperWorker**：构造 `(softwareType, targetSoftware, parent)` / `slotStartDeal()` / `slotStopDeal()` / `signalDataReceived`

**枚举**：`MonitoringSoftware=0` / `SoftWare=1`（本地化到 UDPOperWorker.h）
