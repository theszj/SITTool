# TS19h-shared 内核代码讲解与天脉移植落点

> 适用范围：`E:\Project\VS_Project\SITTool\shared\`（`proto/` + `sitdbg/`）与它的参考宿主 `UMSim_Convert/TargetSim/`
> 编写日期：2026-12-17
> 用途：① 给内部/甲方讲清 shared 每一块代码在做什么；② 天脉上机前按本文逐项落地；③ 甲方回复询问单或未决协议项后，直接查表定位修改点。
> 口径：本文只描述 **当前代码事实**（行号以当前工作区为准），不把未确认的平台能力写成已确认。

---

## 0. 结论摘要

| 项 | 结论 |
|---|---|
| shared 是什么 | 一套**纯 C99、零 malloc、零 Qt/STL、零浮点**的目标机驻留内核：负责“配置解析/落盘 → 上电登记断点 → 每拍钩子取/写变量 → 调试任务组帧回传 → 命令应答”。 |
| 目录构成 | `shared/proto/`：协议常量唯一真相源 + CRC16；`shared/sitdbg/`：8 个内核头 + 14 个核心 `.c` + 2 套平台适配层（PC / 天脉）+ 自测 + 构建脚本。 |
| 已实施到哪 | PC/仿真侧：核心已全部实现并作为默认引擎运行（`UMSim_Convert` 通过 `plat_pc_bind` 桥接）；天脉侧：**31 个 `plat_*` 已实现、24 个 `tm_*` 未实现**（`plat_tm.c` 只有转发骨架，`tm_port.h` 是交接单）。 |
| 谁在调用它 | 仿真宿主 `TsInstance`：上电调 `sitdbg_early_init`；周期里桩函数回调 `sitdbg_hook_entry_pc`；独立线程跑 `sitdbg_task_main`；命令先进 `sitdbg_is_core_cmd` 分类，再进 `sitdbg_on_udp_rx` 或交宿主。 |
| 天脉上机还需要做什么 | 飞控方实现 `tm_port.h` 的 **24 个 `tm_*`**；控制律工程只动三处：链接 `libsitdbg.a`、程序点插 `PP_HIT(n)`、入口/任务创建处各加一行；核心代码**不需要为天脉重写**。 |
| 甲方回复后改哪里 | 见 §8 总表：绝大多数只改 `platform/tianmai/` 端口实现；涉及协议字段/容量/0x14/0x10/0x11/GSE/阈值时，才动 `proto_def.h`、`proto_codec.c`、`cmd.c`、`cfg_recv.c`、`task.c`、`early_init.c` 等指定位置。 |
| 关键约束 | `early_init` 必须早于控制律任务运行且**最后一步才使能断点**；钩子路径零分配/零 I/O/零锁/零日志；`pre(k+1)` 早于第 k+1 拍且 GO 在 `pre`+屏障之后才放行；`r1` 每字段单写者。 |

---

## 1. 全景：一套内核，两个宿主

### 1.1 目录与角色

| 路径 | 角色 | 说明 |
|---|---|---|
| `shared/proto/proto_def.h` | 协议常量唯一源 | 帧头/命令号/字段偏移/长度/配置块/状态帧/核心容量/触发公式；上位机与目标机共同 `#include` |
| `shared/proto/crc16.{h,c}` | CRC-16/CCITT-FALSE | 配置块尾、分片头、0x14 状态帧使用；两端同一份实现 |
| `shared/sitdbg/include/` | 内核契约头 | `sitdbg.h`、`sitdbg_types.h`、`sitdbg_ctx.h`、`sitdbg_exchange.h`、`sitdbg_cfg.h`、`sitdbg_nvm.h`、`sitdbg_wave.h`、`sitdbg_proto.h` |
| `shared/sitdbg/src/` | 内核 14 个 `.c` | 上电、解析、接收、NVM、交换区、动作链、波形、前后置段、钩子、任务、命令、发送、编解码、日志快照 |
| `shared/sitdbg/platform/platform.h` | 平台抽象接口（31 个 `plat_*` + PC 宿主桥） | 业务代码只调 `plat_*`，不出现平台 `#ifdef` 与 OS 头 |
| `shared/sitdbg/platform/pc/plat_pc.c` | PC 适配层（946 行） | 测试槽 0 + 最多 7 个实例槽；实例槽的副作用全部转给 `plat_pc_host_t`（仿真宿主桥） |
| `shared/sitdbg/platform/tianmai/plat_tm.c` | 天脉适配层（369 行） | 31 个 `plat_*` 已全部实现；其中 24 个转发到 `tm_*`（未实现）；零 OS 头、零文件级可变状态 |
| `shared/sitdbg/platform/tianmai/tm_port.h` | 天脉端口契约 | 24 个 `tm_*` 原型，是飞控方/移植方的交接单 |
| `shared/sitdbg/platform/tianmai/PORT_REQUIREMENTS.md` | 端口需求清单 | 24 条“需要飞控方给的事实 + 建议默认 + 卡住什么” + 最小端口模板 |
| `shared/sitdbg/build/Makefile` | 目标机构建 | `syntax` / `check-port` / `scan` / `lib` / `test-tm-port` / `clean` |
| `shared/sitdbg/tests/` | 自测 | `ts19_core_test.c`（PC 核心单测）、`ts19_tm_port_test.c`（天脉适配层行为单测 68 条）、`ts19_core_test.cpp`、`_nvm_diff` 素材 |
| `shared/sitdbg/sitdbg_core.vcxproj` | PC 静态库工程 | VS2015 v140 四配置；显式列 15 个 `.c`（14 核心 + `plat_pc.c`）；`/utf-8`；不编天脉文件 |

### 1.2 一张图看运行时

```
上位机 SITTool
   │ UDP 组播 225.0.1.7 : 20001+cpu（命令 0x33AA / 应答 0x44AA / 周期 TxFrame）
   ▼
┌──────────────────────── 目标机（或仿真实例） ────────────────────────┐
│ 静态 sitdbg_ctx_t ctx（.bss，约 93 KB）                              │
│                                                                      │
│ 控制律线程/任务                    调试任务（独立线程/任务，低优先级）│
│  ├─ PP0 命中 → hook_dispatch       ├─ udp_pump → cmd_dispatch        │
│  ├─ PP1 命中 → 采集写 R2           ├─ check_beat → post_segment(k)   │
│  ├─ PP2 命中 → 写回 R3             ├─ tx_build_frame → udp_send       │
│  ├─ PP3 命中 → 采集写 R2           ├─ pre_segment(k+1)               │
│  └─ PP4 命中 → done=1              └─ 开闸（dmb 后写 go_released）     │
│                                                                      │
│  R0 布局标记 / R1 心跳状态 / R2 采集 512 字 / R3 写回 256 槽 /        │
│  R4 波形 32 槽×48B / R5 预留 32B                                      │
└──────────────────────────────────────────────────────────────────────┘
        │ 平台抽象 plat_*                                          ▲
        ▼                                                          │
 PC：plat_pc.c 实例槽 → 宿主桥 14 回调（TsInstance：TsMemory/文件 NVM/QUdpSocket/日志）
 天脉：plat_tm.c → 24 个 tm_*（待飞控方实现）
```

### 1.3 三处口径（讲解时先说清）

| 口径 | 内容 |
|---|---|
| 不碰控制律算法 | 只在 5 个指定程序点（PP0~PP4）动作：PP0=入口（+可注入）、PP1/PP3=采集、PP2=写回、PP4=出口（+可采集）。其余指令不碰；动作只有内存读写。 |
| 两个执行流 | 钩子回调在**控制律线程的异常现场**里跑（只做内存读写）；调试任务是**另一条上下文**（收包、判心跳、组帧、发 UART/网络、恢复写回值）。两条流靠 R1 心跳与 `cycle_done` 交接。 |
| 两次上电才生效 | `0x12` 只写 A/B 中**非活动槽**，运行中的 `ctx->cfg` 不改；下电重上电后 `early_init` 按 `nvm_gen` 择优加载、登记、使能。 |

---

## 2. shared/proto

### 2.1 `proto_def.h`（424 行）

按区段读：

| 区段 | 关键内容 | 备注 |
|---|---|---|
| 0 静态断言 | C/C++ 通用 `SIT_STATIC_ASSERT` | C 侧用 `typedef char[...]` |
| 1 帧头/帧尾 | `SIT_HEAD_CMD_REQ=0x33AA`、`SIT_HEAD_CMD_ACK=0x44AA`、`SIT_TAIL_CMD=0x55AA` | `SIT_HEAD_TX_FRAME` 目前是 `0xFFFF` 未冻结哨兵（`SIT_TX_HEAD_IS_FROZEN=0`） |
| 2 字段宽度开关 | `SIT_PROTO_FIELD_WIDTH_1BYTE` 默认 1 → `sit_cmd_t/sit_cpuid_t` 为 1 字节；`SIT_W_CMD_TYPE/SIT_W_CPU_ID` 同步 | 若飞控方定为 2 字节：改这一处，两端重编，重跑帧对拍 |
| 3 命令帧结构 | 帧头(2) 包长(4) 命令(W) CPU(W) 包号(4) 总包数(4) 目标地址(4) 负载(N) 校验(4，异或) 帧尾(2)；`SIT_CMD_FRAME_FIXED` 由偏移常量相加 | 包长 = **整帧字节数**（含头尾） |
| 4 命令号 | 0x01 运行；0x02/0x03/0x04/0x05/0x06 废弃（保留）；0x07/0x08/0x09/0x10/0x11 上位机命令；0x12 配置分片；0x13 配置回执；0x14 调试状态 | `SIT_CMD_PROPOSAL_FROZEN=0` 提示 0x10~0x14 仍属提案 |
| 5 TxFrame | head(2) + pkt_seq(2) + group(1) + flags(1) + 最多 14 个 u32 槽 + 校验(2)；`SIT_TX_PAYLOAD_MAX=56`、`SIT_TX_SLOT_BYTES=4`、`SIT_TX_SLOTS_PER_PKT=14`；flags 位：`INCOMPLETE=0x01`、`DEGRADED=0x02`、`SEQLOCK_DROP=0x04`、`CFG_SEQ_LSB=0x80`；`SIT_TX_CHECKSUM_MODE` 0=异或低 16 位 / 1=CRC16 | 校验模式未冻结，代码已留两条分支 |
| 6 分片头 FragHeader | 16 B：`magic(2)=0x4652`、`total_len(4)`、`frag_idx(2)`、`frag_cnt(2)`、`frag_off(4)`、`frag_crc(2)`；`SIT_FRAG_MAX_CNT=16`、`SIT_FRAG_PAYLOAD_MAX=1400` | 0x12 负载上限：`SIT_CFG_FRAME_MAX_PAYLOAD = 1400+16 = 1416` |
| 7 配置块 NvmConfigBlock | 头 12 B：`magic(4)=0x574B4331`、`version(2)=2`、`payload_len(2)`、`seq(4)`；尾部 `crc16(2)`；`SIT_CFG_MAX_LEN=8192`；上限 `SIT_CFG_PTS_MAX=16`、`SAMPLES_MAX=1024`、`WRITES_MAX=256`、`WAVES_MAX=32` | 满配约 20.4 KB，超过 8192 会被 `E_LENGTH` 拒（见 §8） |
| 8 变量类型 | `U8..STRUCT` 枚举；`sit_type_width()`、`sit_type_is_float()` | F64 宽 8 但只支持采集；写回/注入只支持单槽类型 |
| 9 CPU 与端口 | `SIT_CPU_COUNT=8`、`FIRST=0`、`LAST=5`（0x06/0x07 为 BFCC 无以太网），`SIT_CPU_PORT_BASE=20001` | cpuId 与端口下标不可混用 |
| 10 字节序 | `SIT_PROTO_BIG_ENDIAN=1` | 线上大端，逐字节读写 |
| 11 CfgAck | 12 B：`ackMagic(2)=0x4B41`、cpuId(1)、result(1)、fragIdx(2)、seq(4)、crc(2)；`SIT_CFG_ACK_FRAG_COMMIT=0xFFFF`；result：0 OK / 1 CRC / 2 VER / 3 NVM_WRITE / 4 TOO_LARGE / 5 BUSY | 作为 0x44AA/0x13 的负载 |
| 12 调试状态帧 0x14 | 29 B：magic(2)=0x4453、ver(1)=1、cpuId、state、flags、goState、bpUsed、bpLimit、unregMask(2)、missMask(2)、bootSeq(4)、configSeq(4)、cycleCounter(4)、txDrop(2)、crc(2)；state 0~5；flags 位 0x01~0x40；请求 mode 0/1/2 | 覆盖前 27 B 的 CRC16 |
| 13 内核常量 | `SIT_PP_MAX=16`、`R0=8`、`R1=32`、`R2=512`、`R3=256`、`R4=32 槽×48B`、`R5=32`、`GROUP_WORDS_MAX=14`、`GROUP_MAX=37`、`TX_BUF_MAX=128`、`SIT_DBG_TRIGGER_MAX=65535`；触发公式 `SIT_DBG_TRIGGER_HIT(k,n)`：`n<=1` 恒真，否则 `((k-1)%n)==0`（k 从 1 起） | 上位机编译端引用同一宏 |

### 2.2 `crc16.c`（84 行）

| 函数 | 行 | 含义 | 调用关系 |
|---|---:|---|---|
| 表 `s_crc16_table[256]` | 11 | poly 0x1021、MSB 先行的 256 项常量表 | 静态数据，只读 |
| `crc16_ccitt_update(crc, byte)` | 57 | 流式累加一个字节，返回中间 CRC | 可被外部流式调用 |
| `crc16_ccitt_update_block(crc, data, len)` | 62 | 流式累加一整块（数据为空返回原 crc） | 供 `crc16_ccitt` 及流式调用 |
| `crc16_ccitt(data, len)` | 80 | 一次性计算：`block(0xFFFF) ^ 0` | `cfg_parse_blob`（整块）、`cfg_on_fragment`（分片/整包）、`proto_encode_tx_frame`（mode=1）、`status_build_payload` |

---

## 3. 核心数据结构（头文件）

### 3.1 `sitdbg_types.h`（189 行）

| 定义 | 含义 |
|---|---|
| 返回码 `SITDBG_OK=0`、`E_PARAM=-1`、`E_STATE=-2`、`E_IO=-3`、`E_NOCFG=-4`、`E_TIMEOUT=-5`、`E_BUSY=-6` | 内核 API 统一返回码（负值为失败） |
| `SITDBG_RD(x)` / `SITDBG_WR(x,v)` | 显式读写 volatile 字段的辅助宏（只为让“单写者/易失访问”意图可见，不是内建） |
| `SITDBG_SA(name,cond)` | C99 编译期断言（按名字区分，避免与 `proto_def.h` 的 `__LINE__` 断言重名） |
| `sitdbg_local_point_t` | `{pp_id, addr}`：目标机本地的程序点地址表项（来自 `init_cfg.local_points`） |
| `sitdbg_state_t` | 内核态：BOOT/SAFE_MODE/WAIT_GO/RUN/STOP/FAULT（映射到 0x14 的 `SIT_DBG_STATE_*` 在 `proto_codec.c`） |
| `sitdbg_cfg_err_t` | 配置解析/校验错误码：ARG、TOO_SMALL、MAGIC、VERSION、LENGTH、CRC、COUNT、TRUNCATED、SLOT、GROUP、TYPE、ADDR、PPID、TRIGGER、DUP_ADDR、DUP_PPID、ACTION_PP、RANGE、AMP、GO |
| `sitdbg_init_cfg_t` | 初始化参数：`plat_user`、`cpu_id`、`bp_limit`(0=查询平台)、`spin_ms`、`wait_budget_ms`、`cycle_us`、`local_point_cnt`、`allow_cfg_in_run`、`local_points[16]` |
| `sitdbg_snapshot_t` | 只读快照：pre/post/hook_calls/动作计数/blocked/skipped/missed/addr_mismatch/pre_err/hook_err/registered_mask/unreg_mask/cycle/go_released/config_loaded/state/entry_pp/exit_pp/build_tag |
| `sitdbg_cfg_err_text()` | 配置错误码转字符串（日志/测试用） |

### 3.2 `sitdbg_exchange.h`（193 行）—— R0~R5 交换区

这是协议与内核契约的“交换区”，**偏移不能重排**（多处 `offsetof` 编译期断言）：

| 区 | 大小/布局 | 关键字段与写者 |
|---|---|---|
| R0 | 8 B：`magic(4)=0x53444247 'SDBG'`、`layout_ver(2)=1`、`len(2)` | `ex_init_area` 写 |
| R1 | 32 B（偏移逐项断言）：`cycle_counter`(0)、`cycle_done`(4)、`go_released`(5)、`hit_bitmap`(6)、`expected_mask`(8)、`seq_lock`(10)、`flags`(12)、`entry_pp`(14)、`exit_pp`(15)、`missed_cycles`(16)、`pre_err`(20)、`hook_err`(22)、`last_post_cycle`(24)、`reserved`(28) | 单写者：入口钩子写 counter/done=0/bitmap 清零；出口钩子写 done=1；动作钩子置 bitmap 位；任务写 go_released/flags/missed_cycles；pre_segment 写 expected_mask/pre_err；任务写 last_post_cycle |
| R2 | `uint32_t r2[512]`（2048 B） | 采样槽；单字直接写，多字用 `seq_lock` seqlock |
| R3 | `write_slot_t[256]`（每槽 12 B：`target(4)`、`shadow(4)`、`state(1)`、3 字节填充） | 状态：`WR_IDLE(0) → WR_ACTIVE(1) → WR_DONE(3)`，另有 `WR_RESTORE_PENDING(2)` 防御态；由 `pre_segment` 装载/恢复、`do_write` 执行写 |
| R4 | `wave_slot_t[32]`（每槽 48 B）：`step_q16(8)`、`step_end_q16(8)`、`accel_q16(8)`、`phase(4)`、`tri_value_q16(4)`、`tri_step_q16(4)`、`dir_q16(4)`、`inited(1)`、填充 7 | 三个 `int64` 放最前，防非对齐访问（P-01）；`inited` 三态 IDLE/ARMED/RUNNING |
| R5 | `sitdbg_r5_t { uint8_t bytes[32]; }` | **尚未逐字段建模**：当前只清零，协议 5.4 字段表到位后在此补结构体和编解码 |

### 3.3 `sitdbg_cfg.h`（189 行）—— 配置内存镜像与分发表

| 结构 | 内容（内存尺寸 vs 线上尺寸） |
|---|---|
| `sitdbg_pp_t` | pp_id、enable、prio、duty_mask、addr、trigger_cycle；12 B / 12 B |
| `sitdbg_sample_t` | var_id、addr、slot、pp_id、type、width、cpu_id；16 B / 14 B（对齐填充） |
| `sitdbg_write_t` | addr、target、start/end_cycle、slot、pp_id、type、width；24 B / 21 B |
| `sitdbg_wave_t` | target_addr、amp(Q16.16)、freq、freq_end、start/end_cycle、slot、pp_id、wave_type、target_type、target_width、inject_mode；32 B / 31 B |
| `sitdbg_cfg_t` | seq、auto_go_cycle、各 cnt、rejected、go_mode、loaded/valid + 四个定长数组（points[16]、samples[1024]、writes[256]、waves[32]） |
| `sitdbg_act_t` | 动作描述 8 B：`idx`(cfg 数组下标)、`slot`(R2/R3/R4 槽)、`width`、`type`、`pp_id` |
| `sitdbg_pp_entry_t` | 每个 pp 的动作区间：`first[3]`、`count[3]`、`registered`、`duty_mask`、`pp_id`；16 B |
| `sitdbg_group_range_t` | 组区间：`first_slot`、`count`；4 B |
| `sitdbg_disp_t` | `pp[16]` + 三张扁平动作表（sample/write/inject）+ `group[]`/`group_cnt`/`group_size`/`max_end` + `registered_mask`/`unreg_mask` + `entry_pp`/`exit_pp` + `ch_of_pp[16]`（-1=无通道）+ `slot_map[512]`（-1=空） |
| 编译期断言 | 各结构尺寸 12/16/24/32/8/16/4 字节 |

### 3.4 `sitdbg_ctx.h`（166 行）—— 顶层上下文

| 成员 | 含义 |
|---|---|
| `init` | 内嵌的初始化参数（各模块直接 `ctx->init.*`，不再传第二份） |
| `cfg` / `disp` | 当前生效配置镜像 + 分发表/组表 |
| `r0..r5` | 交换区，按协议布局 |
| `task` | 任务私有状态：`self_cycle`、`expected_cycle`、`last_beat_us`、`last_status_us`、`pkt_seq`、`frame_group`、`status_mode`、`frame_flags`、`group_mirror[37][14]`、`group_mirror_valid[37]`、`miss_cnt[16]`、`frag_rx`（16 B 头 + `buf[8192]`、`recv_mask`、`last_frag_us`、`seq`）、`ack_cache`（末片幂等缓存） |
| `diag` | 诊断/验收计数：blocked/skipped/slot_ovf/seqlock_drop/tx_drop/addr_mismatch/point_reg/point_unreg/dbgreg_fail/cfg_reject/cfg_err_code、动作与采集计数、pre/post/hook_calls、state、nvm_pick/nvm_gen、boot_seq、bp_limit_eff、log_mask |
| `txbuf[128]` | 每实例发送暂存（TxFrame 64、0x13 应答 26+12、0x14 应答 26+29 都够） |
| `nvm_stage[8208]`、`nvm_check[8208]`、`cfg_backup` | 每实例私有（2026-12-01 六实例并发教训：绝不能做文件级 static） |
| `stop_req` | `sitdbg_task_request_stop` 置位，`task_main` 循环退出条件 |

> 实测 `sizeof(sitdbg_ctx_t)=93480 B`（≈93.5 KB）。天脉上只有一个静态实例，`.bss` 需预留约 96 KB。

### 3.5 其余头文件

| 头文件 | 内容 |
|---|---|
| `sitdbg_nvm.h` | NVM 槽格式：`magic(4)=0x4E564D31`、`ver(2)=1`、`hdr_len(2)=16`、`gen(4)`、`blob_len(4)`；API `nvm_load_best` / `nvm_commit_blob` / `nvm_verify_slot_blob` |
| `sitdbg_wave.h` | 256 点正弦表、`Q16_ONE=65536`、波形类型 1/2/3、`inited` 三态、`wave_*` 与软浮点 API |
| `sitdbg_proto.h` | 解码后的命令帧 `sitdbg_cmd_frame_t`；编解码 API：`proto_decode_cmd_frame`、`proto_encode_reply_frame`、`proto_encode_cfg_ack`、`status_build_payload`、`proto_encode_tx_frame`、`proto_xor32` |
| `sitdbg.h` | 对外生命周期 API + 供跨模块/单测使用的“内部链接”声明（如 `calc_expected_mask`、`pre_segment`、`post_segment`、`run_actions`、`udp_pump`、`cmd_dispatch`、`cfg_on_fragment`、`tx_build_frame`、`tx_send_raw`、`trace_log_throttled`） |

---

## 4. 模块与函数逐个讲

> 下表的“调用者”只列内核/宿主真实调用点；“被调用”列表示函数内部主要依赖。静态辅助函数也全部列出。

### 4.1 `early_init.c`（467 行）—— 上电七步

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `early_hook_trampoline(c, frame)`（35） | 把 `(void*, void*)` 跳板成 `sitdbg_hook_entry_exc(ctx, frame)` | `plat_hook_install` 注册的回调 → `sitdbg_hook_entry_exc` |
| `early_local_addr(ctx, pp_id, &addr)`（44） | 在 `init.local_points[]` 里线性查本地地址；找到返回 1 | `early_register_one`、`early_reg_breakpoints` |
| `early_bind_entry_exit(ctx)`（59） | 在“实际 registered”集合里取最小/最大 pp_id 作入口/出口；同步写 `disp.entry_pp/exit_pp` 与 `r1.entry_pp/exit_pp`（无点则 0xFF） | `early_reg_breakpoints`、`early_enable_all`、`early_init` 失败分支 |
| `early_register_one(ctx, pp, ch)`（82） | 单点登记：查本地地址 → `plat_dbgreg_set_addr` → `plat_dbgreg_readback` 并比对；返回 0/1（无本地点）/3（失败） | `early_reg_breakpoints` |
| `early_point_addr(ctx, pp)`（99） | 从 `cfg.points[]` 按 pp_id 取登记地址 | `early_reg_breakpoints`、`early_enable_all` |
| `early_point_prio(ctx, pp)`（111） | 从 `cfg.points[]` 按 pp_id 取 prio（排序用） | `early_reg_breakpoints` |
| `early_premap_all(ctx)`（129） | 对全部 samples/writes/waves 的地址区间调 `plat_mem_premap_range`；PC 上建页，天脉为空操作 | `sitdbg_early_init` 第 3 步 |
| `early_reg_breakpoints(ctx)`（154） | 三步骤登记：①按“使能集合”取意图 entry/exit；②意图 entry/exit 先登记，其余按 prio 降序 / pp_id 升序插入；③受 `bp_limit`/平台通道数限制，逐点 `early_register_one`；本地地址与配置地址不一致计 `addr_mismatch` 并跳过；最后算 `unreg_mask` 并 `early_bind_entry_exit` | `sitdbg_early_init` 第 3 步 → `early_local_addr`/`early_point_addr`/`early_point_prio`/`early_register_one`/`plat_dbgreg_set_addr`/`plat_dbgreg_readback` |
| `early_enable_all(ctx)`（287） | 对所有已分配通道的点 `plat_dbgreg_enable` + 回读地址校验；失败则撤回登记、记 `unreg_mask`、计数；若有点被降级则重绑入口/出口、重建分发表并重算 `expected_mask` | `sitdbg_early_init` 第 7 步 → `cfg_build_dispatch_table`、`calc_expected_mask` |
| `sitdbg_early_init(ctx, init_cfg)`（330） | 总入口，固定七步：①`plat_nvm_inc_boot_seq` → 若 `plat_di_gse==0` 走旁路（清区、SAFE_MODE、返回 `E_NOCFG`）→ `nvm_load_best`；②保存 diag 关键量后 `ex_init_area` 清 R0~R5/diag；无有效配置→SAFE_MODE 返回 `E_NOCFG`；空配置（四类计数全 0）→清 loaded/valid、SAFE_MODE、返回 OK；③`early_premap_all`+`early_reg_breakpoints`；④`cfg_build_dispatch_table`+`cfg_build_group_table`+`wave_init_slots`；⑤按 `go_mode/auto_go_cycle/gse` 决定是否初始放行（manual 打限流日志）；⑥`pre_segment(1, go_released)`；⑦`plat_dmb` → `plat_hook_install(early_hook_trampoline,ctx)`（失败则关通道、清登记、重建表、FAULT、返回 `E_IO`）→ `early_enable_all`（若有降级 `plat_dmb`）→ `plat_isb`；最终 state=RUN/WAIT_GO | 宿主（`TsInstance::corePowerOn`）或天脉 `app_entry` → `nvm_load_best`、`ex_init_area`、`early_reg_breakpoints`、`cfg_build_*`、`wave_init_slots`、`pre_segment`、`plat_*` |

**上电七步的顺序不可换**：控制律任务一旦开始跑，断点立刻命中；若登记/分发表/首拍预装/GO 任何一项还没就绪，钩子就会读到空表、把 R3 初值 0 写进控制律变量，或首拍假报 `INCOMPLETE`。

### 4.2 `cfg_parse.c`（736 行）—— 配置解包、校验、分发表、组表

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `rd_init / rd_u8 / rd_u16 / rd_u32`（44/52/61/75） | 带越界检查的大端逐字段读取器；越界置 `bad` 并返回 0 | `cfg_parse_payload` |
| `be32_at / be16_at`（92/98） | 从字节指针取大端 u32/u16 | `cfg_parse_blob`（头与 CRC） |
| `cfg_slot_need(width)`（107） | 字节宽度 → 需占 4 B 槽数 `ceil(width/4)` | `cfg_validate_all`、`cfg_parse_blob`、`cfg_build_group_table` |
| `cfg_pp_enabled(cfg, pp_id)`（112） | 配置里该 pp 是否存在且 enable!=0 | `cfg_validate_all`、`cfg_parse_blob`（过滤后采样检查） |
| `cfg_type_width_ok(type, width, &need)`（127） | 标量类型必须与 `sit_type_width` 一致；ARRAY/STRUCT 允许任意 width 但只受槽容量约束 | `cfg_validate_all` |
| `sitdbg_cfg_err_text(e)`（150） | 错误码转可读短字符串 | 测试/日志 |
| `cfg_validate_all(cfg)`（182） | 全量校验：计数上限、go_mode、点 id 范围/trigger 上限/使能点 addr!=0/使能点 pp 与 addr 不重复；sample：类型宽度、addr、pp、slot+need 不越界且不跨组；write：addr、类型宽度（必须 1 槽内）、区间、pp、slot 不重复；wave：目标类型/宽度、波形类型、区间、amp!=0、pp、slot 不重复 | `cfg_parse_blob`（解析后）、`cfg_recv.c` 草稿校验间接 |
| `cfg_parse_payload(reader, cfg)`（336） | 按固定顺序读 payload：points(u8 计数 + 每条 12 B 逐字段)、samples(u16 + 14 B)、writes(u16 + 21 B)、waves(u16 + 31 B)、go_mode(u8)、auto_go_cycle(u32)；最后要求恰好读完（`off==n`，否则 `E_LENGTH`） | `cfg_parse_blob` |
| `cfg_parse_blob(ctx, blob, len)`（454） | 清空 `ctx->cfg` → 长度≥14 → 校验 magic/version/payload_len（须等于 len-14）→ 提前读 `seq` → 校验整块 CRC → 解析 payload → `cfg_validate_all` → 按 `cpu_id` 过滤采样（不等于本机的计 `sample_rejected`；本机采样引用未使能点返回 `ACTION_PP`；本机槽位重叠返回 `SLOT`）→ 压紧 `samples[]`、更新 `sample_cnt`、置 `loaded=valid=1`。任何格式错误整块拒绝，不做部分接受 | `nvm_load_best`（读槽后）、`cfg_on_fragment`（草稿校验） |
| `cfg_build_group_table(ctx)`（554） | 由保留采样项算 `max_end=最高占用槽+1`、`group_cnt=ceil(max_end/14)`、每组 `first_slot/count`（末组截断）、`slot_map[slot]=samples 下标`（空洞 -1），`group_size=14` | `sitdbg_early_init` 第 4 步 |
| `cfg_build_dispatch_table(ctx)`（620） | 把每点动作按 `pp_id` 分到三张扁平表：只收**已注册点**的动作（未注册点动作丢弃）；计算每个点每类动作的 `first[]/count[]`、全局 `sample/write/inject_act_cnt`；填 `sitdbg_act_t`（idx/slot/width/type/pp_id）；同时把配置里的 `duty_mask` 写入 `disp.pp[].duty_mask`。注意它**不清** `registered`（注册结果由 early_init 写） | `sitdbg_early_init` 第 4 步、`early_enable_all` 降级后、失败分支 |

### 4.3 `cfg_recv.c`（229 行）—— 0x12 分片重组、闸门、末片提交

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `fbe16 / fbe32`（49/54） | 分片头/块头的大端读取 | `cfg_on_fragment` |
| `cfg_recv_reset(ctx)`（60） | 清 `task.frag_rx`（active/total_len/frag_cnt/recv_mask/last_frag_us/seq） | `cfg_on_fragment`、`sitdbg.h` 导出给测试 |
| `cfg_gate_open(ctx)`（74） | 是否允许提交：`init.allow_cfg_in_run!=0` 或 `cfg.loaded==0` 或 `state==STOP` | `cfg_on_fragment` |
| `cfg_on_fragment(ctx, p, len, ack)`（85） | 解析 16 B 头；校验 magic、total_len≤8192 且≥14、frag_cnt≤16 且 idx<cnt、off≤total、data_len≤total-off；校验片 CRC；超时/首片/总长变化则 reset 重开；`memcpy` 到 `frag_rx.buf+off`，置 `recv_mask` 位；首片且 off=0 且 data_len≥12 时记录 `frag_rx.seq`；未收齐回 OK；收齐后：`frag_idx=0xFFFF`、算整包 CRC/seq → 幂等缓存命中则返回缓存结果（不重复写 Flash）→ 闸门关闭回 BUSY → `cfg_backup` 保存运行中 cfg → `cfg_parse_blob` 草稿校验 → 恢复 cfg（无论成败运行配置不变）→ 失败按 VERSION/CRC 回执 → 成功 `nvm_commit_blob` 落盘，仅成功后写入 `ack_cache`（len/crc/seq 均匹配才复用）；最后 reset | `cmd_dispatch`（0x12 分支） → `cfg_recv_reset`、`cfg_parse_blob`、`nvm_commit_blob`、`plat_time_us`、`crc16_ccitt` |

### 4.4 `nvm.c`（249 行）—— A/B 持久化

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `hdr_write / hdr_read`（38/58） | 槽头 `[magic ver hdr_len gen blob_len]` 16 B 的大端序列化/反序列化；`hdr_read` 校验 magic/ver/hdr_len，不符当“旧格式无头槽” | `nvm_load_best`、`nvm_verify_slot_blob`、`nvm_commit_blob` |
| `nvm_load_best(ctx)`（82） | 依次 `plat_nvm_read_slot` 读 A、B 到 `nvm_check`：有合法槽头则解析 `nvm_check+16`，否则按无头旧格式从偏移 0 解析；记录各槽 ok/gen/seq；两槽都有效时 `gen` 大者胜，都为旧格式（gen=0）时 seq 大者胜，平局取 A；只一个有效取该槽；随后**重新读取胜出槽并解析**（修正扫描过程覆盖 ctx->cfg）；写回 `diag.nvm_gen`、`diag.nvm_pick`（1=A/2=B），清 `cfg_err_code`；无有效槽返回 `E_NOCFG` | `sitdbg_early_init` 第 1 步 → `plat_nvm_read_slot`、`cfg_parse_blob` |
| `nvm_verify_slot_blob(ctx, slot, blob, len)`（181） | 回读指定槽并与给定 blob 比对（兼容有无槽头）；当前生产路径未调用，供诊断/测试 | 测试/诊断 → `plat_nvm_read_slot`、`hdr_read` |
| `nvm_commit_blob(ctx, blob, len)`（207） | 选目标槽：`nvm_pick==1`（活动 A）时写 B(1)，否则写 A(0)（首次/活动 B 都写 A）；生成 `gen=nvm_gen+1` 的 16 B 头 + blob 到 `nvm_stage`；擦除→写入→回读逐字节比较→`plat_nvm_commit_slot`；任何一步失败返回 `SIT_CFG_ACK_NVM_WRITE`；成功更新 `diag.nvm_gen` 并返回 `OK`。活动槽绝不触碰 | `cfg_on_fragment` → `hdr_write`、`plat_nvm_erase_slot`、`plat_nvm_write_slot`、`plat_nvm_read_slot`、`plat_nvm_commit_slot` |

### 4.5 `exchange.c`（168 行）—— 交换区初始化与 seqlock

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `ex_is_signed(type)`（27） | I8/I16/I32 为有符号 | `ex_write_multi` |
| `ex_init_area(ctx)`（34） | 清零 R0~R5 与 `diag`；写 R0 magic/ver/len；R1 `entry_pp=exit_pp=0xFF` | `sitdbg_early_init`（GSE 旁路/第 2 步） |
| `ex_write_slot(ctx, slot, value)`（57） | 单字写 `r2[slot]`；越界计 `slot_ovf` 并丢弃 | `do_sample`（width≤4 标量） |
| `ex_write_multi(ctx, first_slot, addr, width, type)`（68） | 多字采集：校验槽范围 → `seq_lock` 变奇数 → `dmb` → 逐 4 B 调 `plat_mem_read`（末字不足 4 B 放低位，I8/I16/I32 按实际 chunk 符号扩展）写入 `r2[first_slot+w]` → `dmb` → `seq_lock=seq+2`；读失败置该字 0 并返回 `E_IO`（调用方计 `sample_unmapped`） | `do_sample`（width>4） |
| `ex_read_multi(ctx, first_slot, count, out)`（122） | 读侧：读 `seq_lock`，`dmb`；奇数返回 1（写者窗口内）；拷 count 字到 out；`dmb`；再比较 `seq_lock` 未变返回 0，变了返回 1 | `post_segment` → 失败时 `seqlock_drop++` 并打 `SIT_TXF_SEQLOCK_DROP` 标志 |
| `ex_sat_i64_to_i32 / ex_sat_i64_to_u32`（148/159） | 64 位到 32 位饱和（当前核心未直接调用，保留给动作/测试） | 预留工具 |

### 4.6 `action.c`（282 行）—— 钩子内动作链

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `act_is_signed(type)`（31） | I8/I16/I32 判断 | `act_read_int`、`do_sample` |
| `act_read_int(ctx, addr, type, width, &out)`（39） | 读当前变量并按类型符号扩展成 int64（注入叠加模式用） | `do_inject` |
| `act_round_q16(v)`（60） | Q16 四舍五入（远离零） | `do_inject` |
| `do_write(ctx, act, k)`（72） | 写回：若 `WR_RESTORE_PENDING` 防御性写回 shadow 并置 DONE；若 `WR_ACTIVE` 且在 `[start,end]` 内则 `plat_mem_write(target)`；计数 `act_write` | `run_actions` → `plat_mem_write` |
| `do_inject(ctx, act, k)`（114） | 波形注入：窗口外直接返回；`inited` 三态——IDLE 兜底 `wave_slot_prepare`+RUNNING，ARMED 切 RUNNING（首拍不推进），RUNNING 才 `wave_slot_advance`；算 `wave_value_q16`；目标 F32 走 `soft_q16_to_f32_bits`（叠加再 `soft_f32_add_bits`），其余整型：叠加时 `cur*65536` 后 `act_round_q16`，BOOL 规整 0/1，最后 `sat_i64_to_var_raw` 写入；成功 `act_inject++` | `run_actions` → `wave_slot_*`、`soft_*`、`sat_i64_to_var_raw`、`plat_mem_read/write` |
| `do_sample(ctx, act)`（197） | 采集：ARRAY/STRUCT 或 width=0 → 仅计 `sample_bad_type` 返回 0；width≤4 读一个字（失败计 `sample_unmapped` 且写 0；有符号且宽度<4 时做高位符号扩展）→ `ex_write_slot`；width>4 → `ex_write_multi`（失败计 `sample_unmapped`）；计 `act_sample` | `run_actions` → `plat_mem_read`、`ex_write_slot`、`ex_write_multi` |
| `run_actions(ctx, pp, k)`（243） | 按 `disp.pp[pp]`：未注册直接 0；按 duty_mask 依次执行 **WRITE → INJECT → SAMPLE**（每类遍历 `first/count` 区间）；任一步失败记 `rc`（最后返回非 0 时钩子不置命中位，但后续动作仍会继续尝试） | `hook_dispatch` → `do_write`/`do_inject`/`do_sample` |

> 链序是有意修正：旧仿真器是 INJECT → SAMPLE → WRITE；这里改为 WRITE → INJECT → SAMPLE，保证同一拍同一变量“先写后采”，采到写入后的值。

### 4.7 `wave.c`（405 行）—— 波形与纯整型数学

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `s_sin_lut[256]`（26） | 满幅 65536 的 Q16 正弦表，四舍五入，冻结不改 | 只读常量 |
| `sin_lut_lerp_q16(phase_q32)`（65） | phase Q32（整圈=2^32）→ 查表相邻两点线性插值返回 Q16 正弦（回绕 255→0） | `wave_value_q16` |
| `wave_step_q16(freq, cycle_us)`（80） | 每拍相位增量：`a=freq*cycle_us`（上限 3e7）→ `(a*2^32/1e6)*65536`，64 位整型；扫频起/止步长 | `wave_slot_prepare` |
| `wave_init_slots(ctx)`（92） | 清 R4；对配置里每个 wave 槽置 `dir_q16=Q16_ONE`、`inited=0` | `sitdbg_early_init` 第 4 步、`sitdbg_cmd_soft_reset` |
| `wave_slot_prepare(ctx, w, s)`（109） | 预装：清 phase/step/accel/三角值；TRI 计算 `peak=|amp|`、`period_q16=(1e6<<16)/(freq*cycle_us)`、`tri_value=-peak`、`tri_step=(peak*4<<16)/period_q16`；SWEEP 计算 `step_q16=start`、`step_end_q16=end`、`accel_q16=(end-start)/(end_cycle-start_cycle)`；`inited=0`（由调用方置 ARMED） | `pre_segment`、`do_inject`（兜底） |
| `wave_slot_advance(w, s)`（148） | 每拍推进：TRI 按 `dir*tri_step` 增量并限幅 ±peak，触顶反向；SWEEP `phase += step_q16>>16`、`step_q16 += accel_q16` 并夹到 `step_end_q16`；STEP 不推进 | `do_inject`（RUNNING 态） |
| `wave_value_q16(w, s)`（181） | 当前瞬时值：STEP=`amp`；TRI=`tri_value_q16`；SWEEP=`amp * sin(phase) >> 16` | `do_inject` |
| `soft_q16_to_f32_bits(v_q16)`（201） | 纯整型 Q16 → IEEE754 binary32 位型（含规格化/舍入/非规格化/溢出） | `do_inject`（F32 目标） |
| `soft_f32_add_bits(a, b)`（265） | 纯整型 IEEE754 binary32 加法（按位实现，0/inf/nan/非规格化简化） | `do_inject`（F32 叠加模式） |
| `sat_i64_to_var_raw(v, type, width)`（370） | 按目标类型/宽度饱和并返回原始位型：BOOL→0/1；F32/F64→0（调用方走软浮点）；有符号按宽度限幅后按位掩码；无符号截 0..mask | `do_inject` |

### 4.8 `pre_post.c`（214 行）—— 前后置段

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `pp_trigger_cycle(ctx, pp)`（36） | 从 cfg.points 按 pp 找 `trigger_cycle` | `calc_expected_mask` |
| `calc_expected_mask(ctx, k)`（49） | 对每个已注册点，`SIT_DBG_TRIGGER_HIT(k, trigger_cycle)` 为真则置位，返回 16 位期望掩码 | `pre_segment`、`post_segment`（迟到重算）、`early_enable_all` |
| `pre_segment(ctx, k, next_go)`（69） | 计算并写 `r1.expected_mask`、`task.expected_cycle=k`；若 `next_go!=0`：①写回：IDLE 且 `k∈[start,end]` → 读原值到 shadow、`target=w->target`、置 ACTIVE；ACTIVE 且 `k>end` → 写回 shadow、置 DONE；②波形：IDLE 且窗口内 → `wave_slot_prepare` → dmb → 置 ARMED；然后 `plat_test_pre_delay`（造 pre 迟到用）；若 `cycle_counter >= k` 说明控制律已追上/越过，`pre_err++`；`pre_calls++` | `sitdbg_early_init` 第 6 步、`sitdbg_task_poll`（每拍）、`sitdbg_cmd_go`、`sitdbg_cmd_soft_reset` → `calc_expected_mask`、`plat_mem_read/write`、`wave_slot_prepare`、`plat_test_pre_delay` |
| `post_segment(ctx, k)`（152） | 取 expected（若 `k != task.expected_cycle` 则按 k 重算并回写—防迟到唤醒用错掩码）；取 hit；`last_post_cycle=k`；若有组：`g = pkt_seq % group_cnt`，`frame_group=g`，`ex_read_multi` 读本组到栈临时数组 → 成功就写入 `group_mirror` 并 `valid=1`；失败 `seqlock_drop++` 并加 `SIT_TXF_SEQLOCK_DROP`；不完整判定：`(hit & expected)!=expected` 或 `cycle_done==0` 或 `cycle_counter!=k`；不完整加 `SIT_TXF_INCOMPLETE` 并 `incomplete++`；写 `task.frame_flags`；`post_calls++`；返回 0 完整 / 1 不完整 | `sitdbg_task_poll`（GO 已放行时） → `calc_expected_mask`、`ex_read_multi` |

### 4.9 `hook.c`（154 行）—— 钩子分派

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `pp_from_pc(ctx, pc)`（28） | 在 cfg.points 里找 `enable!=0 && addr==pc` 的第一个点，返回 pp_id；找不到 -1 | `sitdbg_hook_entry_exc` |
| `on_trigger(ctx, pp, k)`（49） | 找到该 pp 的配置点并返回 `SIT_DBG_TRIGGER_HIT(k, trigger_cycle)` | `hook_dispatch` |
| `hook_dispatch(ctx, pp)`（65） | 唯一的十步分派：①`plat_hook_trace_enter`；②pp≥16 → `hook_err++`，再 `plat_hook_trace_exit` 后返回；③若 pp==entry：`cycle_done=0` → dmb → `hit_bitmap=0` → `cycle_counter++`；④取 k；⑤GO 未放行 → `blocked_hits++` 跳到尾部；⑥`on_trigger` 不满足 → 跳尾部；⑦`run_actions` 失败 → 不置位跳尾部；⑧否则 `hit_bitmap |= 1<<pp`、`hook_calls[pp]++`；⑨若 pp==exit：dmb → `cycle_done=1`；⑩`plat_hook_trace_exit`。全程不写 `flags`、不分配、不打印 | `sitdbg_hook_entry_pc`、`sitdbg_hook_entry_exc` → `run_actions`、`plat_dmb`、`plat_hook_trace_*` |
| `sitdbg_hook_entry_pc(ctx, pp_id)`（116） | 仿真/单测入口：直接给 pp_id 调 `hook_dispatch` | 仿真桩（`TsInstance::pointHook`）、单测 |
| `sitdbg_hook_entry_exc(ctx, frame)`（124） | 真机异常入口：`plat_exc_get_pc(frame)` → `pp_from_pc`；若 pp<0：`hook_err++`、`state=FAULT`、`plat_hook_disable_all`、`plat_isb`、`plat_fault_latch(UNKNOWN_HIT)`、**不越过指令**直接返回；否则 `hook_dispatch`，再按 `disp.ch_of_pp[pp]` 调 `plat_hook_advance_beyond_bp(user, frame, ch)` | 异常处理程序回调（PC：trampoline 仅测试；天脉：`tm_dbg_install` 回调 `early_hook_trampoline`） |

### 4.10 `task.c`（269 行）—— 调试任务

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `task_sync_r1_flags(ctx)`（27） | 由 `loaded/unreg_mask/go_released/cfg_err_code/pre_err/hook_err/tx_drop` 派生 `r1.flags` 后**整字写**（遵守单写者：仅任务写 flags） | `task_safe_idle_step`、`sitdbg_task_poll` |
| `task_send_status(ctx)`（57） | 组 0x14 状态负载并封装 0x44AA/0x14 发送 | `status_periodic_tick`、`sitdbg_task_poll`（未放行时每拍） |
| `check_beat(ctx, &k)`（76） | 读 `cycle_counter=c` → dmb → 若 `cycle_done!=0 && c!=self_cycle`：复核 counter 仍为 c → 记录 `last_beat_us=now`，返回 1（正常新拍）或 2（跳拍 c>self+1）；否则 return 0；无新拍时若 `now-last_beat_us >= wait_budget_ms*1000`：更新 last_beat_us 返回 -1（超时） | `sitdbg_task_poll` → `plat_time_us`、`plat_dmb` |
| `go_should_release(ctx, k)`（102） | `go_mode!=0`（手动）返回 0；`k < auto_go_cycle` 返回 0；否则返回 `plat_di_gse`（非 0 才放行） | `sitdbg_task_poll` → `plat_di_gse` |
| `sitdbg_task_init(ctx)`（117） | 只重置任务局部量：`pkt_seq=0`、`frame_group=0`、`last_beat_us/last_status_us=now`；不 memset（保留 `expected_cycle=1` 等 early_init 成果） | `sitdbg_task_main`（宿主若有单独线程入口也调用） |
| `sitdbg_task_request_stop(ctx)`（130） | 置 `stop_req=1` | 宿主停机/析构 |
| `sitdbg_task_main(ctx)`（137） | 调试任务外壳：`task_init` → `while(!stop_req) { if (poll()==0) plat_wait_short(spin_ms); }` | 天脉 OS 任务入口 / 仿真 `CoreTaskThread::run` |
| `degrade_on_missed(ctx)`（150） | 超时只把 `r1.missed_cycles++` | `sitdbg_task_poll`（r<0） |
| `update_miss_and_degrade(ctx, hit, expected)`（159） | 对 expected 中每个点：命中清零 `miss_cnt`；未命中递增；到 8 次（`SITDBG_MISS_LIMIT`）把该点从活动集移除（`registered=0`、清 registered_mask 位、置 unreg_mask 位、`point_unreg++`）。单向，下次上电才恢复 | `sitdbg_task_poll`（GO 已放行时） |
| `status_periodic_tick(ctx)`（189） | 当 `status_mode==1` 且距上次≥1 s（`SITDBG_STATUS_PERIOD_US`）发一帧 0x14 | `task_safe_idle_step`、`sitdbg_task_poll` → `task_send_status` |
| `task_safe_idle_step(ctx)`（203） | 无有效配置时：`udp_pump(8)` + `status_periodic_tick` + `task_sync_r1_flags`；非阻塞 | `sitdbg_task_poll`（loaded==0） |
| `sitdbg_task_poll(ctx)`（214） | 非阻塞单步：loaded==0 走 idle；否则 `udp_pump(8)` → `status_periodic_tick` → `check_beat`：0 只同步 flags 返回 0；r<0 计 missed 同步 flags 返回 -1；r==2 累计 skipped；若 GO 已放行：`post_segment(k)` → `tx_build_frame` → `tx_send_raw` → `update_miss_and_degrade(hit,expected)`；否则 `task_send_status`；再 `next_go=go_should_release(k)` → `pre_segment(k+1,next_go)` → 若 next_go 且尚未放行：`plat_dmb` 后写 `go_released=1`；`self_cycle=k`；同步 flags；返回 1 | 调试任务循环 / 同线程宿主 → 上述全部 + `plat_dmb` |

**一个容易讲错的点**：`pre_segment` 在 `task_poll` 里调的是 `k+1`，而 `next_go` 由 `go_should_release(ctx, k)` 判定。因此 `autoGoCycle=N` 的语义是“第 N 拍完成后，预装第 N+1 拍并在屏障后放行”，不是“第 N 拍之前放行”。

### 4.11 `cmd.c`（329 行）—— 命令、分流、RX 泵

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `cmd_reply_text(ctx, cmd, text)`（34） | 组 0x44AA 文本应答（"OK"/"UNSUPPORTED"）并 `tx_send_raw` | `cmd_dispatch` → `proto_encode_reply_frame`、`tx_send_raw` |
| `cmd_reply_status(ctx)`（46） | 组 0x14 状态负载 + 应答并发送 | `cmd_dispatch`（0x14） → `status_build_payload`、`proto_encode_reply_frame` |
| `cmd_reply_ack(ctx, ack)`（63） | 手工按大端写 12 B CfgAck（magic/cpu/result/frag/seq/crc）再封装 0x13 发送 | `cmd_dispatch`（0x12） → `proto_encode_reply_frame` |
| `sitdbg_cmd_go(ctx)`（95） | 运行放行：未加载配置返回 `E_STATE`；若尚未放行：重新使能所有已登记通道（`soft_stop` 摘钩后恢复用）→ `isb` → `pre_segment(next_k=cycle_counter+1,1)` → `dmb` → `go_released=1`；state=RUN | 0x01 分支、宿主按钮/单测、`cmd_dispatch` |
| `sitdbg_cmd_soft_stop(ctx)`（125） | 软停止：`go_released=0` → `plat_hook_disable_all` → `isb` → 对所有 `WR_ACTIVE` 槽写回 shadow 并置 DONE；state=STOP | 宿主停止按钮/单测（0x02 不走它，见下） |
| `sitdbg_cmd_soft_reset(ctx)`（151） | 软复位：清 `cycle_counter/hit_bitmap/cycle_done/self_cycle`，`expected_cycle=1`，清 R3，`wave_init_slots`；若 cfg.loaded 则 `pre_segment(1, go)` 并恢复 RUN/WAIT_GO，否则 SAFE_MODE | 宿主复位按钮/单测 |
| `cmd_is_host(cmd)`（180） | 上位机命令判定：0x07、0x08、0x09、0x10、0x11 | `sitdbg_is_core_cmd`、`cmd_dispatch` |
| `sitdbg_is_core_cmd(frame, len)`（194） | 无状态只读分类器（Qt 线程可安全调）：长度<固定帧或头≠0x33AA 返回 -1；取 cmd（按宽度开关）→ 上位机命令返回 0（放行），其余返回 1（核心处理）。不校验 CRC/尾 | 仿真宿主（`TsInstance::handleDatagram`）、天脉侧宿主可复用 |
| `cmd_dispatch(ctx, frame, len)`（215） | 解码失败 `rx_bad++` 返回 `E_PARAM`；`cpu_id!=本机` → `rx_other_cpu++` 返回 OK（组播给其他 CPU 的帧忽略）；switch：0x01→`cmd_go`+回 "OK"；0x02/0x03/0x04→只回 "OK" 不动作（废弃兼容）；0x05/0x06→回 "UNSUPPORTED"；0x12→`cfg_on_fragment`+`cmd_reply_ack`；0x14→解析可选 mode（payload[0]：0 查询/1 启动周期上报并记 last_status/2 停止）并回状态；0x07/0x08/0x09/0x10/0x11→返回 1 放行；其他→`rx_unknown++`+回 "UNSUPPORTED" | `sitdbg_on_udp_rx`、单测 |
| `sitdbg_on_udp_rx(ctx, frame, len)`（286） | 调 `cmd_dispatch`：返回 1 → 返回 1（放行给上位机）；返回非 OK/1 → 返回 -1（格式非法）；否则返回 0 | `udp_pump`、宿主同线程模式直调 |
| `udp_pump(ctx, max_frames)`（307） | 栈上 1600 B 收包缓冲（防多实例共享），循环最多 `max_frames` 次 `plat_udp_recv`：无帧（≤0）退出；有帧调 `sitdbg_on_udp_rx`；返回 1 则 `rx_passthrough++`（内核不应答，交由上层） | `task_safe_idle_step`、`sitdbg_task_poll` → `plat_udp_recv`、`sitdbg_on_udp_rx` |

> 注意：`cmd_is_host` 包含 0x07；而 `sitdbg_is_core_cmd` 返回 0 时仿真宿主自己处理，核心的 `cmd_dispatch` 也返回 1 表示“我不管”。天脉上若无宿主层，这些命令要么由集成方另行处理，要么在 `cmd_dispatch` 增加应答分支（见 §8）。

### 4.12 `tx.c`（61 行）

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `tx_build_frame(ctx, out, cap)`（18） | 无组表返回 0（纯写/注入配置不发帧）；`g=frame_group % group_cnt`；flags 合并 `frame_flags`、mirror 无效 → `INCOMPLETE`、`unreg_mask!=0` → `DEGRADED`、`cfg.seq&1` → `CFG_SEQ_LSB`；调 `proto_encode_tx_frame`；仅构造成功才 `pkt_seq++`（发送失败不破坏轮转） | `sitdbg_task_poll` → `proto_encode_tx_frame` |
| `tx_send_raw(ctx, buf, len)`（51） | `plat_udp_send` 失败则 `diag.tx_drop++`，返回 `E_IO` | 所有应答/周期帧 → `plat_udp_send` |

### 4.13 `proto_codec.c`（339 行）

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `rd16/rd32/wr16/wr32`（25/30/36/42） | 大端字节读写辅助 | 本文件 |
| `proto_xor32(p, n)`（50） | 负载逐字节异或，返回 32 位值（取低 16 位作为旧校验） | 本文件、`cmd`/帧编解码 |
| `proto_decode_cmd_frame(data, len, out)`（68） | 校验长度≥26、头∈{0x33AA,0x44AA}、`frame_len==len`、负载上限（0x12 用 1416，其余 1400）、尾=0x55AA、异或校验和；填充 cmd/cpu/pkt_no/pkt_total/addr/payload 指针/payload_len/checksum；错误返回 -10~-15 | `cmd_dispatch` |
| `proto_encode_reply_frame(out, cap, cmd, cpu, payload, len)`（132） | 构造 0x44AA 应答：写头、长度、cmd/cpu（按宽度开关）、pkt/addr 清零、负载、异或校验、尾；容量不足返回 0 | `cmd_reply_*`、`task_send_status`、`cmd_reply_status` |
| `proto_encode_cfg_ack(...)`（177） | 封装 0x13 CfgAck 的另一种实现（当前 `cmd_reply_ack` 手工组装，未调用本函数；保留给测试/收敛用） | 无（仅声明/定义） |
| `status_state_of(ctx)`（200） | 状态优先级：FAULT > loaded==0→SAFE_MODE > unreg_mask!=0→DEGRADED > go→RUN > READY | `status_build_payload` |
| `status_flags_of(ctx)`（217） | flags 组装：SAFE_MODE/CONFIG_VALID、DEGRADED、GO_ACTIVE、NVM_ERR(cfg_err_code)、PRE_ERR、HOOK_ERR | `status_build_payload` |
| `status_go_of(ctx)`（244） | 未放行 NONE；已放行按 go_mode 返回 AUTO/MANUAL | `status_build_payload` |
| `status_miss_mask(ctx)`（253） | 汇总 `miss_cnt[pp]>=8` 为 16 位掩码 | `status_build_payload` |
| `status_build_payload(ctx, out, cap)`（266） | 写 29 B：magic、ver、cpu、state、flags、go、bpUsed（registered_mask 置位数）、bpLimit（`bp_limit_eff` 否则 `init.bp_limit`）、unregMask、missMask、bootSeq、cfg.seq、cycle_counter、txDrop、crc(前27B)。容量不足返回 0 | `task_send_status`、`cmd_reply_status` → `crc16_ccitt` |
| `proto_encode_tx_frame(out, cap, pkt_seq, group, flags, slots, count)`（306） | 写 head(2)+pkt_seq(2)+group(1)+flags(1)+count 个 u32 槽+校验(2)：`SIT_TX_CHECKSUM_MODE==1` 用 CRC16(覆盖 group/flags/slots 即偏移 6 起)，否则取 `proto_xor32` 低 16 位；count≤14；返回总长（6+4*count+2） | `tx_build_frame` |

> `sitdbg_proto.h` 里的 `status_build_payload` 返回 29，而 0x14 命令总帧长 = 26 + 29 = 55 B；0x13 总帧长 = 26 + 12 = 38 B；TxFrame 最大 6+56+2=64 B。

### 4.14 `trace.c`（82 行）

| 函数（行） | 含义 | 调用者 → 被调用 |
|---|---|---|
| `sitdbg_build_tag()`（19） | 返回内核版本串 `"sitdbg 19a-3 " __DATE__ " " __TIME__`（证明不是空壳；每次编译变化） | `sitdbg_get_snapshot`、宿主日志 |
| `sitdbg_get_snapshot(ctx, out)`（24） | 清零 out 后把 diag/R1/disp/cfg 的只读计数拷贝成快照，并复制 build_tag；不修改 ctx | 宿主 UI、单测 |
| `trace_log_throttled(ctx, key, msg)`（67） | `key<32` 时按位图 `diag.log_mask` 只输出一次；`key>=32` 不记位；统一以 WARN 级别 `plat_log`；只在任务/上电上下文调用 | `sitdbg_early_init`（GSE/空配置/manual 告警） |

### 4.15 平台层：`platform.h` 与两套适配层

#### 4.15.1 31 个通用平台接口

| 组 | 函数 | 说明 |
|---|---|---|
| 内存(3) | `plat_mem_read`、`plat_mem_write`、`plat_mem_premap_range` | 1..4 B 读写；返回“主机原生值”；预映射必须在钩子路径之前完成 |
| 断点(8) | `plat_dbgreg_count`、`set_addr`、`enable`、`readback`、`hook_disable_all`、`hook_install`、`hook_advance_beyond_bp`、`exc_get_pc` | 资源/回调/越指令/取 PC；`plat_hook_install` 额外收 `(fn, ctx)` 以便回调回指实例 |
| 时间/屏障/临界(6) | `plat_time_us`、`plat_wait_short`、`plat_dmb`、`plat_isb`、`plat_enter_critical`、`plat_exit_critical` | 时间只用于差值；临界区接口存在但核心**目前未调用** |
| NVM(5) | `plat_nvm_read_slot`、`erase_slot`、`write_slot`、`commit_slot`、`inc_boot_seq` | 字节透明；16 B 槽头由内核负责 |
| 网络(2) | `plat_udp_send`、`plat_udp_recv` | 非阻塞；不在钩子路径用 |
| 杂项(7) | `plat_di_gse`、`plat_hook_trace_enter/exit`、`plat_test_pre_delay`、`plat_log`、`plat_panic`、`plat_fault_latch` | `plat_fault_latch` 仅 `hook.c` 未知命中调用；`plat_panic` 核心未调用；trace/pre_delay 是 PC 测试用 |

#### 4.15.2 PC 适配层（`platform/pc/plat_pc.c`）

| 机制 | 要点 |
|---|---|
| 8 槽表 `g_slot[8]` | 槽 0 = 保留测试槽（`plat_user==NULL`），自包含：大端页内存表（64 页×4 KB）、内存版 A/B NVM、捕获 TX、模拟断点通道 5 个、时间由 QPC 提供；槽 1..7 = 实例槽，由 `plat_pc_bind(user, ops)` 绑定，最多 7 个实例（仿真实际 6 个 CPU） |
| `plat_pc_bind/unbind` | 绑定/解绑；重绑时清断点/钩子/违禁计数但保留 `dbg_count`；解锁后重写 `host` 防止并发看到半初始化；`plat_pc_slot_used` 查已用槽数 |
| 宿主桥 `plat_pc_host_t`（14 回调） | `mem_read/mem_write/mem_premap`、`nvm_read/erase/write/commit/boot_seq`、`udp_send/udp_recv`、`log`、`fault_latch`、`test_pre_delay`、`di_gse`。实例槽的所有副作用转给宿主；回调为 NULL 时相应操作按失败/默认处理（如 `mem_read==NULL` 按未映射失败，绝不伪造成功） |
| 测试接缝（只作用槽 0） | `plat_pc_reset_all`、`set_dbgreg_count`、`dbgreg_written/enabled`、`set_nvm/clear_nvm`、`log_count`、`last_tx`、`premap_fail`、`hook_violations(_ex)`、`plat_pc_is_addr_enabled`（仿真宿主用它按硬件断点使能态门控回调）、`plat_pc_set_dbgreg_count_ex` |
| 钩子违禁监测 | 用 Windows TLS 存 `hook_depth`：`plat_hook_trace_enter/exit` 增减；在钩子深度>0 时若调用 `plat_wait_short`/临界区/NVM/网络/日志等会 `hook_violations++`；平台层记录用 |
| PC 字节序 | 成员按**大端**语义存储/返回（`plat_mem_read` 逐字节 `v=(v<<8)|b`），对齐仿真目标机大端；这是 `TsMemory` 仿真约定，不是协议规则 |

> `UMSim_Convert/TargetSim/TsInstance.cpp` 侧配套：`makeCoreHostOps()` 填 14 回调；`corePowerOn()` 做内存复位 → 打开 `<nvmDir>_core` → `plat_pc_bind` → 填 `init_cfg`（cpu_id/bp_limit≤5/cycle_us/spin_ms/wait_budget_ms/local_points）→ `sitdbg_early_init` → 发布快照 → 起独立线程；`coreCycle()` 里 `m_law.step(..., true)`（`fireHooks` 恒真）→ 同线程模式调 `sitdbg_task_poll`；`handleDatagram()` 先 `sitdbg_is_core_cmd` 分类：非核心命令走旧宿主（0x08/0x09/0x10/0x11 由宿主应答），核心命令入 RX 队列或直调 `sitdbg_on_udp_rx`；钩子回调 `pointHookThunk` 先检查 `disp.pp[pp].registered` 与 `plat_pc_is_addr_enabled`，再调 `sitdbg_hook_entry_pc`。这些是**仿真宿主**的职责，天脉上由飞控方集成层承担对应部分（核心自身不依赖它们）。

#### 4.15.3 天脉适配层（`platform/tianmai/plat_tm.c`）

| 组 | 实现方式 | 是否需要 `tm_*` |
|---|---|---|
| 内存(3) | `volatile` 指针直访：对齐的 1/2/4 B 一次原生访问；非对齐或宽度 3 走逐字节回退，字节序用运行时 `tm_little_endian()`（读 `uint16_t=1` 的首字节）判断；`premap` 只做参数/回绕检查，空操作 | 否（自带实现，无 OS 头） |
| 断点(8) | 全部转发：`tm_dbg_channel_count/set_addr/enable/readback/disable_all/install/advance_beyond_bp`、`tm_exc_get_pc`；`plat_dbgreg_count` 把通道数钳到 ≤16 | 是（8） |
| 时间/临界/屏障(6) | 转发 `tm_time_us`、`tm_sleep_ms`、`tm_critical_enter/exit`、`tm_barrier_dmb/isb` | 是（6） |
| NVM(5) | 转发 `tm_nvm_read/erase/write/commit`、`tm_nvm_boot_seq` | 是（5） |
| 网络(2) | 转发 `tm_udp_send/recv` | 是（2） |
| 杂项 | `plat_di_gse` 恒 1（方案 2.6.1 暂不引入 GSE）；`plat_hook_trace_enter/exit`、`plat_test_pre_delay` 空操作；`plat_log`→`tm_log`；`plat_panic`→`tm_panic`；`plat_fault_latch`→`tm_halt` | 是（3：log/panic/halt） |

合计 24 个 `tm_*` = 时间 2 + 临界 2 + 屏障 2 + NVM 5 + 网络 2 + 断点 8 + 故障 1 + 日志 2。
`plat_tm.c` 设计纪律：不 `#include` 任何 OS 头；不缓存 `hook_fn/ctx`（直接转发由端口保存）；**零文件级可变状态**（天脉只有一个实例，不照搬 PC 多槽）。

---

## 5. 四张调用关系总图

### 5.1 上电（`sitdbg_early_init`）

```
宿主/app_entry
  └─ sitdbg_early_init(ctx, &ic)
       ├─ plat_nvm_inc_boot_seq(user,&boot)                  → boot_seq
       ├─ plat_di_gse(user) == 0 ? ──► ex_init_area + SAFE_MODE + E_NOCFG（不读 NVM、不登记、不使能）
       ├─ nvm_load_best(ctx)
       │    ├─ plat_nvm_read_slot(0/1) → hdr_read → cfg_parse_blob
       │    │      └─ cfg_parse_payload → cfg_validate_all
       │    └─ 重读胜出槽 → cfg_parse_blob
       ├─ ex_init_area(ctx)（保存 boot/pick/gen 后清 R0~R5 + diag）
       ├─ loaded==0 ? → SAFE_MODE + E_NOCFG
       ├─ 四类计数全 0 ? → 主动空配置：SAFE_MODE + OK（保留 seq，可收下一轮 0x12）
       ├─ early_premap_all → plat_mem_premap_range（逐条 sample/write/wave）
       ├─ early_reg_breakpoints
       │    ├─ 意图 entry/exit = 使能点 min/max pp
       │    ├─ 排序：意图 entry/exit 先 → 其余 prio 降序/pp_id 升序
       │    ├─ 每点 early_local_addr + early_point_addr 比对（不符 addr_mismatch）
       │    ├─ limit = ic.bp_limit ?: plat_dbgreg_count()
       │    ├─ early_register_one → plat_dbgreg_set_addr → plat_dbgreg_readback
       │    └─ 算 unreg_mask → early_bind_entry_exit
       ├─ cfg_build_dispatch_table（只收已注册点动作 + duty_mask）
       ├─ cfg_build_group_table（max_end/group_cnt/group[]/slot_map）
       ├─ wave_init_slots（R4 清零 + 各波槽 dir=Q16_ONE）
       ├─（go_mode==0 && auto_go_cycle==0 && gse）→ go_released=1
       ├─ pre_segment(ctx, 1, go_released)
       │    ├─ calc_expected_mask(ctx,1)
       │    ├─ reads: WR_IDLE→ACTIVE（读 shadow/target）；WR_ACTIVE→DONE（恢复 shadow）
       │    ├─ waves: IDLE→wave_slot_prepare→dmb→ARMED
       │    └─ plat_test_pre_delay → 迟到检查（cycle_counter>=k → pre_err++）
       └─ plat_dmb → plat_hook_install(early_hook_trampoline,ctx)
            ├─ failure → 关通道/清登记/重建表/FAULT → E_IO
            ├─ early_enable_all：逐通道 plat_dbgreg_enable + readback 校验
            │    └─ 若降级：重绑/重建表/重算 expected_mask → dmb
            └─ plat_isb → state=RUN / WAIT_GO
```

### 5.2 每一拍：控制律上下文（钩子）与调试任务

```
控制律线程                              调试任务 sitdbg_task_poll()
  │ 取指到 PP0（entry）                    │ udp_pump(8) → cmd_dispatch → 0x13/0x14 等
  ▼                                        │ status_periodic_tick()（按 1s）
sitdbg_hook_entry_pc/exc                   │ check_beat():
  → hook_dispatch(pp)                      │   done!=0 && counter!=self → r=1/2（k）
     ├─ trace_enter                        │   无新拍且超预算 → missed_cycles++
     ├─ pp==entry: done=0,dmb,bitmap=0,counter++  │  否则 return 0
     ├─ k=counter                          │ r==2 → skipped += (k-self-1)
     ├─ go_released==0 → blocked++ 跳尾   │ GO 已放行?
     ├─ on_trigger(pp,k) 不满足 → 跳尾    │   ├─ post_segment(k)
     ├─ run_actions(pp,k)                  │   │    ├─ ex_read_multi(group) → mirror
     │   ├─ WRITE: do_write → plat_mem_write │   │   └─ incomplete 判定 → frame_flags
     │   ├─ INJECT: do_inject → 波/软浮点/写 │   ├─ tx_build_frame → proto_encode_tx_frame
     │   └─ SAMPLE: do_sample → R2        │   ├─ tx_send_raw → plat_udp_send
     ├─ 成功: bitmap|=1<<pp, hook_calls++  │   └─ update_miss_and_degrade（8 次降级）
     ├─ pp==exit: dmb,done=1               │ 否则 task_send_status
     └─ trace_exit                         │ next_go=go_should_release(k)
  （exc 入口再 plat_hook_advance_beyond_bp）│ pre_segment(k+1,next_go)
                                           │ 若 next_go && !go_released: dmb → go_released=1
                                           │ self_cycle=k; task_sync_r1_flags()
```

### 5.3 0x12 下发（单实例）

```
udp_pump → sitdbg_on_udp_rx → cmd_dispatch(0x12)
  → cfg_on_fragment(payload)
       ├─ 校验 16B 分片头 + 片 CRC
       ├─ 首片/超时/总长变化 → cfg_recv_reset
       ├─ memcpy → frag_rx.buf[off]; recv_mask|=bit
       ├─ 未收齐 → ack.result=OK（frag_idx=当前片）
       └─ 收齐：
            ├─ 整包 CRC/seq → 命中 ack_cache? → 返回缓存（不写 Flash）
            ├─ cfg_gate_open? 否 → BUSY
            ├─ cfg_backup=cfg → cfg_parse_blob(草稿) → cfg=cfg_backup（无论成败）
            ├─ 草稿失败 → result=VER/CRC
            └─ nvm_commit_blob:
                 ├─ target = (nvm_pick==1)?B:A
                 ├─ [16B头 gen+1][blob] → nvm_stage
                 ├─ plat_nvm_erase_slot → plat_nvm_write_slot
                 ├─ plat_nvm_read_slot → memcmp 校验
                 └─ plat_nvm_commit_slot → OK（更新 diag.nvm_gen；成功后写 ack_cache）
  → cmd_reply_ack(0x44AA/0x13, 12B)
```

### 5.4 其他命令的分流

```
串口/网络收到 0x33AA 帧
  ├─ 宿主线程（仿真：TsInstance::handleDatagram）
  │    ├─ sitdbg_is_core_cmd(raw,len)
  │    │    ├─ -1：非法帧（宿主丢弃/计 parseErrors）
  │    │    ├─  0：上位机命令（0x07/0x08/0x09/0x10/0x11）→ 宿主自答
  │    │    └─  1：核心命令（0x01..0x06/0x12/0x14 及未知）→ 交核心
  │    └─ 独立线程模式入 RX 环；同线程直调 sitdbg_on_udp_rx
  └─ 核心 udp_pump → cmd_dispatch
       ├─ 0x01 → sitdbg_cmd_go + "OK"
       ├─ 0x02/0x03/0x04 → 只回 "OK"（废弃兼容）
       ├─ 0x05/0x06 → "UNSUPPORTED"
       ├─ 0x12 → cfg_on_fragment → 0x13 CfgAck
       ├─ 0x14 → mode 设置 → status_build_payload → 0x14 状态
       ├─ 0x07/0x08/0x09/0x10/0x11 → 返回 1（放行，不发送）
       └─ 其他 → rx_unknown++ + "UNSUPPORTED"
```

---

## 6. 十条关键不变量（讲课时最容易被追问）

| # | 不变量 | 代码落点 | 违反后果 |
|---:|---|---|---|
| 1 | `sitdbg_early_init` 必须早于控制律任务运行 | 宿主/app_entry；`early_init.c` | 登记到一半被断点命中，读到空分发表/空 R3 |
| 2 | 断点最后一步才使能（先 install 再 enable） | `early_init.c:432-461` | 首拍写 0、首拍 `INCOMPLETE` |
| 3 | R1 字段单写者：counter/done 仅 entry/exit；bitmap 入口清动作置；flags 仅任务写 | `hook.c`、`task.c` | 半新半旧位图、flags 丢位 |
| 4 | 钩子路径零分配/零 I/O/零锁等待/零日志 | `hook.c`、`action.c`、`wave.c` | 异常上下文卡死/破坏实时性 |
| 5 | 多字交换用 seqlock：写方不等，读方以奇数/变化丢弃本拍 | `exchange.c:68-146` | `SEQLOCK_DROP`、偶发旧值/半新值 |
| 6 | GO 开闸顺序：先 `pre` 装 R3/R4 → `dmb` → 写 `go_released` | `task_poll`、`cmd_go` | 首拍把 0 写进控制律变量（Q-48） |
| 7 | `pre(k+1)` 必须早于控制律第 k+1 拍 | 任务时序 | R3/R4 未装；`pre_err`/错写 |
| 8 | 0x12 只写非活动槽、运行中 cfg 不被修改（草稿校验后恢复） | `cfg_recv.c:201-204`、`nvm.c:207` | 半程配置生效/变砖 |
| 9 | 任何格式错误整块拒绝 → SAFE_MODE；cpuId 不符只过滤计数不算错误 | `cfg_parse_blob`、`early_init` | 部分接受导致半套配置运行 |
| 10 | 未知命中（pp<0）：关全部通道 + FAULT + 不越指令不猜跳 | `hook.c:135-145` | 改错控制律执行流、无限重入 |

---

## 7. 天脉移植方案（按顺序做）

### 7.1 当前缺口一句话

`shared/sitdbg/platform/tianmai/plat_tm.c` 已经是完整适配层，只缺 `tm_port.h` 里 24 个符号的实现。`PORT_REQUIREMENTS.md` 已把 24 个符号变成 9 组可向飞控方口头确认的问题；`build/Makefile` 的 `check-port` 目标就是 `nm -u plat_tm.o | grep tm_`，当前恰好 **24 个未定义符号**。

### 7.2 上机必须改的三处（只改这三处控制律工程）

| # | 在哪 | 改什么 | 规模 |
|---:|---|---|---|
| 1 | 控制律工程构建脚本 | 链接 `libsitdbg.a`，include 路径加 `shared/sitdbg/include`、`shared/sitdbg/platform`、`shared/proto` | 约 2 行 |
| 2 | 控制律源码的 5 个程序点 | 各插一行 `PP_HIT(n)`（天脉侧宏由双方定展开形态，见 §7.4） | 5 行 |
| 3 | 映像入口 / 任务创建处 | 填 `sitdbg_init_cfg_t`、调用 `sitdbg_early_init`、创建控制律任务后创建调试任务（或周期末尾调 `sitdbg_task_poll`） | 约 10 行 |

另外：工程里放一个静态 `sitdbg_ctx_t g_ctx;` 在 `.bss`（约 93.5 KB，报资源按 **96 KB** 预留），不新增分区/不改调度器/不改控制律算法。

### 7.3 接线伪代码（与 TS19d §2.4 一致）

```c
static sitdbg_ctx_t g_ctx;                 /* .bss，零 malloc */

void app_entry(void)
{
    sitdbg_init_cfg_t ic;
    memset(&ic, 0, sizeof(ic));
    ic.plat_user      = NULL;              /* 天脉只有一个实例 */
    ic.cpu_id         = BOARD_CPU_ID;      /* 从硬件/配置取，待确认 */
    ic.bp_limit       = 5;                 /* 或 0 让平台查询、或按飞控方答复 */
    ic.cycle_us       = CONTROL_PERIOD_US; /* 如 10000 */
    ic.spin_ms        = 1;
    ic.wait_budget_ms = 2 * (CONTROL_PERIOD_US / 1000);
    ic.local_point_cnt = 5;
    /* ic.local_points[] = PP0..PP4 的指令地址（来自 ELF/链接符号/地址表） */
    ic.allow_cfg_in_run = 0;               /* 真机默认严格（RUN 中 0x12 回 BUSY） */

    sitdbg_early_init(&g_ctx, &ic);        /* 七步，必须在本行之后才创建控制律任务 */

    create_control_law_task();             /* 之后断点立刻开始命中 */
    create_debug_task(sitdbg_task_main);   /* 优先级低于控制律；或同线程在周期末 poll */
}
```

如果飞控方没有“独立调试任务”能力：在控制律每周期末尾调 `sitdbg_task_poll(&g_ctx)` 也可以跑（同线程模型）；但这样 `check_beat` 永远晚于控制律、独立任务形态的迟到检测失效，属于方案降级，要显式记录。

### 7.4 `PP_HIT(n)` 宏要问清楚（二选一）

| 展开 | 程序点身份 | 可用的越指令策略 | 代价 |
|---|---|---|---|
| 空（原文默认） | 落在下一条业务指令上 → `business_insn` | 只能 `single_step_rearm` / `os_managed`（不能 `nop_skip`，否则少执行一步） | 每命中多一次异常；地址需人工维护（换版本会漂） |
| 一条 NOP 带标号（推荐） | 真正的 `nop_anchor` | 可用最省的 `nop_skip`（改现场 PC 越过） | 每点 4 字节 + 每拍 5 条空指令（纳秒级） |

GCC 系示意：`#define PP_HIT(n) __asm__ __volatile__("PP" #n ": nop" ::: "memory")`；具体语法以飞控方工具链为准。若选 NOP 锚点，`PlatformProfile.xml` 的 `insnKind` 保持 `nop_anchor` 才有意义；若选空展开，上位机配置里的 `insnKind`/`ResumeStrategy` 要相应改。

### 7.5 24 个 `tm_*` 的实现顺序与交付判据

严格按 `PORT_REQUIREMENTS.md` §三：

1. 在独立端口文件（如 `tm_port_impl.c`）实现 24 个 `tm_*`；OS 头只允许出现在这个文件里；`plat_tm.c`/核心都不得包含 OS 头。
2. 先别急着去掉 `-DSITDBG_TM_STRICT_PORT`（保留时编译会故意 `#error`，防“空端口+空实现”被误链进映像）。
3. 运行 `mingw32-make -C shared/sitdbg/build check-port`，确认 `tm_* undefined` 为 **0**；同时 `syntax`（`-DSITDBG_PLATFORM_TIANMAI -fsyntax-only`）0 告警、`scan` 无 Qt/STL/malloc/stdio/math。
4. 行为自测：`test-tm-port` 应 **68/68**（这是 PC 上对 `plat_tm.c` 的实际执行，覆盖对齐/非对齐/宽度 3/字节序/断点转发/NVM 参数检查/UDP/日志等；不要删）。
5. 目标机第一次上机只跑 `early_init`：不使能断点，验证 NVM 读、配置解析、`boot_seq`、启动日志 build_tag。
6. 再打开 `plat_dbgreg_*`：验证“写地址 → 回读 → 使能 → 回读校验”。
7. 最后接 `tm_dbg_install`，用 `PP_HIT(0)` 单点验证回调确实被调用（这一步不过，后面都不必谈）。
8. 全部通过后再去掉 `SITDBG_TM_STRICT_PORT`，重新出 `libsitdbg.a` 上机。

**最小端口模板**在 `PORT_REQUIREMENTS.md` §四（24 个函数体全返回失败/0，仅用于先把链接打通，逐条替换为真实实现）。

### 7.6 线程模型与三条时序约束

| 模型 | 谁跑 `sitdbg_task_poll` | 天脉上对应 | 备注 |
|---|---|---|---|
| 同线程 | 控制律线程每周期末尾 | 周期末尾调一次 `sitdbg_task_poll` | 能跑，但无法区分“控制律卡死”和“断电”，且 `pre` 迟到路径测不出 |
| 独立任务（目标形态） | 独立低优先级 OS 任务 `sitdbg_task_main` | 飞控方创建任务 | 能报“很久没有新拍”；与仿真 `--debug-task-thread` 同构 |
| OS 调试框架托管 | OS 框架 | 若 OS 有调试任务 | 取决于飞控方能力 |

硬约束（违反即静默错值）：
1. `pre(k+1)` 必须早于控制律第 `k+1` 拍（否则 R3 目标 0 被写进控制律）。
2. 开闸必须在 `pre` 之后 + `dmb` 之后。
3. `post(k)` 的 `expected_mask` 必须属于第 `k` 拍（迟到唤醒时 `post_segment` 会按 `k` 重算，但仍要保证心跳与拍号一致）。

### 7.7 端口里不该做的事

- 不把 PC 的 `plat_pc.c`、多实例槽表、TLS 违禁检测、`Ts*` 类搬进目标机；天脉只有一个实例，`plat_user` 恒 NULL。
- 不在钩子路径调用 OS 服务/网络/NVM/日志/锁；核心已经保证只调 `plat_mem_*`、`plat_dmb`、`plat_hook_trace_*`、`plat_hook_advance_beyond_bp`、`plat_fault_latch`，端口实现这些函数时也不要偷偷做耗时操作。
- 不在 `plat_tm.c` 或端口里加文件级可变状态（这是 2026-12-01 六实例串配置 P0 的教训；目标机单实例也不重演）。
- 不猜字节序/对齐/异常帧布局：写进端口实现前先拿飞控方事实；解释器里的运行时字节序探测只是兜底，不是“可以不问”。

---

## 8. 甲方回复后的修改位置总表

> 用法：拿到回复先在本表找到对应行 → 改“落点” → 跑该行“验证” → 更新 `TS19c`/`TS19d` 记录。标注「改端口」的只动 `tm_port_impl.c`（或 `plat_tm.c` 对应的 `tm_*` 封装）；标注「改核心」的才是动 `shared/sitdbg/src|include` 或 `shared/proto`。

### 8.1 天脉询问单 9 组 / 24 个 `tm_*`

| 组 | 甲方答复 | 落点（文件:函数） | 具体改法 | 改哪层 |
|---|---|---|---|---|
| **0-a** 能否在控制律任务创建前初始化 | 能（有窗口） | 集成入口 `app_entry`（不在 shared）；`early_init.c:sitdbg_early_init` 不动 | 按 §7.3 顺序调用；`init.local_points` 填 5 点 | 集成层 |
| | 不能（只能运行后初始化） | `early_init.c:sitdbg_early_init` + 集成层；可能需 OS 挂起任务/关断点窗口 | 在“关断控制律任务/禁止断点”的窗口里调 `early_init`；否则方案失效（登记到一半会被命中），不得用加锁糊弄 | 集成层（可能改启动流程） |
| **0-b** 调试任务是否独立 OS 任务 | 能 | `task.c:sitdbg_task_main`（任务入口）、`task.c:sitdbg_task_init/poll`；集成层创建任务 | 创建低优先级任务跑 `sitdbg_task_main(&g_ctx)`；栈按调用深度预留（钩子最坏链路约 250~430 B + 任务栈自身） | 集成层 |
| | 不能（只能塞进控制律周期） | `task.c:sitdbg_task_poll` 已在同线程宿主验证；`task.c:check_beat` 语义保留 | 每周期末调一次 `sitdbg_task_poll`；不再要求 `entry/exit` 独立任务价值，但 PP0/PP4 仍保留（心跳/拍号） | 集成层 |
| **0-c** 异常处理程序上下文/栈 | 独立异常栈 / 被中断任务栈 | `tm_port.h:tm_dbg_install` 实现；`plat_tm.c:plat_hook_install` 不动 | 若用被中断任务栈，核实控制律任务栈余量 ≥ 最坏回调约 250~430 B；不满足则先扩栈或在端口限定回调路径 | 改端口 |
| **1-a** 断点通道数 | 给数字 n | `tm_dbg_channel_count`（端口）；`plat_tm.c:plat_dbgreg_count`（自动钳 ≤16）；`early_init.c:early_reg_breakpoints` 的 `limit`；`init_cfg.bp_limit`（app_entry 填） | n≥5 按 5 点；n<5 需减点或把多动作挤到同点（改程序点布局/上位机配置）；n>5 核心支持到 16 但本版不扩点 | 改端口/集成配置；n<5 需方案调整 |
| **1-b** 未使能能否回读地址 | 支持 | `tm_dbg_readback` 直接读硬件；`early_init.c:early_register_one/early_enable_all` 不动 | 按现状“写地址→回读→最后统一使能” | 改端口 |
| | 不支持 | 方案 A（推荐）：端口 `tm_dbg_set_addr` 记 shadow，`tm_dbg_readback` 返回 shadow，硬件使能时再真正写；核心零改动。方案 B：改 `early_init.c:early_register_one` 不再回读、把 `plat_hook_install` 提前、改 `early_enable_all` 顺序为“写地址+使能+回读（若使能后可回读）”，要重审七步顺序 | 选 A 仅改端口；选 B 改核心并重跑单测/差分（七步顺序约束） | 改端口（A）/改核心（B） |
| **1-c** 能否注册断点异常处理程序 | 能（OS API 或向量表） | `tm_dbg_install(fn,ctx)` 实现；`plat_tm.c:plat_hook_install` 转发；`early_init.c` 第 7 步调用 | 注册 `early_hook_trampoline` 或 OS 要求的形式；回调时把 `fn(ctx, frame)` 调起来；保存 `fn/ctx` 在端口内 | 改端口 |
| | 不能 | 无替代核心路径 | 整个钩子方案不成立，只能退化为“固定时刻轮询变量/软件断点”（精度与能力降级，需重新评审） | 方案级变更 |
| **1-d** 命中后如何越过指令 | `nop_skip`（要求 NOP 锚点） | `tm_dbg_advance_beyond_bp(frame,ch)` 实现（改现场 PC 到下一条指令）；`PP_HIT` 宏展开为 NOP（见 §7.4）；`hook.c:sitdbg_hook_entry_exc` 已传 `frame/ch` | 仅端口 + 控制律插桩宏；若点是业务指令，`nop_skip` 会少执行一步（上位机有 `RESUME_INSNKIND_CONFLICT` 门禁） | 改端口 + 插桩宏 |
| | `single_step_rearm` | 同上 `tm_dbg_advance_beyond_bp` + 端口的单步/重武装状态机；`hook.c` 不动 | 命中后“关通道→单步→再陷入→重装使能”在端口/异常处理内闭环；每次命中 2 次陷入 | 改端口 |
| | `suppress_once`（一次性抑制位） | `tm_dbg_advance_beyond_bp` 置抑制位返回；`hook.c` 不动 | 仅端口；不需单步/NOP；每命中 1 次 | 改端口 |
| | `disable_until_beat_end`（需异常内可关/开通道） | **改核心**：`hook.c:hook_dispatch` 命中动作后关自身通道、入口点重武装上一拍被抑制通道；`cmd.c:sitdbg_cmd_go`/`sitdbg_cmd_soft_reset` 补重武装；若要求首末点必每拍命中，需在 `cfg_parse.c:cfg_validate_all` 增加首/末使能点 `trigger_cycle<=1` 校验（现版本按 Q-37 已解耦，未强制） | 建议优先选 `nop_skip` 或 `suppress_once`，避免动核心；若只能走此路，另立变更记录并补 `hook_calls[i]==cycles` 判据 | 改端口 + 改核心 |
| | `os_managed` | `tm_dbg_advance_beyond_bp` 空操作/由 OS 框架做；`tm_dbg_install` 按 OS 框架接入 | 仅端口；确认 OS 确实会“跳过并继续” | 改端口 |
| **1-e** 异常帧 PC 字段/偏移 | 给出字段（如 `frame->pc`） | `tm_exc_get_pc(frame)` 实现；`hook.c:pp_from_pc` 使用；`plat_tm.c:plat_exc_get_pc` 转发 | 仅端口；先核对 `pp_from_pc` 拿到的 pc 与 `init.local_points` 是同一地址空间/同宽 32 位 | 改端口 |
| **2-a** NVM A/B 基址/容量/粒度 | 给出两块各 ≥ 8 KB（建议 32 KB） | `tm_nvm_read/erase/write/commit` 实现；若容量 < 8208 改 `proto_def.h:SIT_CFG_MAX_LEN`（联动 ctx 的 `nvm_stage/nvm_check/cfg_backup` 尺寸、上位机编译器） | 擦除粒度大时端口做读-改-写（保留同扇区其他数据）；基址放 ROM 常量；写粒度不同在端口拼装 | 改端口；容量变改核心/协议 |
| **2-b** 是否有 commit 语义 | 有独立提交 | `tm_nvm_commit` 实现真实提交；`nvm.c:nvm_commit_blob` 调用 | 仅端口 | 改端口 |
| | 写即生效 | `tm_nvm_commit` 直接返回 0（或仅做状态检查）；`nvm.c` 仍按回读校验后才返回 OK | 仅端口；注意 `nvm_commit_blob` 在 commit 前已回读逐字节比对，安全性仍成立 | 改端口 |
| **2-c** 上电计数放哪 | 独立 4 B 区/备份寄存器 | `tm_nvm_boot_seq(out)` 实现（读旧值→+1→写回→返回）；`early_init.c` 每次都调 | 仅端口；要保证掉电保持且不随配置擦除丢失 | 改端口 |
| **2-d** 完全没有 NVM | 无 | `tm_nvm_*` 可退化为 RAM/文件系统；但掉电丢配置；`early_init.c` 无有效配置分支已兜底 SAFE_MODE | 必须在上位机/交付说明里明确“不支持两次上电生效/下电丢配置”；若用文件系统，需在启动早期可读写 | 方案降级 |
| **3-a** 能否发/收 UDP 组播 | 能（给接口） | `tm_udp_send/recv` 实现；`cmd.c:udp_pump` 要求 `recv` 返回 >0 字节数、0 无帧、<0 错误；缓冲 ≥1442（代码为 1600） | 绑定 `225.0.1.7` + `20001+cpu_id`，显式 join 组播；发送组播；非阻塞 | 改端口 |
| | 只能单播 | `tm_udp_send/recv` 按单播实现；但**上位机网络层按组播实现**，需双方改上位机/配置 | 核心继续用 `plat_udp_*`，不改核心；记录为联调变更 | 改端口 + 上位机 |
| | 单帧上限 < 1442 | 改 `cfg_recv.c` 分片载荷/`proto_def.h:SIT_FRAG_PAYLOAD_MAX`、`SIT_CFG_FRAME_MAX_PAYLOAD`、上位机分片大小；`cmd.c:SITDBG_RX_FRAME_MAX` 本地 1600 可保持 | 这是协议级变更（分片头+分片大小+上限常量），需两端同改 | 改核心 + 上位机 |
| **4** 时间时基 | 微秒（回绕约 71.6 分钟） | `tm_time_us` 直接实现；`task.c:check_beat/status_periodic_tick`、`cfg_recv.c` 超时、`early_init` 的 pre 迟到均按无符号差值 | 仅端口；确保只做差值，不用绝对值比较 | 改端口 |
| | 只有毫秒/tick | `tm_time_us` 内部换算成微秒（ms×1000；tick÷频率×1e6） | 仅端口；若分辨率不够，把 `ic.wait_budget_ms` 调大到 2 个周期仍可运行；记录精度 | 改端口 + 集成参数 |
| **5** 临界区/屏障 | 提供关中断或关调度 | `tm_critical_enter/exit` 实现（但核心目前不调用）；`tm_barrier_dmb/isb` 实现 | 临界区按接口实现即可；屏障必须真实可用（编译器+架构） | 改端口 |
| | 没有临界区接口 | 核心不依赖（`plat_enter_critical` 无调用点）；保留空实现或编译器屏障 | 不改核心；在文档中说明 seqlock 已替代 | 不改核心 |
| | 屏障只能编译器屏障 | `tm_barrier_dmb/isb` 用 `__asm__ __volatile__("" ::: "memory")`；单核场景可接受 | 仅端口；若多核/乱序访存需硬件屏障 | 改端口 |
| **6-a** 故障：停机还是复位 | 停机并保留现场 | `tm_halt(code)` 实现停机循环/看门狗处理；`plat_tm.c:plat_fault_latch` 调它；`hook.c:135-145` 调用点不变 | 仅端口 | 改端口 |
| | 希望复位 | 改 `plat_tm.c:plat_fault_latch` 或 `tm_halt` 实现为触发复位；注意 `hook.c` 期望它“不返回” | 仅端口；复位前尽量留下故障码（日志/寄存器） | 改端口 |
| **6-b** 日志/调试通道 | 给出 `tm_log` 接口 | `tm_log(level,msg)` 实现；`plat_tm.c:plat_log` 转发；`trace.c:trace_log_throttled` 只在上电/任务上下文调 | 仅端口；不要从钩子打印 | 改端口 |
| | 无日志通道 | `tm_log` 空操作；`tm_panic` 按停机处理 | 不影响上机运行，但现场可观测性降级（保留状态帧/故障码） | 改端口 |
| **7** 字节序/未对齐 | 大端或小端；未对齐允许或异常 | `plat_tm.c` 的 `plat_mem_read/write` 已按运行时 `tm_little_endian()` 处理原生值 + 对齐快路径 + 逐字节回退 | 若明确是大端：可保留运行时探测（无害）或简化为常量；若未对齐会异常：现有字节回退路径已避开未对齐原生访问；无需改核心 | 改端口（可选优化） |
| **8** 工具链/集成 | 给 CC/AR/CFLAGS | `shared/sitdbg/build/Makefile` 命令行覆盖 `CC=`/`AR=`/`CFLAGS=`；`CORE_SRC` 显式 14 个 + `plat_tm.c` + `crc16.c` | 交叉编译出 `libsitdbg.a`；若不允许静态库，改成把 `.c` 加进工程（同样 16 个文件）；去掉 `-DSITDBG_TM_STRICT_PORT` 前先过 check-port | 构建脚本 |
| **8-b** `PP_HIT(n)` 展开 | NOP 锚点 / 空 | 由集成方新增头文件（或工程宏）定义；控制律 5 处使用；与 `PlatformProfile.xml` 的 `insnKind/ResumeStrategy` 对齐 | NOP：`nop_anchor` + `nop_skip`；空：`business_insn` + `single_step_rearm`/`os_managed` | 控制律侧宏 + 配置 |

> 第 0 组（任务/上下文）不产生符号，但决定默认线程模型与 `early_init` 放置，优先级仍为 P0；先答“时间紧的 6 个是/否”即可判断能不能上机。

### 8.2 控制律人员 9 问（与 §8.1 的对应）

| 问题 | 对应 §8.1 | 直接落点 |
|---:|---|---|
| 1 能否创建控制律任务前初始化 | 0-a | `app_entry` + `early_init.c` |
| 2 调试任务独立 or 集成进控制律 | 0-b | `task.c:sitdbg_task_main/poll` + 集成层 |
| 3 异常处理程序跑谁的栈 | 0-c | `tm_dbg_install` 实现/栈余量 |
| 4 是否允许注册断点异常 | 1-c | `tm_dbg_install` |
| 5 命中后如何越过指令 | 1-d | `tm_dbg_advance_beyond_bp`（+可能 `hook.c`） |
| 6 两块可擦写 NVM（各 8 KB） | 2-a/2-b/2-c | `tm_nvm_*`（容量不足则 `SIT_CFG_MAX_LEN`） |
| 7 开机起算微秒时基 | 4 | `tm_time_us`/`tm_sleep_ms` |
| 8 大小端、未对齐是否异常 | 7 | `plat_tm.c` 内存读写 |
| 9 异常里能否写调试寄存器 | 1-d（尤其 `disable_until_beat_end`/`single_step`） | 端口；若只能改 trap frame 则选 `nop_skip`/`suppress_once` 且要求 NOP 锚点 |

### 8.3 甲方未回复的协议/主链项

| 项 | 状态/回复 | 落点（文件:函数） | 具体修改 |
|---|---|---|---|
| **A-1** 真程序点地址映射表 | 仍等飞控方给真值 | 核心：`sitdbg_init_cfg_t.local_points[]`（集成入口填）；PC：`UMSim_Convert/configs/TargetSim.xml` / `PlatformProfile.local-test.xml`；`early_init.c:early_local_addr/early_reg_breakpoints` | 核心代码零改动；换上真地址后核对 `registered_mask`、`addr_mismatch=0`；假地址只作本地验证，禁止上机 |
| **A-2 / S04** 0x14 状态帧字段 | 按 U40 提案已实现；若飞控方回新字段/长度 | `proto_def.h:SIT_DBG_STATUS_*`、`SIT_DBG_STATUS_LEN`；`proto_codec.c:status_build_payload`（逐字段偏移+27 B CRC）及 `status_state_of/flags_of/go_of/miss_mask`；`cmd.c` 0x14 mode；上位机解析端同步 | 字段变则同时改长度/偏移/CRC覆盖范围/上位机解析与单测；只改目标机侧会出现两端错位 |
| **A-3** 0x10/0x11 回复字段 | 未冻结；当前核心放行不答 | `cmd.c:cmd_is_host`（返回 0 放行）、`cmd_dispatch`（返回 1）；`proto_codec.c` 如要加编码；PC 侧由 `TsInstance` 应答 | 若要求目标机直接应答：在 `cmd_dispatch` 增 `case 0x10/0x11` + 编码函数 + 回复；否则维持“宿主层处理”并在集成文档写明谁答 |
| **A-4** 离散量极性 / `SIG_GSE` | 未定；当前接口存在但天脉恒 1 | `plat_tm.c:plat_di_gse`；`early_init.c:345/423`（上电旁路/初始放行）；`task.c:go_should_release`；上位机离散量极性配置 | 真机把 GSE 读进 `plat_di_gse`；若低有效在端口取反；上电 GSE 低走 SAFE_MODE 旁路是已实现分支。注意：GSE 接入前 `go_released` 上电即可能放行（R-08 安全语义） |
| **A-5** 异常判定阈值口径值 | 可配已落地（上位机 `RunParams.xml`），值仍等甲方 | 目标机核心硬编码：`cfg_recv.c:FRAG_TIMEOUT_US=5,000,000`；`task.c:SITDBG_STATUS_PERIOD_US=1,000,000`；`task.c:SITDBG_MISS_LIMIT=8`；`proto_codec.c:status_miss_mask` 里 `>=8u`；`init_cfg.wait_budget_ms`（集成入口传） | 若甲方给不同值：把上述宏改为配置字段或按甲方值改宏（`miss_mask` 的 8 必须与 `SITDBG_MISS_LIMIT` 同改）；`wait_budget_ms` 改 `ic` 即可 |
| **A-6** 多机同步口径 | 未定；本期只做异步+离线对齐 | 核心无同步协议：`task.c`、`cmd.c`、`proto_codec.c` 均按单机异步；若要求同步需新增协议/帧 | 当前代码不做；若甲方坚持同步，要新增状态机与帧类型，单独评审 |
| 0x10/0x11 已答“由目标机答” | 见 A-3 | 同上 | 同上 |
| **TxFrame 帧头** `SIT_HEAD_TX_FRAME=0xFFFF` 未冻结 | 未冻结 | `proto_def.h:SIT_HEAD_TX_FRAME`（及 `SIT_TX_HEAD_IS_FROZEN`）；`proto_codec.c:proto_encode_tx_frame` 使用；上位机收包端同改 | 只改常量一处 + 两端重编；当前 `0xFFFF` 是哨兵，不能当最终值发布 |
| **TxFrame pkt_seq 宽度 / 校验** | 未冻结 | `proto_def.h:SIT_TX_FRAME_LEN`、`SIT_TX_CHECKSUM_MODE`、`SIT_W_*`；`proto_codec.c:proto_encode_tx_frame` 已按 `SIT_TX_CHECKSUM_MODE` 分支 | 改宏 + 两端对拍帧字节（`ts19_core_test` 有帧测试） |
| **命令/CPU 字段宽度** | 默认 1 字节；若飞控方要 2 字节 | `proto_def.h:SIT_PROTO_FIELD_WIDTH_1BYTE`；`cmd.c:sitdbg_is_core_cmd/cmd_dispatch`；`proto_codec.c` 中 `SIT_W_CMD_TYPE/SIT_W_CPU_ID` 分支自动跟随 | 只改开关 + 两端重编 + 重跑帧对拍 |
| **trigger_cycle 语义** | 当前按 `((k-1)%n)==0`（k 从 1 起，n≤1 恒触发） | `proto_def.h:SIT_DBG_TRIGGER_HIT`；`hook.c:on_trigger`、`pre_post.c:calc_expected_mask`；上位机编译端引用同一宏 | 若甲方改成“第 n 拍命中一次”等，只改这一宏；注意所有触发判定共用它；改后重跑差分 |
| **GO 语义/0x01** | 当前 `autoGoCycle=0` 且 `go_mode=0` 上电即放行；`manual` 只能靠 0x01 | `early_init.c` 第 5 步；`task.c:go_should_release`；`cmd.c:sitdbg_cmd_go`/`cmd_dispatch` 0x01；配置 `goMode/autoGoCycle` | 若甲方取消自动 GO 或改 `autoGoCycle` 起算拍号，按 `task_poll` 的 `k` 口径调整；改后核验 Q-48 顺序（pre→dmb→go） |
| **0x02/0x03/0x04 停止/复位** | 当前仅回 "OK" 不动作（废弃兼容） | `cmd.c:cmd_dispatch` 的 `case SIT_CMD_STOP/RESET/RESET_AND_STOP` | 若甲方要求按命令真停/真复位：改为调 `sitdbg_cmd_soft_stop`/`sitdbg_cmd_soft_reset`（注意仿真约定与真实 DI 的差异）；若坚持走离散量则保持现状并文档声明 |
| **0x05/0x06 读写数据** | 当前回 "UNSUPPORTED" | `cmd.c:cmd_dispatch` | 若甲方要求支持旧读写命令：需新增实现（与周期回传帧重叠，先评审） |
| **0x12 运行中下发门禁** | 真机默认 `allow_cfg_in_run=0`（RUN 时回 BUSY）；仿真 U1 可开 | `cfg_recv.c:cfg_gate_open`；`init_cfg.allow_cfg_in_run`；PC `TsInstance` 取 `m_allowCfgInRun` | 真机集成入口必须传 0；若甲方要求 RUN 中可写，改传 1 并接受“仍需重上电生效”的口径；不要去掉门禁函数 |
| **0x14 周期上报周期/模式** | 当前 `status_mode=1` 后每 1000 ms；每拍未放行时也发状态 | `task.c:SITDBG_STATUS_PERIOD_US`、`status_periodic_tick`、`task_poll` 未放行分支；`cmd.c` 0x14 `mode` 解析 | 若甲方要求不同周期，改宏/加配置；0x14 mode 语义已按 0/1/2 实现 |
| **配置块 v2 结构/上限** | 现版本固定 2；满配 20.4 KB 但 `SIT_CFG_MAX_LEN=8192` | `proto_def.h:SIT_CFG_VERSION/SIT_CFG_MAX_LEN/各 MAX`；`sitdbg_cfg.h` 结构；`cfg_parse.c:cfg_parse_payload/cfg_validate_all`；上位机编译器 | 若扩大容量/加字段：协议版本升级，两端同改；注意 `sitdbg_ctx_t` 会随之增大（需重报 .bss）；若加字段到 points/samples 等，wire 解析和大端读取要同步 |
| **R3/R4 容量或布局** | R3=256 槽、R4=32 槽×48 B 已按 P-01 自拟；协议 V0.2 需同步 | `proto_def.h:SIT_R3_CAP/SIT_R4_CAP/SIT_R4_SLOT_LEN`；`sitdbg_exchange.h:write_slot_t/wave_slot_t` 及 `offsetof` 断言；上位机 | 若飞控方要求改布局：先改本两处+断言，两端重编；R4 的 `int64` 必须保持 8 字节对齐（P-01） |
| **R5 协议 5.4 字段** | 尚未建模（`uint8_t bytes[32]` 仅清零） | `sitdbg_exchange.h:sitdbg_r5_t` + 偏移断言；`proto_codec.c`（若需上报/读写） | 拿到 5.4 字段表后在此补结构体和编解码；不要凭空发明偏移 |
| **`SIT_CFG_MAX_LEN` 与采样上限** | 8192 装不下 1024 条采集（约 583 条封顶） | `proto_def.h:SIT_CFG_MAX_LEN`；`sitdbg_ctx.h` `nvm_stage/nvm_check` 自动跟随；`cfg_parse_blob` 长度校验；上位机编译器 | 若甲方给的数据规模 > 8192：提升宏并两端改；会增 `.bss`（每实例约 2×增量 + cfg_backup 增量） |
| **`sample` 类型仍允许 ARRAY/STRUCT** | 规则：整块聚合在装配层被丢弃/只允许单元素（U44） | `action.c:do_sample`（遇聚合计 `sample_bad_type` 跳过）；`cfg_parse.c:cfg_type_width_ok` 仍接受任意宽度；上位机校验器 | 若甲方要求支持整块采集：要改 `do_sample`/槽计数/上位机，当前不支持 |
| **`f64` 写回/注入** | 写回/注入只支持单槽类型；F64 只采集 | `action.c:do_inject`/`sat_i64_to_var_raw`（F64 返回 0 提示走软浮点但未实现）；`cfg_validate_all` 的 `need>1` 拒 | 若甲方要求 F64 写回/注入：需扩展 `target` 到 8 B（协议写回条目只有 4 B target）并补软双精度；协议级变更 |
| **0x13 CfgAck 结果码/字段** | 12 B 已用；`cmd_reply_ack` 手工组装（`proto_encode_cfg_ack` 未用） | `proto_def.h:SIT_CFG_ACK_*`；`cmd.c:cmd_reply_ack`；`cfg_recv.c:cfg_on_fragment` | 若甲方改字段/结果码：改常量与手工组包偏移；顺便统一调用 `proto_encode_cfg_ack` 避免两套 |
| **`SIT_PROTO_BIG_ENDIAN` 若甲方改小端** | 当前协议常量声明大端，所有编码逐字节大端 | `proto_def.h`；`cfg_parse.c`/`proto_codec.c`/`nvm.c`/`cmd.c` 的大端读写辅助；上位机 | 不建议只改宏（代码未按宏分支）；如必须小端，应逐文件改 helper 并全量对拍，属重大协议变更 |
| **状态机 SAFE_MODE/EMPTY 配置** | 当前空配置（四类计数全 0）返回 OK 且保持 `cfg.seq`，进 SAFE_MODE；GSE 低同样 SAFE_MODE | `early_init.c:345-407`；`trace_log_throttled` | 若甲方对“结束测试清配置”有不同定义（例如要留存行为），改这两条分支；当前是 U3 方案 2 的口径 |
| **`SIG_GSE`/DI 语义** | 仅接口预留；天脉恒 1 | 见 A-4 | 见 A-4 |

### 8.4 只改端口 vs 必须改核心（一眼判断）

| 类别 | 包含项 | 需要动的文件 |
|---|---|---|
| **只改端口**（核心零改动） | 时间、NVM 读写/擦除/提交/上电计数、UDP 收发、日志、`tm_halt`、异常 PC 偏移、通道数查询、`nop_skip`/`single_step_rearm`/`suppress_once`、字节序/未对齐兜底、`plat_di_gse` 接 GSE（可在端口实现取反） | `tm_port_impl.c`（新文件）；必要时 `platform/tianmai/plat_tm.c` 少量（如 GSE 若端口不能直接改，可在 `plat_tm.c:plat_di_gse`） |
| **改端口 + 集成/插桩** | `PP_HIT` 宏、任务创建、`app_entry` 填 `init_cfg`（local_points/cycle_us/bp_limit/wait_budget_ms/cpu_id）、`allow_cfg_in_run` | 控制律工程 + 新宏头文件；核心不动 |
| **必须改核心** | ①不支持“未使能回读”且不采用端口 shadow（`early_init.c`）；②`disable_until_beat_end` 越指令策略（`hook.c` + `cmd.c` + 可能 `cfg_parse.c`）；③0x14 字段/长度、TxFrame 头/校验/宽度、`SIT_CFG_MAX_LEN`、R3/R4/R5 布局、trigger 公式（`proto_def.h` + 对应 codec/cfg/parse）；④目标机要直接应答 0x10/0x11/0x07 或执行 0x02/0x03（`cmd.c`/`proto_codec.c`）；⑤GSE/Miss 阈值等硬编码改配置（`task.c`/`cfg_recv.c`/`proto_codec.c`） | `shared/proto/proto_def.h`、`shared/sitdbg/src/*.c`、`shared/sitdbg/include/*.h`（改后必跑核心单测+差分+两端帧对拍） |
| **只改上位机/宿主** | 默认线程模型、`--same-thread`、`RunParams.xml` 阈值值、`PlatformProfile.xml` 真假地址、PC 侧 `TsInstance` 命令处理、UI | `SITTool/`、`UMSim_Convert/`（不影响目标机 `libsitdbg.a`） |

---

## 9. 现场第一天检查清单

| 顺序 | 动作 | 通过判据 |
|---:|---|---|
| 1 | 端口 24 个 `tm_*` 编过；`syntax`/`scan` 过；`test-tm-port` 68/68 | 无告警；无 Qt/STL/malloc/stdio/math；68/68 |
| 2 | `check-port`：去掉模板前 `nm -u` 的 `tm_*` 变为 0；正式构建去掉 `SITDBG_TM_STRICT_PORT` | 0 个未定义；`libsitdbg.a` 生成 |
| 3 | 目标机只跑 `early_init`（不使能断点） | 启动打印 `sitdbg_build_tag()`；`boot_seq` 增长；NVM 空/有效分支符合预期；无有效配置进 SAFE_MODE 且不写调试寄存器 |
| 4 | 打开断点登记路径 | `early_init` 返回 OK；`registered_mask` 与配置一致；`unreg_mask=0`；`addr_mismatch=0`；回读地址=配置地址 |
| 5 | 接 `tm_dbg_install`，单点 `PP_HIT(0)` | 回调确实进入 `sitdbg_hook_entry_exc`；能拿到正确 PC 与 `pp_id`；命中后能越过指令（不原地重入） |
| 6 | 5 点全开 + `0x14` | `state` 随 GO 变化；`cycle_counter` 递增；`pre_calls≈post_calls≈cycles`；`hook_calls[i]==cycles`（i∈已登记点）；`hook_err/pre_err=0` |
| 7 | 0x12 下发 → 断电重上电 | 0x13 回 result=0；重上电 `boot_seq+1`、`configSeq` 变新；运行中旧配置不变；`nvm_gen` 增加 |
| 8 | 周期回传 + 上位机显示 | 收到合法 `TxFrame`（头/组号/包序号/校验）；上位机按槽位还原工程量；写回/注入动作生效且区间外恢复 shadow |
| 9 | 停止/复位/结束测试 | `sitdbg_cmd_soft_stop` 立刻摘钩并恢复活动写回；`soft_reset` 清拍号/波形；空配置进正常 SAFE_MODE；GSE 低进旁路 SAFE_MODE |

**常用验证命令**（本机 MinGW）：

```bash
# 核心自测（PC 槽）
gcc -std=c99 -Wall -Wextra -pedantic -I shared/sitdbg/include -I shared/sitdbg/platform \
    -I shared/proto -o core_test.exe shared/sitdbg/tests/ts19_core_test.c \
    shared/sitdbg/src/*.c shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c
./core_test.exe

# 天脉适配层三项判据
mingw32-make -C shared/sitdbg/build syntax
mingw32-make -C shared/sitdbg/build check-port
mingw32-make -C shared/sitdbg/build scan
mingw32-make -C shared/sitdbg/build test-tm-port
```

---

## 10. 附：常见追问与一句话答法（讲给甲方/新人）

| 追问 | 答法 |
|---|---|
| 为什么不直接改控制律？ | 只在 5 个固定程序点插一行宏（天脉可展开为空/NOP），其余算法一行不碰；库可整体摘掉回到现状。 |
| 会不会拖慢周期？ | 钩子只做内存读写：无 malloc、无锁等待、无打印、无 OS 调用、无递归；每点几十纳秒~几微秒；最坏栈深度约 250~430 B。 |
| 为什么必须两块 NVM？ | 下发中途断电时另一槽仍完好；启动择优加载，最坏是“新配置没生效”，不会变砖。 |
| 为什么不能下发完立即生效？ | 运行中的控制律正在用旧配置；要改的就是当前拍的数据与断点集合。写非活动槽+重上电生效，等价于“原子切换 + 永远有回滚份”。 |
| 调试任务为什么独立？ | 钩子里不能做慢活（组帧/发网络/打印）；独立任务还能在控制律卡死时上报“很久无新拍”，区分钟死/断电。 |
| `pre` 和 `post` 是什么？ | `post(k)` 在拍末核对“该采的是否都采到”并打包；`pre(k+1)` 在下一拍前装写回目标/shadow、波形参数并恢复窗口外的变量。两者都在调试任务里，不在钩子里。 |
| 为什么 `r1` 每个字段只有一个写者？ | 钩子与控制律并发执行，若多写者同时写同一字/位会撕裂；单写者+seqlock+屏障保证读侧可判定半更新并丢弃本拍。 |
| 天脉还差什么？ | 只差 `tm_port.h` 里 24 个平台符号；核心 14 个 `.c` 已完整；适配层已写好并自测 68/68。拿到 24 条答复即可出可运行版本。 |

---

> 维护提示：本文与 `TS19c-天脉移植骨架.md`、`TS19d-天脉加载与运行时序.md`、`TS19c-天脉端口询问单-一页纸.md`、`PORT_REQUIREMENTS.md` 同步；若修改核心/端口符号数量，请同时更新 §7.5 的 24 与 §8 表。
