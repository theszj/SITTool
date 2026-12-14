#pragma once

/*
	ElfSymbolFilter —— readelf 符号表 → "可选变量" 的筛选规则（S15 / Q-01·Q-03）

	为什么单独一层：
	  SymbolTableInfo.cpp 是既有 GBK 文件，规则写在里面既不好读也不好测。
	  这里只回答一个问题："这一个符号该不该进候选变量表，不该进是因为哪一条"，
	  纯 C++（无 Qt、无 Q_OBJECT），可以用 g++ 独立单测。

	筛掉的顺序（同时也是计数顺序）：
	  1. Type != OBJECT              → 不是变量（FUNC / NOTYPE / SECTION / FILE 全在这里）
	  2. 名字为空                     → 没有名字就无法 gdb ptype / p &()
	  3. Ndx 是 UND/ABS/COM 或地址 0  → 没分到段里，取不到地址
	  4. Size <= 0                   → 没有宽度，读写长度无从确定（__dso_handle、__TMC_END__ 都是 0）
	  5. 名字以 _Z 开头               → C++ mangled（RTTI / vtable / typeinfo），不是用户变量
	  6. 名字含 @                     → 符号版本（stdout@@GLIBC_2.17），gdb 不认这种写法
	  7. 名字含 .                     → C/C++ 标识符不含点；带点的是编译器生成
	                                   （completed.7761、channel_id_str.4716、DW.ref.__gxx_personality_v0）
	  8. 名字以 __ 开头               → 工具链内部符号（__FRAME_END__、__dso_handle）
	  9. 同名重复                     → 保留第一个（static 变量跨编译单元可能同名，见文档限制）

	两种绑定都收：GLOBAL（普通全局）与 LOCAL（static 文件作用域）。
	只收 GLOBAL 会把嵌入式工程里最常见的 `static int g_xxx;` 全部漏掉 —— 这正是 Q-03 的主因。

	本层只看"语法特征"，不猜语义。真正的"有没有调试信息"由 gdb ptype 决定：
	`type = <data variable, no debug info>` 在解析阶段就被丢掉，并在日志里留计数。
*/

enum ElfSymbolClass
{
	ElfSymKeep = 0,
	ElfSymSkipNotObject,
	ElfSymSkipNoName,
	ElfSymSkipUndefined,
	ElfSymSkipZeroSize,
	ElfSymSkipCxxMangled,
	ElfSymSkipVersioned,
	ElfSymSkipDottedName,
	ElfSymSkipToolchain,
	ElfSymSkipDuplicate
};

/* readelf -sW 一行拆出来的字段（全部按原样传，不做 Qt 转换） */
struct ElfSymbolView
{
	const char *type;	/* Type 列：OBJECT / FUNC / NOTYPE / SECTION / FILE */
	const char *bind;	/* Bind 列：GLOBAL / LOCAL / WEAK（本层不参与判定，留给日志） */
	const char *ndx;	/* Ndx 列：数字 / UND / ABS / COM */
	const char *name;	/* Name 列 */
	unsigned long long address;	/* Value 列（十六进制已解析） */
	long long size;		/* Size 列 */
};

/* 一次筛选的计数结果；total = 所有分支之和 */
struct ElfSymbolFilterStat
{
	int total = 0;		/* 符号表条目总数 */
	int keep = 0;		/* 进入候选（会被拿去 gdb ptype） */
	int notObject = 0;
	int noName = 0;
	int undefined = 0;
	int zeroSize = 0;
	int cxxMangled = 0;
	int versioned = 0;
	int dottedName = 0;
	int toolchain = 0;
	int duplicate = 0;
};

/* 判定单个符号（不含"同名重复"，那条要调用方维护"已出现过"的集合） */
ElfSymbolClass elfClassifySymbol(const ElfSymbolView &symbol);

/* 计数：total 与对应分支各 +1（传 ElfSymKeep 时 keep +1） */
void elfCountSymbolClass(ElfSymbolFilterStat &stat, ElfSymbolClass cls);

/* 中文短名，供日志/提示用 */
const char *elfSymbolClassName(ElfSymbolClass cls);
