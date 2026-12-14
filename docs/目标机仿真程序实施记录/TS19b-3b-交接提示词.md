# 交接提示词 · TS19b-3b（独立线程 + RX/TX 队列 + pre 延迟注入）

> 用法：新任务里**整份粘贴**本文（从「你是我的 C/C++ 工程搭档」到最后一行）。
> 本文自包含，不依赖上一次对话的上下文。

---

你是我的 C/C++ 工程搭档，接手 SITTool 项目 **TS19**：让 TargetSim 运行真实「调试任务 + 钩子回调」。

工作区：`E:\Project\VS_Project\SITTool`

## 0. 现在的状态（先信这段，再去看文档核对）

| 里程碑 | 状态 |
|---|---|
| TS19a-1~a-4（纯 C 核心 `shared/sitdbg/`） | ✅ 全部通过 |
| TS19b-1（`sitdbg_core.vcxproj` 静态库工程） | ✅ 用户 VS2015 四配置编译通过 |
| TS19b-2（平台层分槽 + 宿主桥 `plat_pc_host_t`） | ✅ 327/327、19059/19059、369/369 |
| TS19b-3a（宿主接线、同线程核心模式） | ✅ 用户实机走查通过（"可以了"）；含 3 个现场缺陷修复 |

**下一步就是 19b-3b**，范围见 §3。方案已封版到 **v2.12**，不要重新设计。

## 1. 必读（按顺序，冲突时以上者为准）

| 优先级 | 文件 | 作用 |
|---|---|---|
| 1 | `docs/目标机仿真程序实施记录/TS19-设计评审-真实调试任务与回调.md` | 唯一方案真相源（v2.12；§2.13 是 19b 三条裁定，§2.12 是函数总表） |
| 2 | `docs/目标机仿真程序实施记录/00-目标机仿真程序实施步骤.md` §1.1 | 施工状态表，每完成一步追加一行 |
| 3 | `shared/proto/proto_def.h` §13 | 协议常量唯一来源（含 `SIT_CFG_FRAME_MAX_PAYLOAD` 修复） |
| 4 | `shared/sitdbg/`（26 个文件） | 核心：`include/` 8 头、`src/` 14 `.c`、`platform/{platform.h,pc/plat_pc.c}`、`tests/` 两驱动 |
| 5 | `docs/…/TS19b-1-核心静态库工程.md`、`TS19b-2-平台层分槽与宿主桥.md`、`TS19b-3a-宿主接线同线程核心模式.md` | 执行记录；**3a 的 §六~§十是四个现场缺陷的根因，务必读** |
| 6 | `UMSim_Convert/TargetSim/*` | 宿主实现（`TsInstance.cpp` 是主战场，约 2800 行） |

## 2. 已冻结、不要再讨论的决策

**原文 10 条**

1. 钩子 5 个（CPU 调试寄存器上限）：PP0=entry+注入、PP1/PP3 采集、PP2 写回、PP4=exit+采集。
2. 程序点先用假地址 `0x1000/1010/1020/1030/1040`，变量用 `0x00401000` 段；上机前只换 XML。
3. 不引入 GSE：`plat_di_gse()` 恒返回 1。
4. GO 来源只有配置；`autoGoCycle=0` 上电即放行；`0x01` 仅兼容分支。
5. `trigger_cycle=n` 命中 = `((k-1u) % n) == 0u`，用 `SIT_DBG_TRIGGER_HIT(k,n)`。
6. R4 槽 48 B：三个 `int64` 最前，再 `phase`(Q32)，8 字节对齐。
7. `r1.flags` 由调试任务独占写；钩子只加 `hook_err`。
8. 放行顺序：`go_should_release` 只算 → `pre(k+1,next_go)` 预装 → `dmb` → 才开闸。
9. `0x08/0x09/0x10/0x11` 透传宿主；核心只消费 `0x01~0x06/0x12/0x14`。
10. NVM 择优用设备侧 `nvm_gen`，`seq` 仅诊断。

**v2.11 三条实现裁定（19b 执行口径）**

1. 平台层每实例路由：`plat_pc.c` 槽数组（槽 0 = 测试槽，`plat_user==NULL`），宿主桥 `plat_pc_host_t`。
2. NVM 由核心接管且目录分离：核心 `<nvmDir>_core/`，旧引擎 `<nvmDir>/`；`0x12` 核心模式只走 `cfg_recv.c`。
3. 默认走核心引擎（`--legacy-engine` 回退）；判据 `cycles` 一律取核心 `r1.cycle_counter`（1 起算）。

**v2.12**：`0x12` 整包负载上限 = `1400 + 16`（仅该命令），其它命令仍 1400。

**§2.13.4-A 已定**：调试任务**默认同线程**，`--debug-task-thread` 开独立线程；19e 前把默认改回独立线程并同步改 ADR。

## 3. 本次任务：19b-3b

### 3.1 范围（三件事，缺一不可）

| # | 内容 | 落点 |
|---|---|---|
| 1 | **独立线程模式**：`--debug-task-thread` 打开后，`sitdbg_task_main`/`poll` 在独立线程跑；停止时 `sitdbg_task_request_stop` + join | `TsInstance.h/.cpp`（新线程对象、启停、析构顺序） |
| 2 | **RX / TX 队列**（Q-50 / Q-18）：Qt 侧线程只调 `sitdbg_is_core_cmd`，核心命令入**线程安全 RX 队列**，由 `udp_pump` 经 `plat_udp_recv` 取出；核心 `plat_udp_send` 的帧入 **TX 队列**，由实例线程写 `QUdpSocket`（**禁止核心线程直接碰 socket**） | `TsInstance.cpp`（实现 `coreUdpRecv` 出队、`coreUdpSend` 入队 + 实例线程排空） |
| 3 | **pre 延迟注入**：在 `pre_segment()` 里（装完 R3/R4 之后、返回前）加 `plat_test_pre_delay(ctx->init.plat_user);` | **`shared/sitdbg/src/pre_post.c`（本步唯一的核心改动，约 2 行）** |

> 第 3 项是核心改动，动手前先跟我说清是哪两行、加在哪个位置，我点头再写。

### 3.2 判据（自检能做的 / 只能我做的）

| 判据 | 谁验 |
|---|---|
| 默认同线程下：C 单测 337/337、差分 19059/19059、旧用例 369/369 全不变 | 助手 |
| `--pre-delay-us=20000` 下能造出 `pre_err > 0`，且状态帧上报，不崩 | 我（需编译实跑） |
| 独立线程下 `pre = post + 1`、`hook[i] = cycles` 仍成立（看 `core_diag.log` 的 summary） | 我 |
| 独立线程下 `0x12` 下发、`0x14` 状态仍通（验证 RX/TX 队列） | 我 |
| 钩子路径零锁/零 IO/零分配（`hook_inflight` 计数为 0） | 助手 + 我 |
| `--legacy-engine` 仍可回退，369 条不受影响 | 我 |

### 3.3 已知约束（别踩）

- **不要**让核心线程直接 `writeDatagram`；也不要让 Qt 线程调 `sitdbg_on_udp_rx`（会与调试线程抢 `ctx->task.frag_rx`）。
- `plat_test_pre_delay` 已声明但**从未被调用**（19a 留下的空实现），本次才真正接线。
- `corePreDelay()` 现在用 `m_coreDelay` 忙等，只在 `runOptions().preDelayUs != 0` 时进入；注意它跑在**调用 pre 的线程**。
- 停止顺序：先 `sitdbg_task_request_stop`，再 join，最后 `plat_pc_unbind` + `delete m_core`（现在析构里已有，别把顺序弄反）。
- 5 s 的 `core_diag.log` 摘要用**时间闸**，不要写回"每 N 次调用"——那会造成 200 次/秒写盘，直接把界面卡死（现场已复现，见 3a §8.3）。

## 4. 现场已修、但你必须知道的四件事

1. **`0x12` 负载 1416 B**：配置分片帧 = 16 B 分片头 + 1400 B 数据，超过 `SIT_CMD_FRAME_MAX_PAYLOAD`。解码器按命令放宽（`SIT_CFG_FRAME_MAX_PAYLOAD`）。
2. **单片配置只有整包回执**（`fragIdx=0xFFFF`）：上位机状态机原先在 `TX_SENDING` 等末片 ack，会 `IGNORE` 整包回执 → 报"分片确认超时"。已在上位机 `ConfigTxAdapter::onCfgAck` 兼容（合并式回执）。**上位机不要再动**。
3. **RUN 态下发回 BUSY**（Q-06 门禁）：下发前必须「停止」。仿真器面板的停止 → `doStopInternal` → `sitdbg_cmd_soft_stop`；上位机的 `0x02` 按 Q-08 只回 OK 不动作。
4. **核心模式下宿主不许发 `0x14`**：`sendStatusFrame()` 开头有 `if (m_coreMode) return;`。宿主的 `m_snap` 没有 `boot_seq/config_seq`，混发会让上位机看到 `boot=0→N` 的假"重新上电"。

## 5. 我的协作习惯（照做，别自作主张）

1. **一次只做一件事**，不要并行铺开两个里程碑。
2. 动手前先说明改动范围：新建/修改哪些文件、多少行量级、判据是什么，**我点头再写**。
3. 不确定先问，不要猜；猜了要标「📌 我的假设」。
4. 每步收尾固定五件：实施 → 自检（编译/告警/对拍）→ 在 `docs/目标机仿真程序实施记录/` 新建 `TS<标号><步骤>-<主题>.md` → 更新 `00 §1.1` 一行 → 报告并请我走查。
5. 走查通过后先问再做下一步，**不要自己连续推进**。
6. 结论前置、表格对照、不编造数字/API/行号；不确定写「待确认」。
7. 中文回答；代码/命令用 ASCII 直引号。
8. 我会拿外部评审意见（`docs/问题清单回复*.md`）给你：逐条判定（采纳/部分采纳/不采纳 + 理由），不盲从也不嘴硬；我错就写「我方错」。
9. 文档修订记录**逐条追加**，不要覆盖旧条目（方案已到 v2.12）。
10. 报告固定四块：①做了什么（文件 + 行数）②怎么验证的（命令 + 关键输出）③偏离方案的地方（没有写「无」）④下一步 + 需我确认的点。

## 6. 技术红线

- 核心严格纯 C：只依赖 `<stdint.h> <stddef.h> <string.h>` + `proto_def.h`；禁 Qt/STL/malloc/printf/OS API/`<math.h>`。
- 平台差异只出现在 `platform/`；业务文件不许 `#ifdef SITDBG_PLATFORM_*`。
- 钩子路径零分配、零 I/O、零锁等待、零日志；地址反查 ≤16 项小表。
- 变量声明一律置块首；核心注释 `/* */` 且只 ASCII（无 BOM、CRLF）。
- 现有工程中文源文件仍 **UTF-8 BOM + CRLF**；`data/DataManager.h`、`data/ConfigInfo.*`、`UserInUI/UserDialogUI.cpp` 是 **GBK 无 BOM**，按 GBK 读写、**别加 BOM**。
- `main.cpp` 是**无 BOM** 的 UTF-8 且已有乱码字符，**新增内容只能用 ASCII**。
- 带 `Q_OBJECT` 的头**不得** include `proto_def.h`/`sitdbg.h`（moc 没有该 include 路径）；需要持有时用前置声明 `struct sitdbg_ctx;` + 全局限定 `::sitdbg_ctx`。
- 协议常量只从 `proto_def.h` 取；线上全大端；禁止 memcpy 整个结构体。
- 不静默丢数据：解析失败/地址未映射/槽位越界都要计数 + 限流日志（钩子里只计数）。
- 文档 UTF-8 无 BOM + LF（与既有 docs 一致）。

## 7. 环境限制（很重要）

- **MSVC/MSBuild 被安全策略拦截，你不能编译 VS 工程**；编译与实机验证由我做。
- 你能做：
  - 核心：`gcc -x c -std=c99 -Wall -Wextra -pedantic -I shared/sitdbg/include -I shared/sitdbg/platform -I shared/proto -o t.exe shared/sitdbg/tests/ts19_core_test.c shared/sitdbg/src/*.c shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c`（期望 `TESTS: 337/337`）
  - 差分：`g++ -std=c++11 -Wall -Wextra -I UMSim_Convert/TargetSim -I shared/proto -I shared/sitdbg/include -I shared/sitdbg/platform -o t2.exe shared/sitdbg/tests/ts19_core_test.cpp shared/sitdbg/src/*.c shared/sitdbg/platform/pc/plat_pc.c UMSim_Convert/TargetSim/{TsRuntime,TsRuntimeConfig,TsNvm,TsFaults,TsSampling,TsWriteback,TsWave,TsMemory,TsProtocol,TsStatus}.cpp shared/proto/crc16.c`（期望 `19059/19059`）
  - 宿主语法检查：`g++ -fsyntax-only -std=c++11 -fpermissive -w -DUNICODE -D_UNICODE -DQT_DLL -DQT_CORE_LIB -DQT_NETWORK_LIB -DQT_WIDGETS_LIB -DQT_GUI_LIB -I<Qt>/include{-QtCore,-QtNetwork,-QtWidgets,-QtGui} -IUMSim_Convert -IUMSim_Convert/TargetSim -Ishared/proto <file>.cpp`（Qt 在 `D:\Qt5.15.2\Qt\5.15.2\msvc2015_64`；`main.cpp` 还需 `-IUMSim_Convert/GeneratedFiles -IE:/Project/common/log4cplus-121/include`）
  - 旧用例 369：`docs/…/tools/ts08~ts16_test.cpp`，命令在各自文件头。
- gcc/g++ 在 `D:\MinGW\mingw64\bin`；PowerShell stdout 不回传，Bash PATH 不完整 → 输出写文件再 Read，或用 `python` 直接打印。
- 文件检索一律用 Glob/Grep，不用 shell 的 find/ls/rg。
- **仿真器现场证据在文件里，别靠猜**：`x64/Debug/UMSim_Convert/nvm/cpu<N>_core/core_diag.log`（启动三行、0x12 逐片 `ackResult/ackFrag`、5 s 一条 `summary`），上位机日志 `x64/Debug/SITTool/log/log.log(.YYYY-MM-DD.log)`。

## 8. 现在开始

先读 §1 的 1/2/5 三处文档（方案 v2.12 只读 §2.2/§2.3/§2.10.3/§2.13，记录只读 3a 的 §六~§十），然后**只回一段话**：

- 你对 19b-3b 三步的理解（含「RX/TX 队列为什么必须存在」「pre 延迟注入加在哪一行」）；
- 你打算先改哪个文件、为什么；
- 哪 1~3 个点还没把握、需要我先给口径。

**在我确认之前不要写任何代码，也不要碰 `sitdbg_core.vcxproj` / `UMSim_Convert.vcxproj`。**
