#include "DebugConfigXmlIO.h"

#include <stdio.h>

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

static std::string hex32(uint32_t v)
{
	char buf[16];
	sprintf(buf, "0x%08X", v);
	return std::string(buf);
}

static std::string dec(uint32_t v)
{
	char buf[16];
	sprintf(buf, "%u", v);
	return std::string(buf);
}

/* ---- 读：带错误定位的属性读取器 ---- */

static bool reqU8(const XmlNode &n, const char *a, uint8_t &out,
				  std::vector<DcError> &errors, DcGroup g, int idx)
{
	const std::string *v = n.attr(a);
	if (v == NULL)
	{
		addErr(errors, g, idx, DC_E_XML_MISSING_ATTR, a);
		return false;
	}
	if (!parseU8(*v, out))
	{
		addErr(errors, g, idx, DC_E_XML_BAD_VALUE, a);
		return false;
	}
	return true;
}

static bool reqU32(const XmlNode &n, const char *a, uint32_t &out,
				   std::vector<DcError> &errors, DcGroup g, int idx)
{
	const std::string *v = n.attr(a);
	if (v == NULL)
	{
		addErr(errors, g, idx, DC_E_XML_MISSING_ATTR, a);
		return false;
	}
	if (!parseU32(*v, out))
	{
		addErr(errors, g, idx, DC_E_XML_BAD_VALUE, a);
		return false;
	}
	return true;
}

static std::string optStr(const XmlNode &n, const char *a)
{
	const std::string *v = n.attr(a);
	return (v == NULL) ? std::string() : *v;
}

/* 取容器子元素（如 <Samples>）；不存在则返回 NULL（表示该组为空） */
static const XmlNode *groupNode(const XmlNode &root, const char *tag)
{
	return root.findChild(tag);
}

/* ------------------------------------------------------------------
 * 写
 * ------------------------------------------------------------------ */

static void writeMeta(XmlNode &node, const std::vector<EntryMeta> &meta, size_t index)
{
	if (index >= meta.size())
	{
		return;
	}
	if (!meta[index].name.empty())
	{
		node.setAttr("name", meta[index].name);
	}
	if (!meta[index].unit.empty())
	{
		node.setAttr("unit", meta[index].unit);
	}
	if (!meta[index].note.empty())
	{
		node.setAttr("note", meta[index].note);
	}
}

std::string debugConfigToXml(const DebugConfigDocument &doc)
{
	XmlNode root;
	root.tag = "DebugConfig";
	root.setAttr("schema", "1");
	if (!doc.name.empty())
	{
		root.setAttr("name", doc.name);
	}
	if (!doc.note.empty())
	{
		root.setAttr("note", doc.note);
	}
	root.setAttr("cpuId", dec(doc.cfg.cpuId));

	/* ---- 程序点 ---- */
	{
		XmlNode *g = root.addChild("Points");
		for (size_t i = 0; i < doc.cfg.points.size(); ++i)
		{
			const PpItem &p = doc.cfg.points[i];
			XmlNode *n = g->addChild("Point");
			n->setAttr("ppId", dec(p.ppId));
			n->setAttr("addr", hex32(p.addr));
			n->setAttr("enable", p.enable ? "1" : "0");
			n->setAttr("prio", dec(p.prio));
			n->setAttr("triggerCycle", dec(p.triggerCycle));
			n->setAttr("dutyMask", dec(p.dutyMask));
			writeMeta(*n, doc.pointMeta, i);
		}
	}

	/* ---- 采集 ---- */
	{
		XmlNode *g = root.addChild("Samples");
		for (size_t i = 0; i < doc.cfg.samples.size(); ++i)
		{
			const SampleItem &s = doc.cfg.samples[i];
			XmlNode *n = g->addChild("Sample");
			n->setAttr("varId", dec(s.varId));
			n->setAttr("addr", hex32(s.addr));
			/* varName 是可选属性：旧配置没有它，读的时候当空串。
			   它与 EntryMeta.name 不同——name 是给人看的显示名（可中文），
			   varName 是 ELF 里的符号名（"g_char_var" / "a[3].f"）。 */
			if (!s.varName.empty())
			{
				n->setAttr("varName", s.varName);
			}
			n->setAttr("type", dec(s.type));
			n->setAttr("width", dec(s.width));
			n->setAttr("cpuId", dec(s.cpuId));
			n->setAttr("ppId", dec(s.ppId));
			writeMeta(*n, doc.sampleMeta, i);
		}
	}

	/* ---- 写回 ---- */
	{
		XmlNode *g = root.addChild("Writes");
		for (size_t i = 0; i < doc.cfg.writes.size(); ++i)
		{
			const WriteItem &w = doc.cfg.writes[i];
			XmlNode *n = g->addChild("Write");
			n->setAttr("addr", hex32(w.addr));
			if (!w.varName.empty())
			{
				n->setAttr("varName", w.varName);
			}
			n->setAttr("type", dec(w.type));
			n->setAttr("width", dec(w.width));
			n->setAttr("targetValue", hex32(w.targetValue));
			n->setAttr("startCycle", dec(w.startCycle));
			n->setAttr("endCycle", dec(w.endCycle));
			n->setAttr("ppId", dec(w.ppId));
			writeMeta(*n, doc.writeMeta, i);
		}
	}

	/* ---- 波形 ---- */
	{
		XmlNode *g = root.addChild("Waves");
		for (size_t i = 0; i < doc.cfg.waves.size(); ++i)
		{
			const WaveItem &v = doc.cfg.waves[i];
			XmlNode *n = g->addChild("Wave");
			n->setAttr("waveType", dec(v.waveType));
			n->setAttr("targetType", dec(v.targetType));
			n->setAttr("targetWidth", dec(v.targetWidth));
			n->setAttr("amp", hex32(v.amp));
			n->setAttr("freq", dec(v.freq));
			n->setAttr("freqEnd", dec(v.freqEnd));
			n->setAttr("startCycle", dec(v.startCycle));
			n->setAttr("endCycle", dec(v.endCycle));
			n->setAttr("targetAddr", hex32(v.targetAddr));
			if (!v.varName.empty())
			{
				n->setAttr("varName", v.varName);
			}
			n->setAttr("injectMode", dec(v.injectMode));
			n->setAttr("ppId", dec(v.ppId));
			writeMeta(*n, doc.waveMeta, i);
		}
	}

	/* ---- GO 门控 ---- */
	{
		XmlNode *n = root.addChild("Go");
		n->setAttr("mode", dec(doc.cfg.goMode));
		n->setAttr("autoGoCycle", dec(doc.cfg.autoGoCycle));
	}

	std::string out =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<!-- W5000 调试运行配置。显示名/单位/备注只在本文件，不进入下发字节流。 -->\n";
	out += root.toXml(0);
	return out;
}

/* ------------------------------------------------------------------
 * 读
 * ------------------------------------------------------------------ */

bool debugConfigFromXml(const std::string &text, DebugConfigDocument &doc,
						std::vector<DcError> &errors)
{
	doc = DebugConfigDocument();
	errors.clear();

	XmlNode root;
	std::string parseError;
	if (!parseXml(text, root, parseError))
	{
		/* 语法错误没有条目可定位，错误码单独一类 */
		DcError e;
		e.group = DC_GROUP_GENERAL;
		e.index = -1;
		e.code = DC_E_XML_PARSE;
		e.field = "xml";
		errors.push_back(e);
		return false;
	}

	if (root.tag != "DebugConfig")
	{
		addErr(errors, DC_GROUP_GENERAL, -1, DC_E_XML_MISSING_ATTR, "DebugConfig");
		return false;
	}

	/* schema：只接受 1，避免把新版本文件读成半截 */
	{
		const std::string *schema = root.attr("schema");
		uint32_t v = 0;
		if (schema == NULL || !parseU32(*schema, v) || v != 1)
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_XML_BAD_VALUE, "schema");
			return false;
		}
	}

	doc.name = optStr(root, "name");
	doc.note = optStr(root, "note");
	if (!reqU8(root, "cpuId", doc.cfg.cpuId, errors, DC_GROUP_GENERAL, -1))
	{
		return false;
	}

	/* ---- 程序点 ---- */
	{
		const XmlNode *g = groupNode(root, "Points");
		if (g != NULL)
		{
			for (size_t i = 0; i < g->children.size(); ++i)
			{
				const XmlNode &n = g->children[i];
				if (n.tag != "Point")
				{
					continue;	/* 未知元素忽略，向前兼容 */
				}
				PpItem p;
				uint8_t enable = 0;
				bool ok = reqU8(n, "ppId", p.ppId, errors, DC_GROUP_POINTS, (int)i) &&
						  reqU32(n, "addr", p.addr, errors, DC_GROUP_POINTS, (int)i) &&
						  reqU8(n, "enable", enable, errors, DC_GROUP_POINTS, (int)i) &&
						  reqU8(n, "prio", p.prio, errors, DC_GROUP_POINTS, (int)i) &&
						  reqU32(n, "triggerCycle", p.triggerCycle, errors, DC_GROUP_POINTS, (int)i) &&
						  reqU8(n, "dutyMask", p.dutyMask, errors, DC_GROUP_POINTS, (int)i);
				if (!ok)
				{
					return false;
				}
				p.enable = (enable != 0);
				doc.cfg.points.push_back(p);

				EntryMeta m;
				m.name = optStr(n, "name");
				m.unit = optStr(n, "unit");
				m.note = optStr(n, "note");
				doc.pointMeta.push_back(m);
			}
		}
	}

	/* ---- 采集 ---- */
	{
		const XmlNode *g = groupNode(root, "Samples");
		if (g != NULL)
		{
			for (size_t i = 0; i < g->children.size(); ++i)
			{
				const XmlNode &n = g->children[i];
				if (n.tag != "Sample")
				{
					continue;
				}
				SampleItem s;
				bool ok = reqU32(n, "varId", s.varId, errors, DC_GROUP_SAMPLES, (int)i) &&
						  reqU32(n, "addr", s.addr, errors, DC_GROUP_SAMPLES, (int)i) &&
						  reqU8(n, "type", s.type, errors, DC_GROUP_SAMPLES, (int)i) &&
						  reqU8(n, "width", s.width, errors, DC_GROUP_SAMPLES, (int)i) &&
						  reqU8(n, "cpuId", s.cpuId, errors, DC_GROUP_SAMPLES, (int)i) &&
						  reqU8(n, "ppId", s.ppId, errors, DC_GROUP_SAMPLES, (int)i);
				if (!ok)
				{
					return false;
				}
				s.varName = optStr(n, "varName");		// 可选：旧配置没有这个属性
				doc.cfg.samples.push_back(s);

				EntryMeta m;
				m.name = optStr(n, "name");
				m.unit = optStr(n, "unit");
				m.note = optStr(n, "note");
				doc.sampleMeta.push_back(m);
			}
		}
	}

	/* ---- 写回 ---- */
	{
		const XmlNode *g = groupNode(root, "Writes");
		if (g != NULL)
		{
			for (size_t i = 0; i < g->children.size(); ++i)
			{
				const XmlNode &n = g->children[i];
				if (n.tag != "Write")
				{
					continue;
				}
				WriteItem w;
				bool ok = reqU32(n, "addr", w.addr, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU8(n, "type", w.type, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU8(n, "width", w.width, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU32(n, "targetValue", w.targetValue, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU32(n, "startCycle", w.startCycle, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU32(n, "endCycle", w.endCycle, errors, DC_GROUP_WRITES, (int)i) &&
						  reqU8(n, "ppId", w.ppId, errors, DC_GROUP_WRITES, (int)i);
				if (!ok)
				{
					return false;
				}
				w.varName = optStr(n, "varName");		// 可选：旧配置没有这个属性
				doc.cfg.writes.push_back(w);

				EntryMeta m;
				m.name = optStr(n, "name");
				m.unit = optStr(n, "unit");
				m.note = optStr(n, "note");
				doc.writeMeta.push_back(m);
			}
		}
	}

	/* ---- 波形 ---- */
	{
		const XmlNode *g = groupNode(root, "Waves");
		if (g != NULL)
		{
			for (size_t i = 0; i < g->children.size(); ++i)
			{
				const XmlNode &n = g->children[i];
				if (n.tag != "Wave")
				{
					continue;
				}
				WaveItem v;
				bool ok = reqU8(n, "waveType", v.waveType, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU8(n, "targetType", v.targetType, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU8(n, "targetWidth", v.targetWidth, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "amp", v.amp, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "freq", v.freq, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "freqEnd", v.freqEnd, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "startCycle", v.startCycle, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "endCycle", v.endCycle, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU32(n, "targetAddr", v.targetAddr, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU8(n, "injectMode", v.injectMode, errors, DC_GROUP_WAVES, (int)i) &&
						  reqU8(n, "ppId", v.ppId, errors, DC_GROUP_WAVES, (int)i);
				if (!ok)
				{
					return false;
				}
				v.varName = optStr(n, "varName");		// 可选：旧配置没有这个属性
				doc.cfg.waves.push_back(v);

				EntryMeta m;
				m.name = optStr(n, "name");
				m.unit = optStr(n, "unit");
				m.note = optStr(n, "note");
				doc.waveMeta.push_back(m);
			}
		}
	}

	/* ---- GO ---- */
	{
		const XmlNode *g = groupNode(root, "Go");
		if (g == NULL)
		{
			addErr(errors, DC_GROUP_GENERAL, -1, DC_E_XML_MISSING_ATTR, "Go");
			return false;
		}
		if (!reqU8(*g, "mode", doc.cfg.goMode, errors, DC_GROUP_GENERAL, -1) ||
			!reqU32(*g, "autoGoCycle", doc.cfg.autoGoCycle, errors, DC_GROUP_GENERAL, -1))
		{
			return false;
		}
	}

	return true;
}
