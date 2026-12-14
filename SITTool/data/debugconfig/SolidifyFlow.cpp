#include "SolidifyFlow.h"
#include <cstdio>

/* ---- 大端写入 ---- */

static void putBE32(uint8_t *p, uint32_t v)
{
	p[0] = uint8_t(v >> 24);
	p[1] = uint8_t(v >> 16);
	p[2] = uint8_t(v >> 8);
	p[3] = uint8_t(v);
}

/* ---- 表 8 负载构造 ---- */

std::vector<uint8_t> SolidifyFlow::buildHeader(uint32_t totalBytes, uint32_t offset, uint32_t dataLen)
{
	std::vector<uint8_t> out(kPayloadHeaderLen, 0);
	putBE32(&out[0], totalBytes);	// 总字节数
	putBE32(&out[4], offset);		// 偏移量
	putBE32(&out[8], dataLen);		// 数据长度
	return out;
}

std::vector<uint8_t> SolidifyFlow::buildPayload(uint32_t totalBytes, uint32_t offset,
                                                const uint8_t *data, uint32_t dataLen)
{
	if (dataLen > kMaxDataPerFrag)
	{
		return std::vector<uint8_t>();	// 单片超 1024：调用方必须再切
	}
	if (dataLen > 0 && data == nullptr)
	{
		return std::vector<uint8_t>();
	}
	if (offset + dataLen > totalBytes && dataLen > 0)
	{
		return std::vector<uint8_t>();	// 越过映像末尾
	}

	std::vector<uint8_t> out(kPayloadHeaderLen + dataLen, 0);
	putBE32(&out[0], totalBytes);
	putBE32(&out[4], offset);
	putBE32(&out[8], dataLen);
	if (dataLen > 0)
	{
		for (uint32_t i = 0; i < dataLen; i++)
		{
			out[kPayloadHeaderLen + i] = data[i];
		}
	}
	return out;
}

/* ---- 分片规划 ---- */

uint32_t SolidifyFlow::fragmentCount(uint32_t totalBytes)
{
	if (totalBytes == 0) return 0;
	return (totalBytes + kMaxDataPerFrag - 1) / kMaxDataPerFrag;
}

uint32_t SolidifyFlow::fragmentOffset(uint32_t fragIdx)
{
	return fragIdx * kMaxDataPerFrag;
}

uint32_t SolidifyFlow::fragmentDataLen(uint32_t fragIdx, uint32_t totalBytes)
{
	const uint32_t off = fragmentOffset(fragIdx);
	if (off >= totalBytes) return 0;

	const uint32_t remain = totalBytes - off;
	return (remain < kMaxDataPerFrag) ? remain : kMaxDataPerFrag;
}

/* ---- 预检 ---- */

SolidifyFlow::PrecheckResult SolidifyFlow::precheck(uint32_t totalBytes, uint32_t capacityBytes,
                                                    uint32_t address)
{
	PrecheckResult r;
	r.totalBytes = totalBytes;
	r.fragmentCount = fragmentCount(totalBytes);

	if (totalBytes == 0)
	{
		r.ok = false;
		r.reason = "固化映像为空（0 字节）";
		return r;
	}

	if (address == 0)
	{
		r.ok = false;
		r.reason = "未选定固化起始地址";
		return r;
	}

	/* capacityBytes == 0 表示"容量未知"（0x11 回复格式待飞控方给出），此时不做容量判断 */
	if (capacityBytes > 0 && totalBytes > capacityBytes)
	{
		char buf[192];
		snprintf(buf, sizeof(buf),
		         "映像 %u 字节超过目标可用空间 %u 字节",
		         (unsigned)totalBytes, (unsigned)capacityBytes);
		r.ok = false;
		r.reason = buf;
		return r;
	}

	if (r.fragmentCount == 0)
	{
		r.ok = false;
		r.reason = "分片数为 0";
		return r;
	}

	/* 帧内"总包数"是 u32，理论不会溢出；这里只挡明显异常 */
	if (r.fragmentCount > 1000000u)
	{
		r.ok = false;
		r.reason = "分片数异常（>1000000）";
		return r;
	}

	r.ok = true;
	char buf[192];
	snprintf(buf, sizeof(buf),
	         "%u 字节 / %u 片（每片 ≤%u 字节）",
	         (unsigned)totalBytes, (unsigned)r.fragmentCount, (unsigned)kMaxDataPerFrag);
	r.reason = buf;
	return r;
}

/* ---- 阶段名 ---- */

const char *SolidifyFlow::stageName(Stage s)
{
	switch (s)
	{
	case StageIdle:       return "未开始";
	case StageSpaceQuery: return "① 空间查询";
	case StagePrecheck:   return "② 预检";
	case StageWriting:    return "③ 分片写入";
	case StageVerify:     return "④ 校验回执";
	case StageDone:       return "完成";
	case StageFailed:     return "失败";
	default:              return "未知阶段";
	}
}

int SolidifyFlow::stageOrdinal(Stage s)
{
	switch (s)
	{
	case StageSpaceQuery: return 1;
	case StagePrecheck:   return 2;
	case StageWriting:    return 3;
	case StageVerify:     return 4;
	default:              return 0;
	}
}
