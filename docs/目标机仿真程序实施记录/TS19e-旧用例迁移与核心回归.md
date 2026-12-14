# TS19e 执行记录（第一部分）：16 组迁移用例 + 核心回归

> 依据：`TS19e-前置-旧用例与核心等价映射.md` §四（16 组待补）；`00 §1.1` 的 19e 行
> 日期：2026-12-01　执行人：助手（gcc 自检；MSVC/实机由用户执行）
> 结论：**16 组全部落地**。核心单测 **337 → 418/418**（+81 条断言），差分 **19059/19059** 不变，旧用例 369 不受影响。过程中发现两处**语义差异**（一处已用用例钉住、一处要你拍板）与一处**结构性事实**（未映射路径几乎不可达），都写在 §三。

---

## 一、结论摘要

| 项 | 结果 |
|---|---|
| 新增测试函数 | **16 个**（`ts19_core_test.c` 末尾 K 段） |
| 新增断言 | **81 条**（337 → 418） |
| 新增辅助 | `fresh_ctx()`、`mem_u32/mem_u16()`、`exhaust_premap()`、`nvm_put_slot_hdr()` |
| 严格告警 | `gcc -x c -std=c99 -Wall -Wextra -pedantic`：**0** |
| 核心单测 | **418/418** |
| 差分对拍 | **19059/19059**（一行未动，说明新增用例没有改动核心行为） |
| 变异自检 | 把 `SITDBG_MISS_LIMIT` 从 8 改 20 → **409/418**（9 条报错，集中在降级三组） |
| 改动范围 | 只改 `tests/ts19_core_test.c`；核心源码、工程文件**零改动** |

---

## 二、16 组用例与对应旧组

| # | 函数 | 对应旧组 | 断言要点 |
|---:|---|---|---|
| 1 | `test_sample_unmapped` | ts08-G | 预映射表占满后采样地址未映射 → R2 保持 0、`sample_unmapped > 0` |
| 2 | `test_cross_group_rejected` | ts08-I | 槽 13 + F64（2 字）跨 14 字边界 → **整包拒**、`cfg_err_code == E_GROUP` |
| 3 | `test_r2_cleared_on_reinit` | ts08-N | 采样到 0xAABBCCDD → 二次 `early_init` → R2 归 0 |
| 4 | `test_write_window_missed` | ts09-F | 从 k=25 起跑（区间 5~10 已过）→ `WR_IDLE`、不写、内存原值 |
| 5 | `test_write_unmapped` | ts09-H | 目标未映射 → `write_unmapped > 0`、`act_write == 0`（见 §三-3） |
| 6 | `test_soft_reset_writeback` | ts09-K | 复位后拍号归 0，**R3 仍 ACTIVE**（现状，见 §三-1） |
| 7 | `test_wave_round_int` | ts10-B | step 100.5 → i16 落 101 |
| 8 | `test_wave_add_mode` | ts10-E | f32 初值 1.0 + 2.0（add）→ 位模式 `0x40400000` |
| 9 | `test_wave_reset_phase` | ts10-H | 复位后 `r4.inited` **仍为 1**（现状，同 §三-1） |
| 10 | `test_tx_flags_degraded` | ts11-C | 8 拍漏命中 → `unreg_mask=0x1F` → TxFrame flags 带 `0x02` |
| 11 | `test_tx_pkt_seq_wrap` | ts11-E | 65536 帧后 `pkt_seq` 回 0，编码帧的 seq 字段同为 0 |
| 12 | `test_tx_no_group` | ts11-F | `samples=0` → `group_cnt=0` → `tx_build_frame` 返回 0、`pkt_seq` 不动 |
| 13 | `test_status_flags_matrix` | ts12-A | `0x41 → 0x43 → 0x4B → 0x5B → 0x7B → 0x3C` 六步，无矛盾组合 |
| 14 | `test_status_state_priority` | ts12-B | RUN → DEGRADED → SAFE_MODE → READY |
| 15 | `test_degrade_after_8_missed` | ts12-C | 第 8 拍前不移除、第 8 拍移除 5 点、第 9 拍不重复计数 |
| 16 | `test_status_chain_degraded` | ts12-F | RUN → 漏点 → DEGRADED，`flags/state/unregMask` 三处同步 |

---

## 三、三个发现（一个要你拍板）

### 3.1 软复位不清 R3/R4（**待你定，P2**）

| 引擎 | 0x03 / DI FAIL_RESET 时 |
|---|---|
| 旧 `Ts*`（legacy） | `doResetInternal()` 里 `m_wb.reset()` + `m_wave.reset()`：写回状态机回 IDLE、波形相位归零 |
| 核心 | `sitdbg_cmd_soft_reset()` 只清 `cycle_counter / hit_bitmap / cycle_done / self_cycle / expected_cycle`，**不碰 `r3[]` / `r4[]`** |

后果：核心模式下复位后第一次 `pre(1)` 看到 `r3[0].state == WR_ACTIVE`（陈旧），窗口在 `k > end_cycle` 时才恢复旧 shadow；波形从复位前的相位继续，不重头开始。

两条路，你选一条：

| 选项 | 改动 | 影响 |
|---|---|---|
| **A（我倾向）** | `sitdbg_cmd_soft_reset()` 增加 3 行：`memset(ctx->r3,0,…)`、`memset(ctx->r4,0,…)`（等价于下次 `pre` 重新取 shadow / 重新 prepare） | 与 legacy 语义对齐；`0x03` 是 DEPRECATED、只在仿真/旧脚本用，判据不受影响 |
| **B** | 明确「软复位只清拍号，写回/波形状态随配置窗口自然收敛」，写进方案 | 零改动，但两个引擎的行为不一致，现场会看到"复位后波形没重头" |

用例 `test_soft_reset_writeback` / `test_wave_reset_phase` 现在钉的是**现状（不清）**；选 A 之后把这两条改成断言清空即可。

### 3.2 跨组条目：核心比旧仿真更严（已定，仅告知）

旧 `TsSampling` 对"一条采集跨两个回传组"只**计数**、**保留**条目；核心在 `cfg_parse.c` 里直接 `return SITDBG_CFG_E_GROUP`，**整包拒**（Q-20：全量校验，宁可整包拒也不带病运行）。所以映射表里 ts08-I 的判定从「N 需补」改为「**D 语义已变**」，用例按核心行为写。这条不需要你决策，只需知道旧结论不可直接搬。

### 3.3 未映射路径在核心模式下几乎不可达（结构性事实）

`early_init` 会**预映射配置涉及的全部地址**，所以正常配置下 `plat_mem_read/write` 不会失败，`sample_unmapped / write_unmapped` 不会被触发。为把这两条旧用例做成真用例，测试用「先把测试槽的 64 页表填满」让配置的预映射失败——这同时说明：**这两个计数器在生产里只有在页表预算耗尽（>64 个 4 KB 页）时才有值**。若现场看到它们增长，第一嫌疑是配置地址跨页过多，不是"变量没定义"。

---

## 四、怎么验证的

```bash
export PATH="/d/MinGW/mingw64/bin:$PATH"

# 核心单测（含新增 16 组）
gcc -x c -std=c99 -Wall -Wextra -pedantic -I shared/sitdbg/include \
    -I shared/sitdbg/platform -I shared/proto -o t.exe \
    shared/sitdbg/tests/ts19_core_test.c shared/sitdbg/src/*.c \
    shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c
./t.exe                        -> TESTS: 418/418        (0 告警)

# 差分对拍（核心未改，必须不变）
g++ -std=c++11 -Wall -Wextra -I UMSim_Convert/TargetSim -I shared/proto \
    -I shared/sitdbg/include -I shared/sitdbg/platform -o t2.exe \
    shared/sitdbg/tests/ts19_core_test.cpp shared/sitdbg/src/*.c \
    shared/sitdbg/platform/pc/plat_pc.c UMSim_Convert/TargetSim/{TsRuntime,...}.cpp \
    shared/proto/crc16.c
./t2.exe                       -> DIFF TESTS: 19059/19059

# 变异自检：把降级门限 8 改成 20，测试必须报警
（复制 src 到临时目录改 task.c）-> TESTS: 409/418   (9 条失败：降级三组)
```

| 旁证 | 结果 |
|---|---|
| 旧用例 369 | 只编 `Ts*`，不含核心文件，本次零影响（结构上） |
| 天脉侧 | `mingw32-make -C shared/sitdbg/build syntax/check-port/test-tm-port` 仍全绿（核心源码未改） |
| 编码 | `ts19_core_test.c` 仍 ASCII + 无 BOM + CRLF；无新增文件 |

---

## 五、偏离方案的地方

| # | 偏离 | 原因 |
|---:|---|---|
| 1 | 映射表把 ts08-I 从 N 改为「D 语义已变」 | 核心整包拒 ≠ 旧仿真只计数；用例只能有一条真值，按核心写 |
| 2 | 新增 4 个测试辅助（`nvm_put_slot_hdr` 等） | `nvm_put_slot()` 写的是裸 blob，会被当成 legacy 槽，`cfg_err_code` 不记录，无法断言具体拒绝原因 |
| 3 | 不用「未定义变量」构造未映射 | `early_init` 会预映射全部配置地址，只能靠页表耗尽（§三-3） |

---

## 五半、补充：entry/exit 触发校验（2026-12-09）

**问题**：`cfg_validate_all()` 原来只校验 `trigger_cycle <= SIT_DBG_TRIGGER_MAX`，没有"入口/出口点必须每拍命中"这条。而入口/出口是**首点/末点兼任**（`early_bind_entry_exit()` 取已登记点 min/max），由它们推进 `cycle_counter` 与 `cycle_done`。若把首点或末点配成稀疏触发（如 `trigger_cycle=2`）：

- 拍号**隔拍推进** → 波形相位、写回区间、`pre`/`post` 配对、超时预算**全部错位**；
- 而且**不报错**，只能从"`cyc` 涨得比实际拍数慢一半"看出来。

**改动**（`cfg_parse.c`，20 行）：在 points 校验之后新增一段——取已使能点里 pp_id 最小/最大者，要求 `trigger_cycle <= 1`（0/1 都表示每拍，Q-46），否则返回 `SITDBG_CFG_E_TRIGGER`（复用既有错误码，不新增枚举、不改 API）。

```c
if (seen != 0u && (min_trig > 1u || max_trig > 1u)) {
    return SITDBG_CFG_E_TRIGGER;
}
```

**用例**（`ts19_core_test.c` 新增 `test_entry_exit_trigger_rule`，10 条断言）：

| 场景 | 期望 |
|---|---|
| 首点（PP0）`trigger=2` | 整包拒，`cfg_err_code == E_TRIGGER` |
| 末点（PP4）`trigger=3` | 整包拒 |
| 中间点（PP1）`trigger=2` | ✅ 合法（稀疏采集的正常用法），entry/exit 仍绑定 0/4 |
| 禁用 PP4 且其 `trigger=2` | ✅ 合法，exit 改绑 PP3 —— 证明规则只看**已使能**点 |

**验证**：核心单测 **418 → 428/428**，差分 **19059/19059** 不变（说明既有配置与新规则兼容），`-Wall -Wextra -pedantic` 0 告警。

**操作影响**：改动前写入 NVM 的旧配置，若首/末点恰为稀疏触发，上电会被判 `bad_trigger` 进 SAFE_MODE（这是我们要的"失败要响"）；重新下发一次即可。上位机侧的同名校验（`insnKind`/`ResumeStrategy` 那套）不覆盖 trigger，建议后续在上位机也加一条提示——未做，记为待办。

---

## 六、下一步（19e 还剩什么）

| 序 | 事项 | 谁 | 状态 |
|---:|---|---|---|
| 1 | 软复位语义 A/B 二选一（§三-1） | **用户** | 待定 |
| 2 | 删除旧引擎专有的 26 条（ts16 B/C/D） | 助手 | 等 `--legacy-engine` 删除时一起做 |
| 3 | TS18 协议侧 4 条重跑（上位机 + 仿真器实机） | 用户 | 待做 |
| 4 | 清 NVM 后复跑 3b 的四条走查（P0 修复后） | 用户 | 待做 |
| 5 | MSVC 重编 + 六实例实跑 | 用户 | 待做 |
| 6 | 出 19e 回归报告（418 + 19059 + 369 对照 + 26 条删除说明） | 助手 | 等 1/2/3 有结论 |
