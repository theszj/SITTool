# MVP 整体走查 · 问题清单与整改意见

- 日期：2026-11-12
- 依据：2026-11-12 走查结果（步骤 5~14）+ 目标机日志 + `ts11_probe` / `ts06_probe` 输出 + 代码核对
- 范围：只针对本次走查暴露的问题；协议/动作的离线结论不变（各步 62/47/41/28/35 仍有效）

---

## 〇、结论摘要

| 类别 | 数量 | 说明 |
|---|---:|---|
| **P1 缺陷** | 2 | ① 目标机状态帧 `state` 被 bind 成功覆盖成 READY（真 bug，1 行）；② 上位机不支持 f64/array 多槽变量（曲线不画、值列为空） |
| **P2 清单/工具错误** | 4 | 断点期望按 5/8 写错、步骤 10"重启=复位"写错、探针把 `0x44AA` 当坏帧、步骤 14 改 PP4 无效 |
| **P3 体验/待确认** | 3 | 阶跃与写回窗口太靠前（已改）、缺命令工具（已补）、`flags.bit7` 与 seq 的奇偶需对齐核对 |

**目标机侧只有 1 个真 bug（P1-1）**；走查中"5/6 无数据"是上位机既定限制，"步骤 10 重启仍在运行"是正确行为（清单写错了），"步骤 8 的 10 个坏帧"是我方探针的误判。

---

## 一、问题总表

| ID | 级别 | 归属 | 现象 | 根因位置 | 整改 |
|---|---|---|---|---|---|
| **P1-1** | P1 | **目标机** | 状态帧 `state=READY` 却带 `flags=0x41`（GO_ACTIVE）；SAFE_MODE 时也可能被报成 READY | `TsInstance.cpp:427-431` bind 成功后直接写 `m_snap.state = SIT_DBG_STATE_READY`，覆盖了 `doPowerOn` 算好的状态 | **已修并关闭（2026-11-12）**：改成 `refreshStateLocked()`；`ts12_test` 35/35 + TS08/09/10/11 全通过 + R1/R2 实跑通过 |
| **P1-2** | P1 | **上位机** | `g_integral`(f64)、`g_surface`(array) 曲线不画、动态分析"值"列空白 | `VariablePlotUI.cpp:612-620` 只读 1 槽；`DebugConfigCodec.cpp:582-586` 对 f64/array 返回 false（"本期不画"） | **f64 已修（U43）**：按 `width` 读多槽、大端拼 8 字节，表格 f64 用 `'g',15`。**数组已定规则（U44，2026-11-12）**：只允许单个元素，整块在「选变量/校验器/目标机」三层被拒；走查配置已拆成 `g_surface[0]/[1]`（槽序不变）。待用户编译后按 R6 确认 |
| **P2-1** | P2 | 清单/配置 | 状态帧 `bp=4/8`，清单却按 `5/8` 判 | `DcPointDerive.cpp:93-109` 只输出**被引用**的点；PP4 无引用被丢弃 | 清单已改 4/8；要 PP4 生效就给它挂一条采样 |
| **P2-2** | P2 | 清单 | 步骤 10"重启"被当成 0x04，实际重启后仍运行 | 清单原文错误；`Go mode=auto, autoGoCycle=0` 上电即放行 | 清单已改：用 `ts_ctrl_probe.py` 发 0x02/0x03/0x04 |
| **P2-3** | P2 | 工具 | 探针报 10 个 `bad_head(0x44AA)` 坏帧 | `ts11_probe.py` 只认 0xFFFF，把同端口的命令应答当坏帧 | 已修：单独统计"应答帧（已忽略）" |
| **P2-4** | P2 | 清单 | 步骤 14 改 PP4 地址不会降级 | 同 P2-1：PP4 不在配置里 | 清单已改为改 PP3（`0x00001030`） |
| **P3-1** | P3 | 配置 | 阶跃/写回太靠前，看不出前几拍 | 波形 5~15、写回 10~20（10 ms/拍 → 50/100 ms） | 已改波形 60~160、写回 80~140，三份配置与上位机副本已同步 |
| **P3-2** | P3 | 工具 | 步骤 10/13 无法用界面测（按钮走离散量） | 缺发命令工具 | 已补 `tools/ts_ctrl_probe.py`（含 `--selftest`） |
| **P3-3** | P3 | 待确认 | 探针 `flags.bit7=1`，而当时状态帧 seq=1794466860（偶数） | 可能不是同一时刻：`0x80` 来自 `1794467837`（奇数，步骤 12 下发后重启） | 用一条命令对齐核对，见 §四 |

---

## 二、P1 详述

### P1-1 状态帧 `state` 被覆盖成 READY（目标机，必修）

**证据**（本次走查 `ts06_probe --phase status`）：

```
state=READY  flags=0x41  go=1  bp=4/8  unreg=0x0000  boot=4  seq=1794466860  cycle=49444
```

`flags=0x41` 含 `GO_ACTIVE`，按 `statusState()` 规则此时必须是 `RUN(2)`；`READY(1)` 说明状态被别的代码改写过。卡片显示"运行中"（卡片不看 `state`），所以只有状态帧露馅。

**根因**（`TsInstance.cpp`）：

```cpp
// onThreadStarted()：doPowerOn() 之后才建 socket
{
    QMutexLocker lock(&m_mutex);
    m_snap.netOk = true;
    m_snap.state = SIT_DBG_STATE_READY;   // ← 430 行：把 RUN / SAFE_MODE 一律打回 READY
}
```

**影响**：
- 正常运行时状态帧永远报 READY（上位机状态条文字错）；
- SAFE_MODE 时同样被改成 READY，但 `flags.bit2` 仍是 1 → 上位机看到 `state=1 + SAFE_MODE` 的矛盾组合；
- 状态帧是 `0x14` 的唯一数据源，所以"重启后已生效"等判断虽然靠 `configSeq` 不受影响，但状态文字全错。

**整改**：把那一行换成 `refreshStateLocked();`（该函数读 `rtLoaded/unregMask/goActive/cfgReady` 推导 state+flags，并置 dirty）。

**复测**：重启后 `ts_ctrl_probe.py --cmd status` 应得到 `state=RUN flags=0x41`；清 NVM 后应为 `state=SAFE_MODE flags=0x04`。

> **状态：已修并关闭（2026-11-12）**。`TsInstance.cpp` 430 行改为 `refreshStateLocked()`，并在原地留了"为何不能写死 READY"的注释；回归见 `TS12-状态帧与状态机.md` §2.5（`ts12_test` 35/35、TS08 62/62、TS09 47/47、TS10 41/41、TS11 28/28、语法/moc/编码全过），R1/R2 已由用户实跑通过。

**同类自查**：`onThreadStopped()` 里也直接写 `m_snap.state = BOOT`（停线程时用，合理）；`onThreadStarted()` 的 bind 失败分支直接写 `FAULT`（也合理，但一旦后续有命令进来会被 refresh 覆盖，属 P3，见 §四）。

### P1-2 f64 / 数组不显示（上位机，需排期）

**证据**：动态分析表里 `g_integral`、`g_surface` 的"值"列为空，曲线也不画；其余 5 个变量正常。

**根因**（两处，同一条链）：

```cpp
// VariablePlotUI.cpp:612-620
quint32 raw = 0;
if (!binding.source->readSlot(cpuId, vs.slot, raw)) return false;   // 只读 1 个槽
return DebugConfigCodec::slotValueToDouble(raw, vs.type, value);    // f64/array 返回 false

// DebugConfigCodec.cpp:582-586
default:
    /* f64 / array / struct：占多槽，取单槽会得到半截值，宁可不画 */
    out = 0.0;  return false;
```

动态分析表也走同一个 `snapshotValue()`（`SynchroDebugManagerUI.cpp:2206-2214`，注释自己写着"类型不支持（f64/数组/结构体占多槽）"），所以两处一起空。

**整改（两条路线，建议都做）**：

| 路线 | 做法 | 代价 | 适用 |
|---|---|---|---|
| A. 上位机补多槽解码 | `readVarValue` 按 `vs.width` 读 `ceil(width/4)` 槽 → 按大端拼成字节数组 → 新增 `slotValuesToDouble(bytes, len, type, out)`；f64 用 `memcpy` 拼 double；i16/u16 数组按元素返回第 0 个或整体给"数组视图" | 小（1 个函数 + 1 处调用），风险低 | 必须做，否则 f64 永远没法看 |
| B. 数组走切片 | 采集配置里用已有的"数组切片"（`dcSplitArrayIntoChunks`）把 `g_surface[4]` 拆成 4 条 i16 标量采样，各占 1 槽 | 配置改一下即可，零代码 | 只想看 surface 时最快的办法 |

> 注意：**不要**为了"能画"把 f64 拆成两个 u32 —— 协议允许，但上位机拼不回，反而更难查。

**复测**：改完后 `g_integral` 应显示 ≈1.0 的单条曲线；`g_surface` 若走 A，需要定义"数组怎么画"（建议先支持"取第 0 元素 + 其余元素在 tooltip 里列出"）。

> **执行结果（2026-11-12，U43）**：路线 A 的 **f64 部分已落地** —— `VariablePlotUI::snapshotValue()` 按 `width` 读 `ceil(width/4)` 槽，`DebugConfigCodec::multiSlotValueToDouble()` 按大端把两槽拼成 8 字节 `memcpy` 成 double；动态分析表 f64 改用 `'g',15`，否则 `1.0` 会被显示成 `1`。离线用例 18/18。
>
> **array 部分（2026-11-12 后续，U44）**：已定为**正式规则**——数组只支持单个元素，整块 `ARRAY/STRUCT` 在「选变量」「校验器」「目标机采集装配」三层被拒；要看全部元素由用户逐个添加。走查配置里的 `g_surface` 已拆成 `g_surface[0]`/`g_surface[1]` 两条 i16，槽序与 9 槽 / 44 B 帧长不变。依据见 `docs/上位机实施记录/U44-数组只支持单元素.md`（含 `SampleItem` 无元素类型的证据链）。

---

## 三、P2 详述（清单/工具，均已改）

### P2-1 `bp=4/8` 不是缺陷

`DcPointDerive.cpp:93-109` 只把**被采样/写回/注入引用**的程序点写进 `points[]`；PP4（`dutyMask=0`、无任何引用）被丢弃，所以配置里只有 4 个点，目标机登记 4/8、`unregMask=0` 完全一致。

**建议**：清单已改判 4/8。若确实要观测 PP4，给它挂一条采样（如 `g_status_word`），否则它在配置里没有意义。

### P2-2 步骤 10：重启 ≠ 复位

`Go mode=auto` + `autoGoCycle=0` → 上电即放行。重启后「运行中 + 继续发数据帧」是**正确行为**，不是没停住。旧清单写"重启等价 0x04"是错的，已删，改为用 `ts_ctrl_probe.py` 发 0x02/0x03/0x04/0x01。

### P2-3 探针误判 `0x44AA`

走查输出：

```
帧数 1000，坏帧 10
  坏帧原因 bad_head(0x44AA) × 10
```

这 10 帧是上位机 1 Hz 查询 `0x14` 的**命令应答**，与回传帧共用同一组播端口。已修 `ts11_probe.py`：先判 `0x44AA` 单独计数，再解回传帧。

### P2-4 步骤 14 改 PP4 无效

同 P2-1。已改为改 PP3（`0x00001030` → `0x00001034`），期望 `bp=3/8`、`unregMask=0x0008`、`state=3`、`flags=0x43`。

---

## 四、待确认项

### P3-3 `flags.bit7` 与 `configSeq` 的奇偶对齐

- 探针：1000 帧全部 `flags=0x80`（bit7=1）
- 走查时 `ts06` 看到 `seq=1794466860`（偶数 → 期望 bit7=0）

两者矛盾，但**很可能是取样时刻不同**：`0x80` 对应 `seq=1794467837`（步骤 12 下发的新 seq，奇数），若探针在那次重启之后跑就完全正确。代码本身是 `m_activeSeq & 1`，逻辑无分支。

**核对办法**（一次两条，同一时刻）：

```
python ts_ctrl_probe.py --cmd status
python ts11_probe.py --port 20001 --seconds 3 --dump
```

把 `status` 的 `seq` 末位与 `dump` 的 `flags` bit7 对一下：一致 → 无问题；不一致 → 我再查 `initTx()` 的装配时序。

### P3-4 `FAULT` 不锁存

bind/join 失败时置 `FAULT`，但只要来一条命令触发 `refreshStateLocked`，就会被重算成 READY/SAFE_MODE。本轮走查没触发，登记待办（TS16 一起做）。

---

## 五、已判"不是问题"的现象

| 现象 | 结论 |
|---|---|
| `g_counter` / `g_sine` 曲线正确 | ✅ 通过（counter 线性、sine 周期 200 拍） |
| `g_pitch_cmd` 阶跃、`g_pitch_rate` 爬升"看着对但太快" | ✅ 数据正确，只是窗口太靠前；已挪到 60/80 拍 |
| 步骤 8 的 10 个"坏帧" | ✅ 探针误判应答帧，已修 |
| 步骤 9 的 `bp=4/8` | ✅ 与上位机派生规则一致（P2-1） |
| 步骤 10 重启后仍运行 + 继续发数据 | ✅ auto 模式上电即放行，正确 |
| 步骤 11 SAFE_MODE 表现正确 | ✅ 通过 |
| 步骤 12 上位机"一直在接收数据" | ✅ 正常：`TxFrameReceiver` 遇 seq 不匹配会**停止回填**但继续计数；真正判"仍是旧配置"靠状态帧 `configSeq`，主机日志应有一行 `[状态] 重启后仍是旧配置（设备 seq=…，本次下发 seq=…）`，可在控制台搜"仍是旧配置"确认 |

---

## 六、整改批次建议

| 批次 | 内容 | 修改面 | 预计 |
|---|---|---|---|
| **A（已做）** | P1-1 一行修复 + 回归（`ts12` 35/35、TS08~TS11 回归） | `TsInstance.cpp` 1 处 | 2026-11-12 完成，R1/R2 实跑通过 |
| **B（已做）** | P1-2：f64 多槽解码（U43）+ **数组只支持单元素**规则两端落地、配置拆分（U44） | `DebugConfigCodec`、`VariablePlotUI`、`SynchroDebugManagerUI`、`DebugConfigValidator`、`DcVarPickerDialog`、`DebugConfigUI`、`TsSampling` | 2026-11-12 完成，待用户编译后按 R6 确认 |
| **C（已做）** | P2-1~P2-4 清单与探针修正；P3-1 配置时序；P3-2 命令探针 | 文档/配置/工具 | 已完成 |
| **D（TS16）** | P3-3 核对、P3-4 `FAULT` 锁存、`--miss-pp` 漏点注入（替代改 XML 的降级验证） | 目标机 | 随 TS16 |

---

## 七、复测清单（改完后按此回归）

| # | 动作 | 期望 |
|---|---|---|
| R1 | `ts_ctrl_probe.py --cmd status`（正常运行） | `state=RUN flags=0x41 go=1 bp=4/8` |
| R2 | 清 `nvm/cpu0` 后重启，再 `status` | `state=SAFE_MODE flags=0x04`，数据帧 0 |
| R3 | 重新下发 + 重启，看曲线 | cmd 第 60 拍跳 100；gain 第 80~140 拍 2000、141 拍回 1000 |
| R4 | `ts11_probe.py --port 20001 --seconds 5 --dump` | 坏帧 0、应答帧计数 >0、bit7 与 status 的 seq 末位一致 |
| R5 | `ts_ctrl_probe.py --cmd stop` → `status` | `OK`；`cycle` 停住；再 `run` 恢复 |
| R6 | 上位机补 f64 后 | `g_integral` 出现单条曲线，值列非空 |

> **执行情况（2026-11-12）**：R1、R2 已由用户实跑通过（`state=RUN`/`0x41`、`state=SAFE_MODE`/`0x04`）；R3~R5 的等价检查已在首轮走查中做过（结论见 §五）；R6 的代码已就绪（U43 f64 多槽解码 + U44 数组单元素规则），待用户编译后确认：`g_integral` 一条曲线，`g_surface[0]`/`g_surface[1]` 各一条曲线。
