#include "DebugStatus.h"

#include "../../../shared/proto/proto_def.h"
#include "../../../shared/proto/crc16.h"

namespace
{
	uint16_t readBE16(const uint8_t *p)
	{
		return (uint16_t)((uint16_t(p[0]) << 8) | uint16_t(p[1]));
	}

	uint32_t readBE32(const uint8_t *p)
	{
		return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
			   (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
	}
}

DbgStatusParseResult dbgStatusParse(const uint8_t *payload, size_t len,
									int expectCpuId, DebugStatus &out,
									bool verifyCrc)
{
	if (payload == NULL || len < (size_t)SIT_DBG_STATUS_LEN)
	{
		return DBG_ST_TOO_SHORT;
	}

	if (readBE16(payload) != (uint16_t)SIT_DBG_STATUS_MAGIC)
	{
		return DBG_ST_BAD_MAGIC;
	}

	/* 未知版本不猜：宁可显示"版本 N 不支持"，也不要按 v1 解出一堆假值 */
	const uint8_t ver = payload[2];
	if (ver != (uint8_t)SIT_DBG_STATUS_VER)
	{
		return DBG_ST_BAD_VER;
	}

	const int cpuId = int(payload[3]);
	if (expectCpuId >= 0 && cpuId != expectCpuId)
	{
		return DBG_ST_BAD_CPU;
	}

	if (verifyCrc)
	{
		const uint16_t want = readBE16(payload + 27);
		const uint16_t got = crc16_ccitt(payload, (size_t)27);
		if (want != got)
		{
			return DBG_ST_BAD_CRC;
		}
	}

	DebugStatus st;
	st.cpuId = cpuId;
	st.ver = ver;
	st.state = payload[4];
	st.flags = payload[5];
	st.goState = payload[6];
	st.bpUsed = payload[7];
	st.bpLimit = payload[8];
	st.unregMask = readBE16(payload + 9);
	st.missMask = readBE16(payload + 11);
	st.bootSeq = readBE32(payload + 13);
	st.configSeq = readBE32(payload + 17);
	st.cycleCounter = readBE32(payload + 21);
	st.txDrop = readBE16(payload + 25);

	out = st;
	return DBG_ST_OK;
}

const char *dbgStatusParseText(DbgStatusParseResult result)
{
	switch (result)
	{
	case DBG_ST_OK:			return "正常";
	case DBG_ST_TOO_SHORT:	return "长度不足 29 字节";
	case DBG_ST_BAD_MAGIC:	return "magic 不符（应为 0x4453）";
	case DBG_ST_BAD_VER:	return "版本不支持";
	case DBG_ST_BAD_CPU:	return "CPU 号与帧头不一致";
	case DBG_ST_BAD_CRC:	return "CRC16 校验失败";
	default:				return "未知错误";
	}
}

const char *dbgStateName(uint8_t state)
{
	switch (state)
	{
	case SIT_DBG_STATE_BOOT:		return "上电初始化";
	case SIT_DBG_STATE_READY:		return "就绪";
	case SIT_DBG_STATE_RUN:			return "运行中";
	case SIT_DBG_STATE_DEGRADED:	return "降级运行";
	case SIT_DBG_STATE_SAFE_MODE:	return "安全模式";
	case SIT_DBG_STATE_FAULT:		return "故障";
	default:						return "未知状态";
	}
}

std::string dbgFlagsText(uint8_t flags)
{
	if (flags == 0)
	{
		return "无";
	}

	std::string text;
	const struct
	{
		uint8_t mask;
		const char *name;
	} kItems[] =
	{
		{ SIT_DBG_FLAG_CONFIG_VALID, "配置有效" },
		{ SIT_DBG_FLAG_DEGRADED,     "断点降级" },
		{ SIT_DBG_FLAG_SAFE_MODE,    "安全模式" },
		{ SIT_DBG_FLAG_NVM_ERR,      "NVM 异常" },
		{ SIT_DBG_FLAG_PRE_ERR,      "前置段超时" },
		{ SIT_DBG_FLAG_HOOK_ERR,     "钩子回调异常" },
		{ SIT_DBG_FLAG_GO_ACTIVE,    "GO 已放行" }
	};

	for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i)
	{
		if ((flags & kItems[i].mask) == 0)
		{
			continue;
		}
		if (!text.empty())
		{
			text += "|";
		}
		text += kItems[i].name;
	}

	/* 未定义的位也要显式说出来，否则"少了一个标志"永远查不出来 */
	if ((flags & (uint8_t)~0x7Fu) != 0)
	{
		if (!text.empty())
		{
			text += "|";
		}
		text += "未定义位";
	}

	return text;
}

bool dbgBpApplicable(uint8_t bpLimit)
{
	return bpLimit != (uint8_t)SIT_DBG_BP_NA;
}
