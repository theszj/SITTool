#include "DcPointDerive.h"

#include <map>

namespace
{
void addErr(std::vector<DcError> &errors, DcGroup group, int index,
			DcErrorCode code, const char *field)
{
	DcError e;
	e.group = group;
	e.index = index;
	e.code = code;
	e.field = field;
	errors.push_back(e);
}

/* 由三类引用反推功能位：有谁引用就开哪一位；都没引用就是 0（仅心跳）。 */
uint8_t deriveDutyMask(const DcPpUsage &usage)
{
	uint8_t mask = 0;
	if (usage.sampleCount > 0)
	{
		mask = (uint8_t)(mask | DC_DUTY_SAMPLE);
	}
	if (usage.writeCount > 0)
	{
		mask = (uint8_t)(mask | DC_DUTY_WRITE);
	}
	if (usage.waveCount > 0)
	{
		mask = (uint8_t)(mask | DC_DUTY_INJECT);
	}
	return mask;
}

/* 心跳点编号合法性：-1 表示未给出，其余按 u8 处理 */
bool heartbeatValid(int ppId)
{
	return (ppId >= 0) && (ppId <= 255);
}
}

std::vector<DcPpUsage> dcCollectPpUsage(const DebugConfig &cfg, const PlatformProfile &profile)
{
	std::map<uint8_t, DcPpUsage> acc;
	size_t i;

	for (i = 0; i < cfg.samples.size(); ++i)
	{
		const uint8_t ppId = cfg.samples[i].ppId;
		DcPpUsage &u = acc[ppId];
		u.ppId = ppId;
		u.sampleCount += 1;
	}

	for (i = 0; i < cfg.writes.size(); ++i)
	{
		const uint8_t ppId = cfg.writes[i].ppId;
		DcPpUsage &u = acc[ppId];
		u.ppId = ppId;
		u.writeCount += 1;
	}

	for (i = 0; i < cfg.waves.size(); ++i)
	{
		const uint8_t ppId = cfg.waves[i].ppId;
		DcPpUsage &u = acc[ppId];
		u.ppId = ppId;
		u.waveCount += 1;
	}

	/* 心跳点每周期必须命中，与三类条目无关，也要进 points[] 才能拿到地址 */
	if (heartbeatValid(profile.heartbeat.entryPpId))
	{
		const uint8_t ppId = (uint8_t)profile.heartbeat.entryPpId;
		DcPpUsage &u = acc[ppId];
		u.ppId = ppId;
		u.fromHeartbeat = true;
	}
	if (heartbeatValid(profile.heartbeat.exitPpId))
	{
		const uint8_t ppId = (uint8_t)profile.heartbeat.exitPpId;
		DcPpUsage &u = acc[ppId];
		u.ppId = ppId;
		u.fromHeartbeat = true;
	}

	std::vector<DcPpUsage> out;

	/* 1) 平台表登记顺序：与旧手工表"导入程序点"的顺序一致，保证字节流可复现 */
	for (i = 0; i < profile.points.size(); ++i)
	{
		const ProfilePoint &point = profile.points[i];
		std::map<uint8_t, DcPpUsage>::iterator it = acc.find(point.ppId);
		if (it == acc.end())
		{
			continue;
		}

		DcPpUsage usage = it->second;
		usage.inProfile = true;
		usage.addr = point.addr;
		usage.prio = point.prio;
		usage.addrSource = point.addrSource;
		usage.dutyMask = deriveDutyMask(usage);
		out.push_back(usage);

		acc.erase(it);
	}

	/* 2) 平台表没登记却被引用的点：addr 留 0，交给地址门禁报"未在平台配置中登记"。
	      这里仍要进 points[]，否则引用它的条目会先被 PP_NOT_ENABLED 拦住，
	      错误信息指向错误的方向。顺序按 ppId 升序，结果确定。 */
	for (std::map<uint8_t, DcPpUsage>::const_iterator it = acc.begin(); it != acc.end(); ++it)
	{
		DcPpUsage usage = it->second;
		usage.inProfile = false;
		usage.addr = 0;
		usage.prio = 0;
		usage.addrSource = DC_ADDR_SRC_UNKNOWN;
		usage.dutyMask = deriveDutyMask(usage);
		out.push_back(usage);
	}

	return out;
}

bool dcDerivePoints(const DebugConfig &cfg, const PlatformProfile &profile,
					std::vector<PpItem> &points, std::vector<DcError> &errors)
{
	errors.clear();
	points.clear();

	const std::vector<DcPpUsage> usage = dcCollectPpUsage(cfg, profile);

	for (size_t i = 0; i < usage.size(); ++i)
	{
		PpItem item;
		item.ppId = usage[i].ppId;
		item.addr = usage[i].addr;							// 未登记 / 未确认 -> 0，由地址门禁拦
		item.enable = true;									// 进了集合即启用
		item.prio = usage[i].prio;
		item.triggerCycle = DC_TRIGGER_CYCLE_DISABLED;		// 本期恒 0（台账 D-02）
		item.dutyMask = usage[i].dutyMask;					// 允许为 0：仅心跳
		points.push_back(item);
	}

	/* 硬件断点上限：limit=0 表示未测定，不检查（与 slotCapacity=0 同口径，
	   不在没有依据的情况下编造上限）。 */
	const int limit = (int)profile.breakpoint.limit;
	if (limit > 0 && (int)points.size() > limit)
	{
		addErr(errors, DC_GROUP_POINTS, -1, DC_E_PP_OVER_BP_LIMIT, "points");
	}

	return errors.empty();
}

void dcApplyDerivedPoints(DebugConfig &cfg, const PlatformProfile &profile,
						  std::vector<DcError> &errors)
{
	std::vector<PpItem> points;
	dcDerivePoints(cfg, profile, points, errors);
	cfg.points.swap(points);
}

std::string dcDutyMaskText(uint8_t dutyMask)
{
	std::string text;

	if ((dutyMask & DC_DUTY_SAMPLE) != 0)
	{
		text += "采集";
	}
	if ((dutyMask & DC_DUTY_WRITE) != 0)
	{
		if (!text.empty())
		{
			text += "+";
		}
		text += "写回";
	}
	if ((dutyMask & DC_DUTY_INJECT) != 0)
	{
		if (!text.empty())
		{
			text += "+";
		}
		text += "注入";
	}

	if (text.empty())
	{
		text = "仅心跳";
	}
	return text;
}
