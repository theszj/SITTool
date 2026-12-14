# TS19c 执行记录：天脉移植骨架

> 依据：`TS19-设计评审-真实调试任务与回调.md` v2.13 §2.1 规则 2 / §2.3 平台接口 / §2.5 加载方式 / §4.1-D2（**天脉资料没有，先交接口与 `#error`**）
> 日期：2026-12-01　执行人：助手（gcc 自检；交叉编译与实机由用户/飞控方执行）
> 结论：**19c 范围完成**。新增天脉适配层 `platform/tianmai/`（31 个 `plat_*` 全部实现，零 OS 头）+ 端口契约 `tm_port.h`（24 个 `tm_*`）+ 需求清单 + `build/Makefile`。三条判据全部通过：`fsyntax-only` **0 告警**、`tm_*` 未定义符号 **24/24**、核心纯净扫描 **0 命中**。PC 侧回归 **337/337** 不变，`sitdbg_core.vcxproj` **一行未动**。

---

## 一、结论摘要

| 项 | 结果 |
|---|---|
| 新增文件 | `platform/tianmai/tm_port.h`（126 行）、`platform/tianmai/plat_tm.c`（369 行）、`platform/tianmai/PORT_REQUIREMENTS.md`、`build/Makefile`（100 行） |
| 修改文件 | 无（核心 14 个 `.c`、8 个头、PC 适配层一行未动） |
| 适配层 | 31 个 `plat_*` 全部实现；其中 **7 个自带实现**（内存 3 + DI 1 + trace 2 + pre_delay 1），**24 个转 `tm_*`** |
| 端口契约 | `tm_port.h` 声明 24 个 `tm_*`，`nm -u plat_tm.o` 恰好 24 个未定义符号 |
| 判据 ①（语法） | `-DSITDBG_PLATFORM_TIANMAI -fsyntax-only`（14 核心 + 适配层）：**0 告警 0 错误** |
| 判据 ②（符号） | `tm_* undefined: 24 (expect 24)` |
| 判据 ③（纯净） | `scan OK: no Qt/STL/malloc/stdio/math in core or adapter` |
| 旁证 | C89 口径（`-std=gnu89 -Wdeclaration-after-statement`）0 告警；`-DSITDBG_TM_STRICT_PORT` 如设计抛出 `#error` |
| 未承诺 | **不承诺可链接物**（D-2 已答 C）：24 个 `tm_*` 没有任何实现，这是交接单，不是实现 |

---

## 二、交付物

| 文件 | 作用 | 关键约定 |
|---|---|---|
| `platform/tianmai/plat_tm.c` | 天脉适配层：目标机侧**唯一**允许出现 OS/CPU 细节的文件（§2.1 规则 2） | 不含任何 OS 头；**零文件级可变状态**（吸取 2026-12-01 六实例教训） |
| `platform/tianmai/tm_port.h` | 端口契约：24 个 `tm_*` 原型，逐条标「未确认」 | 只依赖 `<stdint.h> <stddef.h>`；不 include OS 头，保证核心无头文件也能 `-fsyntax-only` |
| `platform/tianmai/PORT_REQUIREMENTS.md` | 交接单：24 行 = 24 条待确认事实 + 建议默认 + 卡住什么；含可编译的最小端口模板 | 判据 ② 的 24 与本文件行数一一对应，改一处必须改另一处 |
| `build/Makefile` | 目标机构建：`lib` / `syntax` / `check-port` / `scan` / `clean` | 源文件**显式列举**（14 个），不用通配符，免得一个平台多编、另一个漏编 |

---

## 三、适配层做了什么（31 个 `plat_*`）

| 组 | 函数 | 实现方式 |
|---|---|---|
| 内存（3） | `plat_mem_read` / `plat_mem_write` / `plat_mem_premap_range` | `volatile` 指针直取，**原生字节序**；对齐且 1/2/4 字节走单次访问，非对齐或 3 字节走字节回退。premap 为 no-op（目标机无映射要建） |
| 断点（8） | `dbgreg_count/set_addr/enable/readback`、`hook_disable_all`、`hook_install`、`hook_advance_beyond_bp`、`exc_get_pc` | 全部转 `tm_dbg_*` / `tm_exc_get_pc`；`plat_dbgreg_count` 把返回值钳到 ≤16（`R1` 位图只有 16 位） |
| 时间/屏障/临界区（6） | `time_us`、`wait_short`、`dmb`、`isb`、`enter/exit_critical` | 全部转 `tm_*` |
| NVM（5） | `nvm_read/erase/write/commit_slot`、`nvm_inc_boot_seq` | 字节透明转发（槽头 `[16 B][blob]` 由核心拥有，适配层不解析） |
| 网络（2） | `plat_udp_send` / `plat_udp_recv` | 转 `tm_udp_*`；适配层不做队列——目标机上一个实例，协议栈自己收 |
| 其它（7） | `plat_di_gse`、`plat_hook_trace_enter/exit`、`plat_test_pre_delay`、`plat_log`、`plat_panic`、`plat_fault_latch` | `di_gse` 恒 1（§2.6.1 冻结）；trace/pre_delay 为 no-op（PC 专有）；log/panic/fault 转 `tm_*` |

**两个设计决定值得记下来**

| # | 决定 | 理由 |
|---:|---|---|
| 1 | 非对齐读写**运行时探测字节序**（`tm_little_endian()`），不写 `#ifdef` | 目标机字节序属未确认项；编译期猜错会让每个 16/32 位采集值静默换字节。探测只走非对齐路径，热路径仍是一次原生访问 |
| 2 | 适配层**不缓存** `hook_fn` / `hook_ctx` | 直接转发给 `tm_dbg_install(fn, ctx)`，端口自己保存。这样天脉侧也没有跨实例的静态状态——与 19b-3b 修的 P0 同一条纪律 |

---

## 四、怎么验证的

```bash
export PATH="/d/MinGW/mingw64/bin:$PATH"      # 本机 GNU make 叫 mingw32-make

# 判据 ①：核心 + 适配层按天脉平台做语法检查
mingw32-make -C shared/sitdbg/build syntax
  -> gcc -std=c99 -O2 -Wall -Wextra -pedantic -I../include -I../platform -I../../proto \
          -DSITDBG_PLATFORM_TIANMAI -fsyntax-only <14 个核心 .c> platform/tianmai/plat_tm.c
  -> syntax OK: core + tianmai adapter          (0 告警)

# 判据 ②：未定义符号就是端口工作清单
mingw32-make -C shared/sitdbg/build check-port
  -> tm_* undefined: 24 (expect 24)
     tm_barrier_dmb ... tm_udp_send              (24 行，与 PORT_REQUIREMENTS.md 一一对应)

# 判据 ③：核心纯净（先剔注释行，避免把 "no malloc" 这种说明当成命中）
mingw32-make -C shared/sitdbg/build scan
  -> scan OK: no Qt/STL/malloc/stdio/math in core or adapter

# 旁证 1：C89 口径（声明置块首、无 // 注释、无指定初始化器）
gcc -std=gnu89 -Wall -Wextra -Wdeclaration-after-statement -DSITDBG_PLATFORM_TIANMAI \
    -Iinclude -Iplatform -I../proto -fsyntax-only platform/tianmai/plat_tm.c
  -> C89 OK

# 旁证 2：严格端口开关必须是「编译不过」而不是「链不上」
gcc -DSITDBG_PLATFORM_TIANMAI -DSITDBG_TM_STRICT_PORT -fsyntax-only platform/tianmai/plat_tm.c
  -> error: #error "TianMai port is not filled yet. ... 24 tm_* symbols ..."

# 回归：PC 侧一行未动，337 条仍全过
gcc -x c -std=c99 -Wall -Wextra -pedantic -I shared/sitdbg/include -I shared/sitdbg/platform \
    -I shared/proto -o t.exe shared/sitdbg/tests/ts19_core_test.c shared/sitdbg/src/*.c \
    shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c && ./t.exe
  -> TESTS: 337/337
```

| 附加核对 | 结果 |
|---|---|
| `platform.h` 声明的平台 API 是否全部实现 | 声明 45 个（含 13 个 PC-only `plat_pc_*`），天脉侧定义 **31 个 = 除 PC-only 外的全部**，无多余 |
| 工程文件 | `sitdbg_core.vcxproj` 是**显式文件列表**（无通配），新增的天脉文件不会被编进 PC 静态库，故不改工程 |

---

## 五、偏离方案的地方

| # | 偏离 | 原因 | 回写 |
|---:|---|---|---|
| 1 | §2.5 写「`plat_tm.c` **9 个函数**」，实际是 **31 个 `plat_*`，其中 24 个需要外部事实** | 「9」是按 §2.3「不可空」列点出来的早期估算，`platform.h` 的真实接口是 31 个 | 本记录 + `PORT_REQUIREMENTS.md` §二 的说明；方案正文不改（不重写已封版条目） |
| 2 | 未改 `sitdbg_core.vcxproj` 登记 `tm_port.h` | 该头不参与 PC 编译；动工程文件的风险（VS 拒绝加载）大于收益 | 本记录；若要在 VS 里可见，19d 再统一加 |
| 3 | 非对齐路径做**运行时字节序探测** | 目标机字节序未确认，编译期猜错是静默错误 | 本记录 §三-1 |
| 4 | Makefile 落在 `shared/sitdbg/build/`，不在仓库根 | 核心自带构建，便于整目录拷给飞控方；`mingw32-make` 在本机可用 | 本记录 |

---

## 六、下一步

| 序 | 事项 | 谁 |
|---:|---|---|
| 1 | 把 `PORT_REQUIREMENTS.md` 的 24 行发给飞控方（这是 T-1~T-9 的收敛版） | 用户 |
| 2 | **19d 加载/运行时序文档**：怎么加载、什么时候跑、5 钩子怎么分派、两次上电怎么生效 | 助手 |
| 3 | 默认线程模型何时改回「独立线程」——待你定时间点（见本次回答） | 用户 |
| 4 | 拿到 24 条事实后：填端口 → 去掉 `SITDBG_TM_STRICT_PORT` → `check-port` 归零 → 先只跑 `early_init` | 飞控方 + 用户 |

> 提醒：19c 的产物是**骨架 + 交接单**，不是「能烧进去的东西」。谁要说「天脉侧已经能跑」，先看 `check-port` 是不是 0。

---

## 七、补充：适配层行为测试（同日补做，`tests/ts19_tm_port_test.c`）

19c 原本只能证明「`plat_tm.c` 编得过」。最容易在目标机上出错的几段（非对齐、宽度 3、16/32 位字节序）**一次都没执行过**——目标机字节序还是未确认项。补一个 PC 端行为测试把它按住：

| 项 | 做法 |
|---|---|
| 端口 | 同文件内实现 24 个 `tm_*`（NVM→静态数组、UDP→捕获、断点→数组、日志→计数），只做测试用 |
| 真内存 | `VirtualAlloc` 在 **0x01000000** 起拿 64 KB，让 `plat_tm.c` 的 `volatile` 指针直接读写。`0x00400000` 在本机被 exe 占用（`GetLastError=487`），所以基址是**运行时从 4 个候选里挑**，实在不行退回 `VirtualAlloc(NULL)` 并要求地址 < 4 GB |
| 断言 | **68 条**：对齐 1/2/4 往返、`u32` 落盘字节镜像（这条证明不换字节序）、非对齐 2/4、宽度 3、跨 4 KB 页、写后按字节回读、`premap` 回绕、NULL/宽度 0/5 守卫；断点 8 项转发与钳位、NVM 5 项（含空槽/擦除/提交/`boot_seq`/槽号越界/端口失败透传）、UDP 4 项、时间/临界区/日志/故障 9 项 |
| 判据 | `TM PORT TESTS: 68/68` |
| 有效性自检 | 把适配层非对齐分支故意改成「恒走大端」再跑 → `65/68`，`unaligned u16`/`width 3 unaligned`/`width 3 round trip` 三条报错。**测试抓得住错**，不是永远绿 |

```bash
mingw32-make -C shared/sitdbg/build test-tm-port
  -> TM PORT TESTS: 68/68  (mem base 0x01000000)
```

说明：宽度 4 的非对齐路径在大端/小端两种公式下**数学等价**，所以注入错误时它不报——这是正常的，能在目标机出事的正是宽度 2/3。

> 这条测试把 19c 从「语法过」升级成「行为过」。剩下的未知只有 OS 本身（24 条 `tm_*` 的事实），与 `plat_tm.c` 的代码逻辑无关了。
