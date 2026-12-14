# 交接提示词：上位机加"entry/exit 触发"预检

> 用法：把下面 `====` 之间的整段复制到新任务的第一条消息。新会话没有任何对话上下文，但**同一个工作区**，`.workbuddy/memory/` 里的项目笔记仍然有效。

====

继续 SITTool 项目。这次只做一件事：**在主机（上位机）的配置校验里，镜像核心侧刚加的那条规则——入口/出口程序点的 `triggerCycle` 必须 ≤ 1**。先不要写代码，先按下面第 4 步说明改动范围，我点头再写。

## 1. 环境与工作方式（务必遵守）

- 工作区：`E:\Project\VS_Project\SITTool`（Qt 5.15.2 + VS2015 v140 + Ribbon + SQLite）。
- **你无法代跑 MSVC**（安全策略拦截）。你的验证手段只有：`g++ -fsyntax-only`（含 Qt include，`-fpermissive -w`）、`gcc -x c` 跑纯 C 用例、以及字节级编码检查。最终编译由我做。
- 所有回复用**简体中文**，结论前置，多用表格。
- **编码红线**：含中文的源文件必须保持它**原有的编码**。动手前先查目标文件的 BOM 与换行（`DebugConfigValidator.*` 可能是 GBK 或 UTF-8-BOM，**不许擅自转码**）；改完再查一遍（BOM / CRLF / 非 ASCII 字节数）。
- 一次只做一件事；改完给我：①做了什么（文件+行数）②怎么验证的（命令+输出）③偏离方案的地方 ④下一步 + 需我确认的点。

## 2. 项目现状（一句话）

W5000 飞控集成测试设备的仿真器（`UMSim_Convert`）+ 上位机（`SITTool`）。仿真侧核心 `shared/sitdbg` 已完成到 19e 第一部分：核心单测 **428/428**、与旧 `Ts*` 实现的差分 **19059/19059**、天脉适配层 68/68。旧引擎仅保留 `--legacy-engine` 回退。

## 3. 这次要解决的问题

核心侧 `shared/sitdbg/src/cfg_parse.c` 的 `cfg_validate_all()` 刚加了一条规则（2026-12-09）：

- 取**已使能**程序点里 `pp_id` **最小**和**最大**的两个（它们就是 entry/exit：`early_init.c` 的 `early_bind_entry_exit()` 取已注册点的 min/max）；
- 要求这两个点的 `trigger_cycle <= 1`（0 和 1 都表示"每拍"，Q-46），否则**整包拒**，错误码 `SITDBG_CFG_E_TRIGGER`；
- 原因：entry/exit 负责推进 `cycle_counter` 与 `cycle_done`，它们若稀疏触发，拍号会隔拍推进，波形相位/写回区间/超时预算**全部错位且不报错**。

现在设备端会拒，但**上位机编译配置时不检查**——用户要到"下发被拒"才发现。这次要让错误在**编译/预检阶段**就暴露。

## 4. 你要先查清并向我确认的事（只查不改）

1. 读 `SITTool/data/debugconfig/DebugConfigValidator.h` 与 `.cpp`：校验入口是 `validateDebugConfig(const DebugConfig&, const DcValidateOptions&)`，points 那一段从 `DebugConfigValidator.cpp:98` 开始；确认在 points 循环里加这条规则该放哪一行、用哪个 `DcGroup`（应为 `DC_GROUP_POINTS`）、`index` 传什么。
2. 读 `SITTool/data/debugconfig/DebugConfig.h`：`triggerCycle` 字段在 `:80`，`DC_TRIGGER_CYCLE_DISABLED = 0` 在 `:203`。**注意现状：`DcPointDerive.cpp:144` 把 `triggerCycle` 恒置 0（台账 D-02，语义未冻结）**——也就是说正常编译路径不会产生非 0 值，但 `DebugConfigXmlIO.cpp:292` 的 XML 导入路径可以带任意值。所以这条预检的真正价值是**挡住导入/遗留 XML**，不是挡正常编辑。请确认这一点，并告诉我它是否值得做（我倾向做：门禁要闭环）。
3. 查错误码枚举 `DcErrorCode`（`DebugConfigValidator.h:29` 起），**顺序即稳定标识**（文件里写明"测试与日志都用它，不要随意重排"）。新码必须**追加在末尾**（现末尾是 `DC_E_AGGREGATE_NOT_ALLOWED`），不能插在中间，否则 `U08` 记录里引用的 `DC_E_RESUME_INSNKIND_CONFLICT = 37` 等编号会错位。
4. 查上位机怎么显示这些 `DcError`（哪个 UI/编译流程消费 `validateDebugConfig` 的返回值），确认新错误会以什么形式提示给用户（列表？弹窗？行内？）。**这一步决定"提示"够不够显眼**，别只加校验不给出路。

## 5. 预期改动（我批准后才动）

| 文件 | 改什么 | 量级 |
|---|---|---|
| `SITTool/data/debugconfig/DebugConfigValidator.h` | 枚举末尾追加一个码（建议 `DC_E_ENTRY_EXIT_TRIGGER`） | +1 行 |
| `SITTool/data/debugconfig/DebugConfigValidator.cpp` | points 段加规则：已使能点里 min/max ppId 的 `triggerCycle > 1` → 报错（`DC_GROUP_POINTS`，`index` = 该点下标，`field = "triggerCycle"`） | ~15 行 |
| 校验器用例 | 加正/负用例：首点稀疏被拒、末点稀疏被拒、中间点稀疏放行、禁用点不参与 | 4 条 |
| `docs/上位机实施记录/` | 新增一条 U 记录或在既有记录里补一节（日期、规则、错误码、判据、与核心的对应关系） | 1 节 |

**规则措辞要跟核心一字不差**（"已使能点里 pp_id 最小/最大者，`triggerCycle <= 1`"），不要自己发明"第一个/最后一个"的另一种解释。

## 6. 硬约束

- **不改 `shared/sitdbg` 任何文件**（核心已冻结通过 428/19059，动它要重跑全套）。
- **不改已封版的方案文档**（`TS19-设计评审...md` 只在必要时**追加**修订条目，不重写旧条目）。
- 不动 `sitdbg_core.vcxproj` / `UMSim_Convert.vcxproj`（不需要新文件）。
- 不引入新的 Qt 依赖；不重构校验器结构，只在既有模式上"加一条规则"。
- 报错文案要能让人看懂"哪一条、为什么"（例如"ppId=0 是入口点，triggerCycle 必须为 0 或 1（每拍）"）。

## 7. 验收

1. 校验器用例全绿（新 4 条 + 既有用例不回归）；
2. `g++ -fsyntax-only` 对改动的两个 .cpp 0 错误 / 0 新告警；
3. 编码检查：BOM / CRLF / 非 ASCII 字节数与本改动前一致；
4. 手工路径：把一份 XML 的 `points[0].triggerCycle` 改成 2 → 编译配置时应被拦住并指出该点；改回 0 → 正常通过；
5. 记录文档更新，并在 `00-上位机实施步骤`（若存在对应表）加一行。

## 8. 做完之后（不要顺手做）

19e 还剩：删 26 条旧引擎用例、TS18 协议侧重跑、清 NVM 后复跑四条走查（都需要我这边实机/编译）。**不要连着做**，等我确认。

====

> 备注（给你自己看，不用贴进新任务）：
> 我查过了：`triggerCycle` 目前在正常编辑路径上恒为 0（`DcPointDerive.cpp:144`，台账 D-02），所以这条预检**主要挡导入/遗留 XML**。如果新会话判断"价值不大、建议只写进文档"，你不用意外——那也是个合理结论，让它先把结论摆出来再定。
