#include "PlatformProfile.h"

#include <stdio.h>
#include <stdlib.h>

#include "MiniXml.h"

/* ------------------------------------------------------------------
 * 内部工具
 * ------------------------------------------------------------------ */

static void addErr(std::vector<DcError> &errors, DcGroup group, int index,
				   DcErrorCode code, const char *field)
{
	DcError e;
	e.group = group;
	e.index = index;
	e.code = code;
	e.field = field;
	errors.push_back(e);
}

/* 是否为"空文本"（全空白也算空：只有注释/空行的文件不该被当成合法配置） */
static bool isBlankText(const std::string &s)
{
	for (size_t i = 0; i < s.size(); ++i)
	{
		const char c = s[i];
		if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
		{
			return false;
		}
	}
	return true;
}

/* 可选字符串属性；不存在返回空串 */
static std::string optStr(const XmlNode &n, const char *a)
{
	const std::string *v = n.attr(a);
	return (v == NULL) ? std::string() : *v;
}

/* 布尔属性："1"/"true"（大小写不敏感）-> true，"0"/"false" -> false。
   返回 false 表示值无法识别（调用方按"最不信任"方向取值）。 */
static bool parseBoolText(const std::string &text, bool &out)
{
	if (text == "1" || text == "true" || text == "True" || text == "TRUE")
	{
		out = true;
		return true;
	}
	if (text == "0" || text == "false" || text == "False" || text == "FALSE")
	{
		out = false;
		return true;
	}
	return false;
}

/* 定义域 [0,1] 的比例值。非法 / NaN 一律拒绝（NaN 的比较均为 false，天然被拒）。 */
static bool parseRatioText(const std::string &text, double &out)
{
	if (text.empty())
	{
		return false;
	}
	char *end = NULL;
	const double v = strtod(text.c_str(), &end);
	if (end == text.c_str() || end == NULL || *end != '\0')
	{
		return false;
	}
	if (!(v >= 0.0 && v <= 1.0))
	{
		return false;
	}
	out = v;
	return true;
}

/* addrSource 三态字符串 -> 枚举。只认这三个值，别的一律拒绝（不猜）。 */
static bool parseAddrSourceText(const std::string &text, DcAddrSource &out)
{
	if (text == "placeholder")
	{
		out = DC_ADDR_SRC_PLACEHOLDER;
		return true;
	}
	if (text == "from-vendor")
	{
		out = DC_ADDR_SRC_FROM_VENDOR;
		return true;
	}
	if (text == "verified")
	{
		out = DC_ADDR_SRC_VERIFIED;
		return true;
	}
	return false;
}

/* ---- 取值域白名单（U8 遗留 §6.1）------------------------------------
   只校验**非空**值：空串/缺失 = 未声明，走 F5 的默认值通路，绝不报错；
   非空且不在表内 -> DC_E_PROFILE_BAD_VALUE，原值保留不回写（供 U16 回显）。
   注意 ResumeStrategy 必须含 "unresolved"：example 注释的"取值"清单
   （:59/61/63）没列它，但 example:67 与随包实例实际在用，漏了就会把
   我们自己的发布配置拒掉。
   另：Point/@role 与 PcSemantics/@mode 刻意不做白名单（前者无代码消费、
   后者整元素未解析），别"顺手"加上。 */
static bool checkEnumAttr(const XmlNode &node, const char *attrName,
						  const char *const allowed[], size_t allowedCount,
						  const char *field, std::vector<DcError> &errors,
						  DcGroup group = DC_GROUP_GENERAL, int index = -1)
{
	const std::string *v = node.attr(attrName);
	if (v == NULL || v->empty())
	{
		return true;	/* 空/缺失 = 未声明，交调用方按 F5 兜底 */
	}
	size_t i;
	for (i = 0; i < allowedCount; ++i)
	{
		if (*v == allowed[i])
		{
			return true;
		}
	}
	/* 不 trim、不改写原值：拼写错误必须停在报错上，不能被"纠正"成合法值 */
	addErr(errors, group, index, DC_E_PROFILE_BAD_VALUE, field);
	return false;
}

static const char *const kInsnKindValues[] = { "nop_anchor", "business_insn" };
static const char *const kResumeModeValues[] = { "nop_skip", "single_step_rearm", "os_managed", "unresolved" };
static const char *const kHookModeValues[] = { "os_api", "vector_patch", "trampoline", "unresolved" };
static const char *const kWaveModeValues[] = { "fixed_q", "soft_float", "offline_table" };
static const char *const kGoModeValues[] = { "auto", "manual" };
static const char *const kBeatModeValues[] = { "auto", "manual" };

/* 有序去重追加（ppId 按下标遍历顺序 push，天然有序；这里只挡重复） */
static void pushUnique(std::vector<uint8_t> &v, uint8_t ppId)
{
	for (size_t i = 0; i < v.size(); ++i)
	{
		if (v[i] == ppId)
		{
			return;
		}
	}
	v.push_back(ppId);
}

/* ------------------------------------------------------------------
 * 解析：各段
 * ------------------------------------------------------------------ */

/* schemaVersion：必需；且只认 2（03 号文修订版的版本号） */
static void parseSchemaVersion(const XmlNode &root, PlatformProfile &out,
							   std::vector<DcError> &errors)
{
	const std::string *v = root.attr("schemaVersion");
	if (v == NULL)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "schemaVersion");
		out.sourceNote = "缺少必需属性 schemaVersion";
		return;
	}
	uint32_t ver = 0;
	if (!parseU32(*v, ver))
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "schemaVersion");
		out.sourceNote = "schemaVersion 不是合法数字：" + *v;
		return;
	}
	if (ver != 2u)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_VERSION_UNSUPPORTED, "schemaVersion");
		out.sourceNote = "schemaVersion 不受支持（只认 2）";
		return;
	}
	out.schemaVersion = (int)ver;
}

/* Timing：cycleUs 必需；三个比例缺失只提示（有 bootProvisional 兜底） */
static void parseTiming(const XmlNode &root, PlatformProfile &out,
						std::vector<DcError> &errors)
{
	const XmlNode *t = root.findChild("Timing");
	if (t == NULL)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "Timing");
		out.sourceNote = "缺少必需元素 Timing";
		return;
	}

	/* provisional：缺省按 true（未声明即视为拟定 —— 从严） */
	{
		bool v = true;
		const std::string *p = t->attr("provisional");
		if (p != NULL && !parseBoolText(*p, v))
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Timing/@provisional");
			v = true;
		}
		out.timing.provisional = v;
	}

	/* cycleUs：必需 */
	{
		const std::string *c = t->attr("cycleUs");
		uint32_t v = 0;
		if (c == NULL)
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "cycleUs");
		}
		else if (!parseU32(*c, v))
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "cycleUs");
		}
		else
		{
			out.timing.cycleUs = v;
			if (v == 0u)
			{
				/* 周期为 0 = 未测定：三个预算全为 0，这种"全零"不得当成实测值用。
				   只提示不阻断 —— 脱机自测需要允许 cycleUs 未填。 */
				addErr(out.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Timing/@cycleUs");
			}
		}
	}

	/* HookBudget / PreSegment / PostSegment：ratioOfCycle 缺失只提示不阻断 */
	{
		static const char *const tags[3] = { "HookBudget", "PreSegment", "PostSegment" };
		double *const targets[3] = { &out.timing.hookRatio, &out.timing.preRatio, &out.timing.postRatio };
		size_t i;
		for (i = 0; i < 3; ++i)
		{
			const XmlNode *seg = t->findChild(tags[i]);
			if (seg == NULL)
			{
				addErr(out.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, tags[i]);
				*targets[i] = 0.0;
				continue;
			}
			const std::string *r = seg->attr("ratioOfCycle");
			double v = 0.0;
			if (r == NULL)
			{
				addErr(out.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "ratioOfCycle");
				*targets[i] = 0.0;
				continue;
			}
			if (!parseRatioText(*r, v))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "ratioOfCycle");
				*targets[i] = 0.0;
				continue;
			}
			*targets[i] = v;
		}
	}

	/* BootBudgetUs：可选；缺失按 0 + bootProvisional=true */
	{
		const XmlNode *b = t->findChild("BootBudgetUs");
		if (b == NULL)
		{
			out.timing.bootBudgetUs = 0;
			out.timing.bootProvisional = true;
		}
		else
		{
			bool prov = true;
			const std::string *p = b->attr("provisional");
			if (p != NULL && !parseBoolText(*p, prov))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "BootBudgetUs/@provisional");
				prov = true;
			}
			out.timing.bootProvisional = prov;

			const std::string *v = b->attr("value");
			uint32_t us = 0;
			if (v == NULL)
			{
				/* 元素在但缺 value：数值按 0（未测定），但**不覆盖**已显式声明的 provisional
				   （provisional="false" 是飞控方已给结论的写法，不能被抹成 true） */
				out.timing.bootBudgetUs = 0;
			}
			else if (!parseU32(*v, us))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "BootBudgetUs/@value");
				out.timing.bootBudgetUs = 0;
			}
			else
			{
				out.timing.bootBudgetUs = us;
			}
		}
	}
}

/* 单个程序点。返回解析后的点（即使有错也返回已填好的部分，供界面显示）。 */
static ProfilePoint parseOnePoint(const XmlNode &n, std::vector<DcError> &errors,
								  const std::vector<ProfilePoint> &parsed)
{
	ProfilePoint p;
	const int idx = (int)parsed.size();

	/* id：缺失/非法都置 ppId=0（0 是合法编号，因此必须让 loaded=false 拦住） */
	{
		const std::string *v = n.attr("id");
		uint32_t id = 0;
		if (v == NULL)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_MISSING_FIELD, "id");
		}
		else if (!parseU32(*v, id) || id >= (uint32_t)SIT_CFG_PTS_MAX)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_BAD_VALUE, "id");
		}
		else
		{
			p.ppId = (uint8_t)id;
			/* id 合法才做重复检查；非法时上一条报错已经拦住整份配置 */
			size_t i;
			for (i = 0; i < parsed.size(); ++i)
			{
				if (parsed[i].ppId == p.ppId)
				{
					addErr(errors, DC_GROUP_POINTS, idx, DC_E_PP_ID_DUPLICATE, "id");
					break;
				}
			}
		}
	}

	/* addr：必需 */
	{
		const std::string *v = n.attr("addr");
		uint32_t addr = 0;
		if (v == NULL)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_MISSING_FIELD, "addr");
		}
		else if (!parseU32(*v, addr))
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_BAD_VALUE, "addr");
		}
		else
		{
			p.addr = addr;
		}
	}

	/* addrSource：必需，且必须三态之一；任何问题都按 UNKNOWN（= 未确认）处理 */
	{
		const std::string *v = n.attr("addrSource");
		if (v == NULL)
		{
			addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_MISSING_FIELD, "addrSource");
			p.addrSource = DC_ADDR_SRC_UNKNOWN;
		}
		else
		{
			DcAddrSource src = DC_ADDR_SRC_UNKNOWN;
			if (!parseAddrSourceText(*v, src))
			{
				addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_BAD_VALUE, "addrSource");
				p.addrSource = DC_ADDR_SRC_UNKNOWN;
			}
			else
			{
				p.addrSource = src;
			}
		}
	}

	/* enable：缺失按 false（从严：没写就是没启用） */
	{
		const std::string *v = n.attr("enable");
		if (v == NULL)
		{
			p.enable = false;
		}
		else
		{
			bool b = false;
			if (!parseBoolText(*v, b))
			{
				addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_BAD_VALUE, "enable");
				p.enable = false;
			}
			else
			{
				p.enable = b;
			}
		}
	}

	/* prio：可选，缺省 0 */
	{
		const std::string *v = n.attr("prio");
		if (v != NULL)
		{
			uint32_t prio = 0;
			if (!parseU32(*v, prio) || prio > 0xFFu)
			{
				addErr(errors, DC_GROUP_POINTS, idx, DC_E_PROFILE_BAD_VALUE, "prio");
			}
			else
			{
				p.prio = (uint8_t)prio;
			}
		}
	}

	p.role = optStr(n, "role");	/* role 无代码消费，刻意不做白名单（U8 遗留 §6.1） */
	p.insnKind = optStr(n, "insnKind");
	checkEnumAttr(n, "insnKind", kInsnKindValues, sizeof(kInsnKindValues) / sizeof(kInsnKindValues[0]),
				  "insnKind", errors, DC_GROUP_POINTS, idx);
	p.desc = optStr(n, "desc");
	return p;
}

/* Points：必需，且至少一个 Point */
static void parsePoints(const XmlNode &root, PlatformProfile &out,
						std::vector<DcError> &errors)
{
	const XmlNode *g = root.findChild("Points");
	if (g == NULL)
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "Points");
		out.sourceNote = "缺少必需元素 Points";
		return;
	}

	/* Points/@provisional：缺省 true（从严） */
	{
		bool v = true;
		const std::string *p = g->attr("provisional");
		if (p != NULL && !parseBoolText(*p, v))
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Points/@provisional");
			v = true;
		}
		out.pointsProvisional = v;
	}

	/* Points/@count：只做一致性提示，不阻断（手改文件漏改 count 太常见） */
	{
		const std::string *c = g->attr("count");
		uint16_t declared = 0;
		bool haveCount = false;
		if (c != NULL)
		{
			if (!parseU16(*c, declared))
			{
				addErr(out.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Points/@count");
				declared = 0;
			}
			else
			{
				haveCount = true;
			}
		}
		out.declaredPointCount = declared;

		size_t i;
		uint16_t actual = 0;
		for (i = 0; i < g->children.size(); ++i)
		{
			if (g->children[i].tag == "Point")
			{
				++actual;
			}
		}
		if (haveCount && declared != actual)
		{
			addErr(out.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Points/@count");
		}
	}

	/* 逐点解析；未知元素忽略（向前兼容） */
	{
		size_t i;
		for (i = 0; i < g->children.size(); ++i)
		{
			const XmlNode &n = g->children[i];
			if (n.tag != "Point")
			{
				continue;
			}
			out.points.push_back(parseOnePoint(n, errors, out.points));
		}
	}

	if (out.points.empty())
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, "Points");
		out.sourceNote = "Points 下没有任何 Point";
	}
}

/* 可选段落（缺失是常态："待飞控方给"），只填默认值不报错 */
static void parseOptionalSections(const XmlNode &root, PlatformProfile &out,
								  std::vector<DcError> &errors)
{
	/* HookInstall：元素缺失与"元素在但缺 mode"一律落到 unresolved。
	   不能留空串 —— 下游判 mode=="unresolved" 时会把空串当成"已确认真值"。 */
	{
		const XmlNode *n = root.findChild("HookInstall");
		out.hookInstall.mode = (n == NULL) ? std::string() : optStr(*n, "mode");
		if (n != NULL)
		{
			checkEnumAttr(*n, "mode", kHookModeValues,
						  sizeof(kHookModeValues) / sizeof(kHookModeValues[0]),
						  "HookInstall/@mode", errors);
		}
		if (out.hookInstall.mode.empty())
		{
			out.hookInstall.mode = "unresolved";
		}
	}

	/* ResumeStrategy */
	{
		const XmlNode *n = root.findChild("ResumeStrategy");
		out.resume.mode = (n == NULL) ? std::string() : optStr(*n, "mode");
		if (n != NULL)
		{
			checkEnumAttr(*n, "mode", kResumeModeValues,
						  sizeof(kResumeModeValues) / sizeof(kResumeModeValues[0]),
						  "ResumeStrategy/@mode", errors);
		}
		bool prov = false;
		if (n != NULL)
		{
			const std::string *p = n->attr("provisional");
			if (p != NULL && !parseBoolText(*p, prov))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "ResumeStrategy/@provisional");
				prov = true;
			}
		}
		out.resume.provisional = prov;
		if (out.resume.mode.empty())
		{
			out.resume.mode = "unresolved";	/* 缺 mode 与缺元素同待遇（不留空串） */
		}
	}

	/* WaveEncoding */
	{
		const XmlNode *n = root.findChild("WaveEncoding");
		out.waveEncoding.mode = (n == NULL) ? std::string() : optStr(*n, "mode");
		out.waveEncoding.qFormat = (n == NULL) ? std::string() : optStr(*n, "qFormat");
		if (n != NULL)
		{
			checkEnumAttr(*n, "mode", kWaveModeValues,
						  sizeof(kWaveModeValues) / sizeof(kWaveModeValues[0]),
						  "WaveEncoding/@mode", errors);
		}
		bool prov = false;
		if (n != NULL)
		{
			const std::string *p = n->attr("provisional");
			if (p != NULL && !parseBoolText(*p, prov))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "WaveEncoding/@provisional");
				prov = true;
			}
		}
		out.waveEncoding.provisional = prov;
		if (out.waveEncoding.mode.empty())
		{
			out.waveEncoding.mode = "fixed_q";	/* 缺 mode 与缺元素同待遇（不留空串） */
		}
	}

	/* Go */
	{
		const XmlNode *n = root.findChild("Go");
		out.go.mode = (n == NULL) ? std::string() : optStr(*n, "mode");
		if (n != NULL)
		{
			checkEnumAttr(*n, "mode", kGoModeValues,
						  sizeof(kGoModeValues) / sizeof(kGoModeValues[0]),
						  "Go/@mode", errors);
			const std::string *v = n->attr("autoGoCycle");
			if (v != NULL)
			{
				uint32_t cycle = 0;
				if (!parseU32(*v, cycle))
				{
					addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Go/@autoGoCycle");
				}
				else
				{
					out.go.autoGoCycle = cycle;
				}
			}
			bool prov = false;
			const std::string *p = n->attr("provisional");
			if (p != NULL && !parseBoolText(*p, prov))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Go/@provisional");
				prov = true;
			}
			out.go.provisional = prov;
		}
		if (out.go.mode.empty())
		{
			out.go.mode = "auto";	/* 缺 mode 与缺元素同待遇（不留空串） */
		}
	}

	/* CycleHeartbeat：mode 缺省 auto（03 号文 2.5.3） */
	{
		const XmlNode *n = root.findChild("CycleHeartbeat");
		out.heartbeat.mode = (n == NULL) ? std::string("auto") : optStr(*n, "mode");
		if (n != NULL)
		{
			checkEnumAttr(*n, "mode", kBeatModeValues,
						  sizeof(kBeatModeValues) / sizeof(kBeatModeValues[0]),
						  "CycleHeartbeat/@mode", errors);
		}
		if (out.heartbeat.mode.empty())
		{
			out.heartbeat.mode = "auto";
		}
		if (n != NULL)
		{
			static const char *const names[2] = { "entryPpId", "exitPpId" };
			int *const targets[2] = { &out.heartbeat.entryPpId, &out.heartbeat.exitPpId };
			/* 03 §2.5.3：mode=manual 时两个 id 条件必填（漏了 = 心跳绑不上 ->
			   cycle_done 永为 0 -> 目标机死锁，且要到联调才发现）。
			   缺失与非法都报 MISSING_FIELD；auto/未声明时不报错。 */
			const bool manual = (out.heartbeat.mode == "manual");
			size_t i;
			for (i = 0; i < 2; ++i)
			{
				const std::string *v = n->attr(names[i]);
				if (v == NULL)
				{
					*targets[i] = -1;
					if (manual)
					{
						addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_MISSING_FIELD, names[i]);
					}
					continue;
				}
				uint32_t id = 0;
				if (!parseU32(*v, id) || id > 0xFFu)
				{
					/* "给了但不对" = BAD_VALUE，不是"该给没给"= MISSING_FIELD。
					   与 schemaVersion="-1" 的裁决同口径（值非法一律 BAD_VALUE）；
					   manual 只决定"要不要校验这两个 id"，不决定报哪个码。 */
					*targets[i] = -1;
					addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, names[i]);
				}
				else
				{
					*targets[i] = (int)id;
				}
			}
		}
	}

	/* Breakpoint */
	{
		const XmlNode *n = root.findChild("Breakpoint");
		if (n != NULL)
		{
			const std::string *v = n->attr("limit");
			if (v != NULL)
			{
				uint32_t limit = 0;
				if (!parseU32(*v, limit))
				{
					addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Breakpoint/@limit");
				}
				else
				{
					out.breakpoint.limit = limit;
				}
			}
			bool prov = false;
			const std::string *p = n->attr("provisional");
			if (p != NULL && !parseBoolText(*p, prov))
			{
				addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_BAD_VALUE, "Breakpoint/@provisional");
				prov = true;
			}
			out.breakpoint.provisional = prov;
		}
	}
}

/* 03 号文五条硬约束第 1 条：insnKind=business_insn 时禁止选 nop_skip
   （跳过业务指令会改变控制律行为）。这条必须在**配置加载时**交叉校验，
   不能等到下发/运行才发现 —— 见 03 号文 2.5.4 门禁。
   逐点报，index 指到具体程序点，界面才能定位。 */
static void checkResumeInsnKind(const PlatformProfile &p, std::vector<DcError> &errors)
{
	if (p.resume.mode != "nop_skip")
	{
		return;
	}
	size_t i;
	for (i = 0; i < p.points.size(); ++i)
	{
		if (p.points[i].insnKind == "business_insn")
		{
			addErr(errors, DC_GROUP_POINTS, (int)i, DC_E_RESUME_INSNKIND_CONFLICT, "insnKind");
		}
	}
}

/* ------------------------------------------------------------------
 * 对外：解析
 * ------------------------------------------------------------------ */

bool parsePlatformProfile(const std::string &xmlText, PlatformProfile &out,
						  std::vector<DcError> &errors)
{
	out = PlatformProfile();
	errors.clear();

	/* 规则 1：空文本 */
	if (isBlankText(xmlText))
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_PARSE, "profile");
		out.sourceNote = "平台配置文件为空";
		out.loaded = false;
		return false;
	}

	/* 规则 2：语法错（错误文本带行号，原样存进 sourceNote） */
	XmlNode root;
	std::string parseError;
	if (!parseXml(xmlText, root, parseError))
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_PARSE, "profile");
		out.sourceNote = parseError;
		out.loaded = false;
		return false;
	}

	/* 规则 3：根标签 */
	if (root.tag != "PlatformProfile")
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_PARSE, "profile");
		out.sourceNote = "根元素不是 PlatformProfile（实际为 " + root.tag + "）";
		out.loaded = false;
		return false;
	}

	/* 规则 4~9：逐段解析（不 fail-fast，一次收集全部问题） */
	out.status = optStr(root, "status");
	parseSchemaVersion(root, out, errors);
	parseTiming(root, out, errors);
	parseOptionalSections(root, out, errors);
	parsePoints(root, out, errors);
	checkResumeInsnKind(out, errors);

	/* 规则 12：任何 errors 非空 -> loaded=false；已解析字段保留 */
	out.loaded = errors.empty();
	return out.loaded;
}

/* ------------------------------------------------------------------
 * 对外：查找
 * ------------------------------------------------------------------ */

ProfilePoint *findProfilePoint(PlatformProfile &p, uint8_t ppId)
{
	size_t i;
	for (i = 0; i < p.points.size(); ++i)
	{
		if (p.points[i].ppId == ppId)
		{
			return &p.points[i];
		}
	}
	return NULL;
}

const ProfilePoint *findProfilePoint(const PlatformProfile &p, uint8_t ppId)
{
	size_t i;
	for (i = 0; i < p.points.size(); ++i)
	{
		if (p.points[i].ppId == ppId)
		{
			return &p.points[i];
		}
	}
	return NULL;
}

/* ------------------------------------------------------------------
 * 比例 -> 微秒
 * ------------------------------------------------------------------ */

/* cycleUs * ratio 向下取整。cycleUs=0 时返回 0（不做除法，不崩）。
   加 1e-9 只为吃掉 double 乘法的表示误差（如 10000*0.05 = 500.00000000000006），
   不改变"向下取整"的语义。 */
static uint32_t ratioToUs(uint32_t cycleUs, double ratio)
{
	if (cycleUs == 0 || ratio <= 0.0)
	{
		return 0;
	}
	const double v = (double)cycleUs * ratio + 1e-9;
	if (v <= 0.0)
	{
		return 0;
	}
	if (v >= 4294967295.0)
	{
		return 0xFFFFFFFFu;
	}
	return (uint32_t)v;
}

uint32_t profileHookBudgetUs(const PlatformProfile &p)
{
	return ratioToUs(p.timing.cycleUs, p.timing.hookRatio);
}

uint32_t profilePreSegmentUs(const PlatformProfile &p)
{
	return ratioToUs(p.timing.cycleUs, p.timing.preRatio);
}

uint32_t profilePostSegmentUs(const PlatformProfile &p)
{
	return ratioToUs(p.timing.cycleUs, p.timing.postRatio);
}

/* ------------------------------------------------------------------
 * 名称与显示文本
 * ------------------------------------------------------------------ */

const char *dcAddrSourceName(DcAddrSource s)
{
	switch (s)
	{
	case DC_ADDR_SRC_PLACEHOLDER:	return "placeholder";
	case DC_ADDR_SRC_FROM_VENDOR:	return "from-vendor";
	case DC_ADDR_SRC_VERIFIED:		return "verified";
	case DC_ADDR_SRC_UNKNOWN:		return "UNKNOWN";
	default:						return "UNKNOWN";
	}
}

const char *dcAddrSourceText(DcAddrSource s)
{
	switch (s)
	{
	case DC_ADDR_SRC_PLACEHOLDER:
		return "占位地址（绝不可用于实机登记断点）";
	case DC_ADDR_SRC_FROM_VENDOR:
		return "飞控方已给出地址，尚未现场核对";
	case DC_ADDR_SRC_VERIFIED:
		return "已现场核对（含指令长度与 PC 语义）";
	case DC_ADDR_SRC_UNKNOWN:
		return "地址来源未声明（按未确认处理）";
	default:
		return "地址来源未声明（按未确认处理）";
	}
}

/* ------------------------------------------------------------------
 * 程序点地址可用性（两个界面的标红判据，唯一口径）
 * ------------------------------------------------------------------ */

bool dcPointAddrUsable(const ProfilePoint &p)
{
	return (p.addr != 0u) && (p.addrSource == DC_ADDR_SRC_VERIFIED);
}

std::string dcPointAddrIssue(const ProfilePoint &p)
{
	std::string issue;

	if (p.addr == 0u)
	{
		issue = "地址为 0（还没填）";
	}

	if (p.addrSource != DC_ADDR_SRC_VERIFIED)
	{
		if (!issue.empty())
		{
			issue += "；";
		}
		issue += "地址来源：";
		issue += dcAddrSourceText(p.addrSource);
	}

	return issue;
}

/* ------------------------------------------------------------------
 * 两条门禁
 * ------------------------------------------------------------------ */

DcGateResult evaluatePlatformGates(const PlatformProfile &profile,
								   const DebugConfig &cfg,
								   DcRunMode mode)
{
	DcGateResult r;

	/* 1) 解析期提示全部并入（非阻断） */
	r.warnings = profile.warnings;

	/* 2) 脱机模式：不设断点，地址门禁与时间预算都不适用（03 号文 2.5.4） */
	if (mode == DC_RUN_OFFLINE)
	{
		r.timingProvisional = false;
		addErr(r.warnings, DC_GROUP_GENERAL, -1, DC_E_GATE_SKIPPED_OFFLINE, "addrGate");
		if (!profile.loaded)
		{
			/* 脱机不阻断，但配置文件坏了必须提示，避免"悄悄按默认值跑" */
			addErr(r.warnings, DC_GROUP_GENERAL, -1, DC_E_PROFILE_PARSE, "profile");
		}
		return r;
	}

	/* 3) 实机：地址门禁 —— 只看本次运行配置里 enable==true 的程序点 */
	if (!profile.loaded)
	{
		/* 配置不可用 = 全部未确认（从严），并把已启用的点全列出来让人去补 */
		r.addrGateBlocked = true;
		addErr(r.errors, DC_GROUP_GENERAL, -1, DC_E_PROFILE_PARSE, "profile");
		size_t i;
		for (i = 0; i < cfg.points.size(); ++i)
		{
			if (cfg.points[i].enable)
			{
				pushUnique(r.unverifiedPpIds, cfg.points[i].ppId);
			}
		}
	}
	else
	{
		size_t i;
		for (i = 0; i < cfg.points.size(); ++i)
		{
			const PpItem &run = cfg.points[i];
			if (!run.enable)
			{
				continue;	/* 未启用的点不拦（门禁只拦"这次要用"的点） */
			}
			const ProfilePoint *pp = findProfilePoint(profile, run.ppId);
			if (pp == NULL || !pp->enable)
			{
				/* 未登记与"登记了但平台侧未启用"同码：对运行配置来说都是"不能用" */
				addErr(r.errors, DC_GROUP_POINTS, (int)i, DC_E_PP_NOT_IN_PROFILE, "ppId");
				pushUnique(r.notInProfilePpIds, run.ppId);
				r.addrGateBlocked = true;
				continue;
			}
			if (pp->addrSource != DC_ADDR_SRC_VERIFIED)
			{
				addErr(r.errors, DC_GROUP_POINTS, (int)i, DC_E_ADDR_GATE_UNVERIFIED, "addrSource");
				pushUnique(r.unverifiedPpIds, run.ppId);
				r.addrGateBlocked = true;
				continue;
			}
			/* verified + addr==0 是自相矛盾的组合（0 在模型里就是"未确认"）。
			   负号折绕那条路已被 MiniXml 的负号拒绝堵掉，这里是最后一条能造出
			   "看起来已核对过"的假地址的路径，必须单独拦住。 */
			if (pp->addr == 0u)
			{
				addErr(r.errors, DC_GROUP_POINTS, (int)i, DC_E_ADDR_GATE_ZERO_ADDR, "addr");
				pushUnique(r.unverifiedPpIds, run.ppId);
				r.addrGateBlocked = true;
				continue;
			}
			/* addr 的唯一来源是工程配置；不一致说明运行配置是按旧地址编出来的
			   建议在 U16 用工程配置的地址覆盖，这里只提示不阻断 */
			if (pp->addr != run.addr)
			{
				addErr(r.warnings, DC_GROUP_POINTS, (int)i, DC_E_PP_ADDR_MISMATCH, "addr");
			}
		}
	}

	/* 4) 时序门禁：只打标记，不阻断（允许运行，但验收结论不得引用） */
	if (profile.timing.provisional)
	{
		r.timingProvisional = true;
		addErr(r.warnings, DC_GROUP_GENERAL, -1, DC_E_TIMING_PROVISIONAL, "Timing/@provisional");
	}

	return r;
}

/* ------------------------------------------------------------------
 * 摘要文本
 * ------------------------------------------------------------------ */

static std::string ppIdList(const std::vector<uint8_t> &v)
{
	std::string s = "[";
	size_t i;
	for (i = 0; i < v.size(); ++i)
	{
		char buf[8];
		sprintf(buf, "%u", (unsigned)v[i]);
		if (i != 0)
		{
			s += ",";
		}
		s += buf;
	}
	s += "]";
	return s;
}

std::string dcGateSummaryText(const DcGateResult &g)
{
	if (g.addrGateBlocked)
	{
		std::string s = "地址门禁未通过：";
		bool needSep = false;
		if (!g.unverifiedPpIds.empty())
		{
			s += "程序点 " + ppIdList(g.unverifiedPpIds) + " 地址未确认";
			needSep = true;
		}
		if (!g.notInProfilePpIds.empty())
		{
			if (needSep)
			{
				s += "；";
			}
			s += "程序点 " + ppIdList(g.notInProfilePpIds) + " 未在平台配置中登记";
			needSep = true;
		}
		if (!needSep)
		{
			s += "平台配置不可用";
		}
		return s;
	}

	if (g.timingProvisional)
	{
		return "地址门禁通过；时序为拟定值（未实测，不得作为验收依据）";
	}

	return "地址门禁通过";
}
