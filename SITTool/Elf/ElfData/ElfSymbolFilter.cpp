#include "ElfSymbolFilter.h"

#include <string.h>

namespace
{
	bool isObjectType(const char *type)
	{
		/* readelf 的 Type 列只有 5 种取值，直接比字符串比枚举更省事；
		   不用 strcmp 的返回值当 bool，避免 "看起来对、实际反了" */
		return type != nullptr && strcmp(type, "OBJECT") == 0;
	}

	bool hasPlacement(const char *ndx, unsigned long long address)
	{
		/* UND：本文件未定义（外部引用）；ABS：绝对值符号；COM：未分配公共块。
		   这三类都没有"段 + 偏移"意义上的地址，gdb 取不到 &()。 */
		if (ndx == nullptr)
		{
			return false;
		}
		if (strcmp(ndx, "UND") == 0 || strcmp(ndx, "ABS") == 0 || strcmp(ndx, "COM") == 0)
		{
			return false;
		}
		return address != 0;
	}

	bool startsWith(const char *text, const char *prefix)
	{
		if (text == nullptr || prefix == nullptr)
		{
			return false;
		}
		const size_t prefixLen = strlen(prefix);
		if (prefixLen == 0)
		{
			return true;
		}
		return strncmp(text, prefix, prefixLen) == 0;
	}

	bool containsChar(const char *text, char c)
	{
		if (text == nullptr)
		{
			return false;
		}
		return strchr(text, c) != nullptr;
	}
}

ElfSymbolClass elfClassifySymbol(const ElfSymbolView &symbol)
{
	/* 1. 只认 OBJECT：FUNC 是函数、NOTYPE 是汇编标号/未定类型、SECTION/FILE 是节与文件名 */
	if (!isObjectType(symbol.type))
	{
		return ElfSymSkipNotObject;
	}

	/* 2. 没有名字的符号无法被 gdb 引用 */
	if (symbol.name == nullptr || symbol.name[0] == '\0')
	{
		return ElfSymSkipNoName;
	}

	/* 3. 没有落段或地址为 0 */
	if (!hasPlacement(symbol.ndx, symbol.address))
	{
		return ElfSymSkipUndefined;
	}

	/* 4. 宽度为 0 的不是用户变量（链接器/编译器造的占位符号都是 0） */
	if (symbol.size <= 0)
	{
		return ElfSymSkipZeroSize;
	}

	/* 5. C++ mangled：_Z 前缀。本项目上位机只处理 C 变量，RTTI/vtable 一律不是目标 */
	if (startsWith(symbol.name, "_Z"))
	{
		return ElfSymSkipCxxMangled;
	}

	/* 6. 符号版本后缀：stdout@@GLIBC_2.17 —— gdb 里要写 stdout，带 @ 的写法 ptype 会失败 */
	if (containsChar(symbol.name, '@'))
	{
		return ElfSymSkipVersioned;
	}

	/* 7. 带点的名字都不是 C 标识符：编译器生成的局部静态（completed.7761）、
	      DWARF 引用（DW.ref.__gxx_personality_v0）都属于这一类 */
	if (containsChar(symbol.name, '.'))
	{
		return ElfSymSkipDottedName;
	}

	/* 8. 双下划线开头：工具链内部符号 */
	if (startsWith(symbol.name, "__"))
	{
		return ElfSymSkipToolchain;
	}

	/* 9. 其余全部收下：GLOBAL 与 LOCAL 都要，LOCAL 才是 static 文件作用域变量 */
	return ElfSymKeep;
}

void elfCountSymbolClass(ElfSymbolFilterStat &stat, ElfSymbolClass cls)
{
	stat.total++;

	switch (cls)
	{
	case ElfSymKeep:			stat.keep++;			break;
	case ElfSymSkipNotObject:	stat.notObject++;		break;
	case ElfSymSkipNoName:		stat.noName++;			break;
	case ElfSymSkipUndefined:	stat.undefined++;		break;
	case ElfSymSkipZeroSize:	stat.zeroSize++;		break;
	case ElfSymSkipCxxMangled:	stat.cxxMangled++;		break;
	case ElfSymSkipVersioned:	stat.versioned++;		break;
	case ElfSymSkipDottedName:	stat.dottedName++;		break;
	case ElfSymSkipToolchain:	stat.toolchain++;		break;
	case ElfSymSkipDuplicate:	stat.duplicate++;		break;
	default:											break;
	}
}

const char *elfSymbolClassName(ElfSymbolClass cls)
{
	switch (cls)
	{
	case ElfSymKeep:			return "变量";
	case ElfSymSkipNotObject:	return "非 OBJECT（函数/标号/节）";
	case ElfSymSkipNoName:		return "无名字";
	case ElfSymSkipUndefined:	return "未落段（UND/ABS/COM 或地址为 0）";
	case ElfSymSkipZeroSize:	return "宽度为 0";
	case ElfSymSkipCxxMangled:	return "C++ mangled";
	case ElfSymSkipVersioned:	return "带符号版本";
	case ElfSymSkipDottedName:	return "带点（编译器生成）";
	case ElfSymSkipToolchain:	return "工具链内部符号";
	case ElfSymSkipDuplicate:	return "同名重复";
	default:					return "未知";
	}
}
