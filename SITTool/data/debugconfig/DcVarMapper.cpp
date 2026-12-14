#include "DcVarMapper.h"
#include "../ElfAbiProbe.h"	// S14：目标 ABI 宽度表

#include <cstdio>

/* ------------------------------------------------------------------
 * 目标 ABI 尺寸表（ELF64 / AArch64，LP64）
 * 换 32 位目标时只改这一张表：long -> 4、long double -> 8
 * ------------------------------------------------------------------ */
int dcTargetTypeSize(int elfTypeInt)
{
	/* S14：不再自维护一张表 —— 与 PrimitiveTypeTool 共用 ElfAbiProbe 的唯一真相，
	   否则改一处漏一处，两边给出不同宽度。

	   注意 void 的语义差：PrimitiveTypeTool 里 "void" 沿用历史占位宽度 4
	   （只用于填 m_typeSize，没有实际取值含义）；而本层用 0 表示「不可映射」。
	   所以这里把 void 单独拦掉，不跟着共享表的 4 走。 */
	if (elfTypeInt == 24)	/* void */
	{
		return 0;
	}
	return elfAbiTypeSize(elfTypeInt, elfTargetIntModel());
}

int dcMaxVarBytes()
{
	return (int)SIT_TX_SLOTS_PER_PKT * (int)SIT_TX_SLOT_BYTES;
}

/* 原始类型 → 协议类型。失败时写 why（中文，界面直接显示）。 */
static bool mapBaseType(int typeInt, uint8_t &sitType, std::string *why)
{
	switch (typeInt)
	{
	case 0:
		sitType = (uint8_t)SIT_TYPE_U8;
		return true;

	case 1:
		/* char 的符号性随 ABI 变（AArch64 默认 unsigned），但字节数相同、不影响字节流。
		   这里沿用既有的 getValueWithTypeInt(typeInt==1) 解释（有符号），避免显示口径分裂。 */
		sitType = (uint8_t)SIT_TYPE_I8;
		return true;

	case 2:
		sitType = (uint8_t)SIT_TYPE_I8;
		return true;

	case 3:
	case 4:
		sitType = (uint8_t)SIT_TYPE_U16;
		return true;

	case 5:
	case 6:
	case 7:
		sitType = (uint8_t)SIT_TYPE_I16;
		return true;

	case 8:
		sitType = (uint8_t)SIT_TYPE_U32;
		return true;

	case 9:
	case 10:
		sitType = (uint8_t)SIT_TYPE_I32;
		return true;

	case 11:
	case 12:
	case 13:
	case 14:
	case 15:
		if (why != nullptr)
		{
			*why = "目标机是 64 位（AArch64），long 占 8 字节；采集协议没有 8 字节整型，无法采集";
		}
		return false;

	case 16:
	case 17:
	case 18:
	case 19:
	case 20:
		if (why != nullptr)
		{
			*why = "long long 占 8 字节；采集协议没有 8 字节整型，无法采集";
		}
		return false;

	case 21:
		sitType = (uint8_t)SIT_TYPE_F32;
		return true;

	case 22:
		sitType = (uint8_t)SIT_TYPE_F64;
		return true;

	case 23:
		if (why != nullptr)
		{
			*why = "目标机 long double 占 16 字节；协议只支持 8 字节的 f64";
		}
		return false;

	case 24:
		if (why != nullptr)
		{
			*why = "void 不是可取值/可写入的变量";
		}
		return false;

	default:
		if (why != nullptr)
		{
			*why = "未知的原始类型编号";
		}
		return false;
	}
}

bool dcMapVarToSit(const DcVarSource &src, DcVarMapped &out, std::string *why)
{
	out = DcVarMapped();
	if (why != nullptr)
	{
		why->clear();
	}

	/* 四类"选错了"的形态：报清楚原因，别让用户对着红标猜 */
	if (src.isPointer)
	{
		if (why != nullptr)
		{
			*why = "指针变量不能直接采集/写回；请选择它指向的变量";
		}
		return false;
	}
	if (src.isBitField)
	{
		if (why != nullptr)
		{
			*why = "位域变量不能按字节采集；请选择它所在的整型变量";
		}
		return false;
	}
	if (src.isStruct)
	{
		if (why != nullptr)
		{
			*why = "整个结构体不能作为一条条目；请展开后选其中的成员";
		}
		return false;
	}

	const int baseSize = dcTargetTypeSize(src.elfTypeInt);
	uint8_t sitType = 0;
	if (!mapBaseType(src.elfTypeInt, sitType, why) || baseSize <= 0)
	{
		if (why != nullptr && why->empty())
		{
			*why = "该类型在目标机上的宽度未知，无法映射";
		}
		return false;
	}

	/* 上位机 ABI 与目标 ABI 的偏差：只提示，不参与计算。
	   典型是 long：上位机 Windows 报 4，目标 AArch64 实为 8。 */
	out.abiSizeMismatch = (src.reportedSize > 0 && src.reportedSize != baseSize);

	if (!src.isArray)
	{
		out.type = sitType;
		out.width = (uint8_t)baseSize;
		return true;
	}

	/* ---- 数组整块 ---- */
	if (src.arrayCount == 0)
	{
		if (why != nullptr)
		{
			*why = "数组元素个数为 0，无法计算采集宽度";
		}
		return false;
	}

	const uint64_t total = (uint64_t)baseSize * src.arrayCount;
	const int maxBytes = dcMaxVarBytes();
	if (total > (uint64_t)maxBytes)
	{
		if (why != nullptr)
		{
			char buf[256];
			snprintf(buf, sizeof(buf),
					 "数组整块 %llu 字节，超过单条上限 %d 字节；请拆分后分别采集",
					 (unsigned long long)total, maxBytes);
			*why = buf;
		}
		return false;
	}

	out.type = (uint8_t)SIT_TYPE_ARRAY;
	out.width = (uint8_t)total;
	return true;
}

/* ------------------------------------------------------------------
 * 大数组切片（S16 / Q-08）
 * ------------------------------------------------------------------ */

namespace
{

/* baseName 里 "[]" 的个数 */
int countArrayPlaceholders(const std::string &baseName)
{
	int count = 0;
	for (size_t i = 0; i + 1 < baseName.size(); ++i)
	{
		if (baseName[i] == '[' && baseName[i + 1] == ']')
		{
			++count;
		}
	}
	return count;
}

/*
	块名：
	  一维（名字以 "[]" 结尾）→ a[0...13] / a[7]，与 ELF 解析层已有的区间写法一致
	  多维（a[][]）           → a[][] (0..55)，用字节区间标注；
	                            多维跨行切片没有"一维下标"能表达，名字只作标注，
	                            真正定位靠 addr + byteOffset
*/
std::string makeChunkName(const std::string &baseName, int placeholderCount,
						  uint64_t firstElem, uint64_t lastElem,
						  uint64_t byteOffset, uint64_t byteWidth)
{
	char buf[512];

	if (placeholderCount == 1 && baseName.size() >= 2
		&& baseName.compare(baseName.size() - 2, 2, "[]") == 0)
	{
		const std::string prefix = baseName.substr(0, baseName.size() - 2);
		if (firstElem == lastElem)
		{
			snprintf(buf, sizeof(buf), "%s[%llu]", prefix.c_str(), (unsigned long long)firstElem);
		}
		else
		{
			snprintf(buf, sizeof(buf), "%s[%llu...%llu]", prefix.c_str(),
					 (unsigned long long)firstElem, (unsigned long long)lastElem);
		}
		return std::string(buf);
	}

	snprintf(buf, sizeof(buf), "%s (byte %llu..%llu)", baseName.c_str(),
			 (unsigned long long)byteOffset, (unsigned long long)(byteOffset + byteWidth - 1));
	return std::string(buf);
}

}	// namespace

int dcSplitArrayIntoChunks(int elfTypeInt, uint64_t elementCount, const std::string &baseName,
						   std::vector<DcVarChunk> &out, bool *truncated /*= nullptr*/,
						   int maxChunks /*= 256*/, std::string *why /*= nullptr*/)
{
	out.clear();
	if (truncated != nullptr)
	{
		*truncated = false;
	}
	if (why != nullptr)
	{
		why->clear();
	}

	uint8_t elementType = 0;
	std::string typeWhy;
	if (!mapBaseType(elfTypeInt, elementType, &typeWhy))
	{
		if (why != nullptr)
		{
			*why = typeWhy;
		}
		return 0;
	}

	const int elementSize = dcTargetTypeSize(elfTypeInt);
	if (elementSize <= 0)
	{
		if (why != nullptr)
		{
			*why = "元素类型在目标机上的宽度未知，无法切片";
		}
		return 0;
	}

	if (elementCount == 0)
	{
		if (why != nullptr)
		{
			*why = "数组元素个数为 0，无法切片";
		}
		return 0;
	}

	const int maxBytes = dcMaxVarBytes();
	if (elementSize > maxBytes)
	{
		if (why != nullptr)
		{
			char buf[256];
			snprintf(buf, sizeof(buf),
					 "单个元素就占 %d 字节，超过单条上限 %d 字节，切片也装不下",
					 elementSize, maxBytes);
			*why = buf;
		}
		return 0;
	}

	if (maxChunks <= 0)
	{
		maxChunks = 1;
	}

	/* 每块放几个元素：按元素对齐，不能出现"半个元素" */
	const uint64_t perChunk = (uint64_t)(maxBytes / elementSize);
	const uint64_t totalChunks = (elementCount + perChunk - 1) / perChunk;
	const int chunkCount = (totalChunks > (uint64_t)maxChunks) ? maxChunks : (int)totalChunks;

	if (truncated != nullptr)
	{
		*truncated = (totalChunks > (uint64_t)chunkCount);
	}

	const int placeholderCount = countArrayPlaceholders(baseName);

	for (int k = 0; k < chunkCount; ++k)
	{
		const uint64_t firstElem = (uint64_t)k * perChunk;
		uint64_t lastElem = firstElem + perChunk - 1;
		if (lastElem >= elementCount)
		{
			lastElem = elementCount - 1;
		}

		DcVarChunk chunk;
		chunk.byteOffset = firstElem * (uint64_t)elementSize;
		chunk.width = (uint8_t)((lastElem - firstElem + 1) * (uint64_t)elementSize);
		/* 只剩一个元素时给元素类型，这样它还能按标量显示/画曲线；
		   多个元素才用 ARRAY（协议只按"宽度拷贝"，类型不进计算） */
		chunk.type = (firstElem == lastElem) ? elementType : (uint8_t)SIT_TYPE_ARRAY;
		chunk.name = makeChunkName(baseName, placeholderCount, firstElem, lastElem,
								   chunk.byteOffset, chunk.width);

		out.push_back(chunk);
	}

	return chunkCount;
}
