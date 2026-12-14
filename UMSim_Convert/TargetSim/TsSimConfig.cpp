#include "TsSimConfig.h"

#include "../../shared/proto/proto_def.h"

#include <QDomDocument>
#include <QDomElement>
#include <QFile>
#include <QIODevice>

namespace ts
{

namespace
{

void setErr(QString &err, const QString &msg)
{
	if (err.isEmpty())
	{
		err = msg;
	}
}

bool attrU32(const QDomElement &e, const char *name, uint32_t &out)
{
	const QString s = e.attribute(QString::fromLatin1(name));
	if (s.isEmpty())
	{
		return false;
	}
	bool ok = false;
	const uint32_t v = s.toUInt(&ok, 0);	/* base 0：支持 0x 前缀 */
	if (!ok)
	{
		return false;
	}
	out = v;
	return true;
}

bool attrU8(const QDomElement &e, const char *name, uint8_t &out)
{
	uint32_t v = 0;
	if (!attrU32(e, name, v) || v > 0xFFu)
	{
		return false;
	}
	out = (uint8_t)v;
	return true;
}

bool attrU16(const QDomElement &e, const char *name, uint16_t &out)
{
	uint32_t v = 0;
	if (!attrU32(e, name, v) || v > 0xFFFFu)
	{
		return false;
	}
	out = (uint16_t)v;
	return true;
}

bool attrBool(const QDomElement &e, const char *name, bool defaultValue)
{
	const QString s = e.attribute(QString::fromLatin1(name)).trimmed().toLower();
	if (s.isEmpty())
	{
		return defaultValue;
	}
	if (s == QString::fromLatin1("true") || s == QString::fromLatin1("1"))
	{
		return true;
	}
	if (s == QString::fromLatin1("false") || s == QString::fromLatin1("0"))
	{
		return false;
	}
	return defaultValue;
}

bool attrDouble(const QDomElement &e, const char *name, double &out)
{
	const QString s = e.attribute(QString::fromLatin1(name)).trimmed();
	if (s.isEmpty())
	{
		return false;
	}
	bool ok = false;
	const double v = s.toDouble(&ok);
	if (!ok)
	{
		return false;
	}
	out = v;
	return true;
}

bool isKnownBehavior(const QString &b)
{
	return b == QString::fromLatin1("const") ||
		   b == QString::fromLatin1("counter") ||
		   b == QString::fromLatin1("sine") ||
		   b == QString::fromLatin1("derived");
}

} /* namespace */

TsSimConfig::TsSimConfig()
{
}

bool TsSimConfig::load(const QString &path, QString &err)
{
	err.clear();

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
	{
		setErr(err, QString::fromLocal8Bit("打开失败：%1").arg(path));
		return false;
	}

	QDomDocument doc;
	QString parseErr;
	int line = 0;
	int column = 0;
	if (!doc.setContent(&file, &parseErr, &line, &column))
	{
		file.close();
		setErr(err, QString::fromLocal8Bit("XML 解析失败：%1（行 %2 列 %3）")
			.arg(parseErr).arg(line).arg(column));
		return false;
	}
	file.close();

	const QDomElement root = doc.documentElement();
	if (root.tagName() != QString::fromLatin1("TargetSim"))
	{
		setErr(err, QString::fromLocal8Bit("根元素必须是 <TargetSim>，实际是 <%1>").arg(root.tagName()));
		return false;
	}

	/* ---- 实例 ---- */
	QVector<SimInstanceDef> instances;
	{
		const QDomElement group = root.firstChildElement(QString::fromLatin1("Instances"));
		if (group.isNull())
		{
			setErr(err, QString::fromLocal8Bit("缺少 <Instances>"));
			return false;
		}

		for (QDomElement e = group.firstChildElement(QString::fromLatin1("Instance"));
			 !e.isNull();
			 e = e.nextSiblingElement(QString::fromLatin1("Instance")))
		{
			SimInstanceDef d;
			if (!attrU8(e, "cpuId", d.cpuId))
			{
				setErr(err, QString::fromLocal8Bit("<Instance> 的 cpuId 缺失或非法"));
				return false;
			}
			if (d.cpuId > 5)
			{
				setErr(err, QString::fromLocal8Bit("cpuId=%1 越界（0..5）").arg(d.cpuId));
				return false;
			}
			d.name = e.attribute(QString::fromLatin1("name")).trimmed();
			if (d.name.isEmpty())
			{
				setErr(err, QString::fromLocal8Bit("cpuId=%1 的 name 为空").arg(d.cpuId));
				return false;
			}
			if (!attrU16(e, "port", d.port) || d.port == 0)
			{
				setErr(err, QString::fromLocal8Bit("%1 的 port 缺失或非法").arg(d.name));
				return false;
			}
			d.nvmDir = e.attribute(QString::fromLatin1("nvmDir")).trimmed();
			if (d.nvmDir.isEmpty())
			{
				d.nvmDir = QString::fromLatin1("nvm/cpu%1").arg(d.cpuId);
			}

			/* TS14：固化镜像目录；不写就 flash/cpuN。**与 NVM 分开**，清 NVM 不影响镜像 */
			d.flashDir = e.attribute(QString::fromLatin1("flashDir")).trimmed();
			if (d.flashDir.isEmpty())
			{
				d.flashDir = QString::fromLatin1("flash/cpu%1").arg(d.cpuId);
			}
			d.enable = attrBool(e, "enable", true);

			/* TS13：<ExpectedElf> 可选、可多行；trim 后为空的行忽略 */
			for (QDomElement x = e.firstChildElement(QString::fromLatin1("ExpectedElf"));
				 !x.isNull();
				 x = x.nextSiblingElement(QString::fromLatin1("ExpectedElf")))
			{
				const QString n = x.text().trimmed();
				if (!n.isEmpty())
				{
					d.expectedElf.append(n);
				}
			}

			instances.push_back(d);
		}

		if (instances.size() != 6)
		{
			setErr(err, QString::fromLocal8Bit("实例数必须是 6，实际 %1").arg(instances.size()));
			return false;
		}
		for (int i = 0; i < instances.size(); ++i)
		{
			for (int j = 0; j < i; ++j)
			{
				if (instances[i].cpuId == instances[j].cpuId ||
					instances[i].port == instances[j].port ||
					instances[i].name == instances[j].name)
				{
					setErr(err, QString::fromLocal8Bit("实例 %1 与 %2 的 cpuId/port/name 重复")
						.arg(instances[i].name).arg(instances[j].name));
					return false;
				}
			}
		}
	}

	/* ---- 程序点 ---- */
	QVector<SimPointDef> points;
	{
		const QDomElement group = root.firstChildElement(QString::fromLatin1("Points"));
		if (group.isNull())
		{
			setErr(err, QString::fromLocal8Bit("缺少 <Points>"));
			return false;
		}

		for (QDomElement e = group.firstChildElement(QString::fromLatin1("Point"));
			 !e.isNull();
			 e = e.nextSiblingElement(QString::fromLatin1("Point")))
		{
			SimPointDef p;
			if (!attrU8(e, "id", p.id))
			{
				setErr(err, QString::fromLocal8Bit("<Point> 的 id 缺失或非法"));
				return false;
			}
			if (p.id >= SIT_CFG_PTS_MAX)
			{
				setErr(err, QString::fromLocal8Bit("Point id=%1 越界（0..%2）")
					.arg(p.id).arg(SIT_CFG_PTS_MAX - 1));
				return false;
			}
			if (!attrU32(e, "addr", p.addr) || p.addr == 0)
			{
				setErr(err, QString::fromLocal8Bit("Point %1 的 addr 缺失/为 0").arg(p.id));
				return false;
			}
			p.role = e.attribute(QString::fromLatin1("role")).trimmed();
			if (p.role.isEmpty())
			{
				setErr(err, QString::fromLocal8Bit("Point %1 的 role 为空").arg(p.id));
				return false;
			}
			points.push_back(p);
		}

		if (points.size() != 5)
		{
			setErr(err, QString::fromLocal8Bit("程序点数必须是 5，实际 %1").arg(points.size()));
			return false;
		}
		for (int i = 0; i < points.size(); ++i)
		{
			for (int j = 0; j < i; ++j)
			{
				if (points[i].id == points[j].id || points[i].addr == points[j].addr)
				{
					setErr(err, QString::fromLocal8Bit("Point %1 与 %2 的 id/addr 重复")
						.arg(points[i].id).arg(points[j].id));
					return false;
				}
			}
		}
	}

	/* ---- 变量 ---- */
	QVector<SimVarDef> vars;
	{
		const QDomElement group = root.firstChildElement(QString::fromLatin1("Memory"));
		if (group.isNull())
		{
			setErr(err, QString::fromLocal8Bit("缺少 <Memory>"));
			return false;
		}

		for (QDomElement e = group.firstChildElement(QString::fromLatin1("Var"));
			 !e.isNull();
			 e = e.nextSiblingElement(QString::fromLatin1("Var")))
		{
			SimVarDef v;
			v.name = e.attribute(QString::fromLatin1("name")).trimmed();
			if (v.name.isEmpty())
			{
				setErr(err, QString::fromLocal8Bit("<Var> 的 name 为空"));
				return false;
			}
			if (!attrU32(e, "addr", v.addr) || v.addr == 0)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 addr 缺失/为 0").arg(v.name));
				return false;
			}
			if (!attrU8(e, "type", v.type) || v.type > (uint8_t)SIT_TYPE_STRUCT)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 type 非法").arg(v.name));
				return false;
			}
			if (!attrU8(e, "width", v.width) || v.width == 0)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 width 缺失/为 0").arg(v.name));
				return false;
			}

			const uint8_t scalarWidth = sit_type_width(v.type);
			if (scalarWidth != 0)
			{
				if (v.width != scalarWidth)
				{
					setErr(err, QString::fromLocal8Bit("变量 %1 的 width=%2 与 type=%3 的宽度 %4 不一致")
						.arg(v.name).arg(v.width).arg(v.type).arg(scalarWidth));
					return false;
				}
			}
			else if (v.type != (uint8_t)SIT_TYPE_ARRAY && v.type != (uint8_t)SIT_TYPE_STRUCT)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 type=%2 未定义").arg(v.name).arg(v.type));
				return false;
			}

			v.behavior = e.attribute(QString::fromLatin1("behavior")).trimmed();
			if (v.behavior.isEmpty())
			{
				v.behavior = QString::fromLatin1("const");
			}
			if (!isKnownBehavior(v.behavior))
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 behavior=%2 不支持（const/counter/sine/derived）")
					.arg(v.name).arg(v.behavior));
				return false;
			}

			v.init = 0.0;
			v.amp = 0.0;
			v.period = 100.0;
			attrDouble(e, "init", v.init);
			attrDouble(e, "amp", v.amp);
			attrDouble(e, "period", v.period);
			if (v.period <= 0.0)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 的 period 必须 > 0").arg(v.name));
				return false;
			}
			if (v.behavior == QString::fromLatin1("sine") && v.amp == 0.0)
			{
				setErr(err, QString::fromLocal8Bit("变量 %1 是 sine，但 amp=0").arg(v.name));
				return false;
			}

			vars.push_back(v);
		}

		if (vars.isEmpty())
		{
			setErr(err, QString::fromLocal8Bit("<Memory> 里没有 <Var>"));
			return false;
		}
		for (int i = 0; i < vars.size(); ++i)
		{
			for (int j = 0; j < i; ++j)
			{
				if (vars[i].name == vars[j].name)
				{
					setErr(err, QString::fromLocal8Bit("变量名重复：%1").arg(vars[i].name));
					return false;
				}
				const uint64_t a0 = vars[i].addr;
				const uint64_t a1 = a0 + vars[i].width;
				const uint64_t b0 = vars[j].addr;
				const uint64_t b1 = b0 + vars[j].width;
				if (a0 < b1 && b0 < a1)
				{
					setErr(err, QString::fromLocal8Bit("变量地址重叠：%1 与 %2")
						.arg(vars[i].name).arg(vars[j].name));
					return false;
				}
			}
		}
	}

	/* ---- 周期 ---- */
	SimTiming timing;
	{
		const QDomElement e = root.firstChildElement(QString::fromLatin1("Timing"));
		if (!e.isNull())
		{
			uint32_t v = 0;
			if (attrU32(e, "cycleMs", v))
			{
				if (v < 1 || v > 1000)
				{
					setErr(err, QString::fromLocal8Bit("Timing/cycleMs=%1 越界（1..1000）").arg(v));
					return false;
				}
				timing.cycleMs = (int)v;
			}
			if (attrU32(e, "jitterUs", v))
			{
				if (v > 100000)
				{
					setErr(err, QString::fromLocal8Bit("Timing/jitterUs=%1 越界（0..100000）").arg(v));
					return false;
				}
				timing.jitterUs = (int)v;
			}
		}
	}

	m_instances = instances;
	m_points = points;
	m_vars = vars;
	m_timing = timing;
	m_sourcePath = path;
	return true;
}

bool TsSimConfig::runSelfTest(const QString &path, QString &report)
{
	TsSimConfig cfg;
	QString err;
	if (!cfg.load(path, err))
	{
		report = QString::fromLocal8Bit("TS03 config selftest: FAIL\n%1").arg(err);
		return false;
	}

	bool ok = (cfg.instances().size() == 6) &&
			  (cfg.points().size() == 5) &&
			  (cfg.vars().size() == 8);

	QString s;
	s += QString::fromLocal8Bit("配置文件：%1\n").arg(path);
	s += QString::fromLocal8Bit("实例 %1 个：").arg(cfg.instances().size());
	for (int i = 0; i < cfg.instances().size(); ++i)
	{
		const SimInstanceDef &d = cfg.instances().at(i);
		s += QString::fromLatin1("%1:%2 ").arg(d.name).arg(d.port);
		if (d.port != (uint16_t)(20001 + d.cpuId))
		{
			ok = false;
		}
	}
	s += QString::fromLatin1("\n");

	s += QString::fromLocal8Bit("程序点 %1 个：").arg(cfg.points().size());
	for (int i = 0; i < cfg.points().size(); ++i)
	{
		const SimPointDef &p = cfg.points().at(i);
		s += QString::fromLatin1("P%1@0x%2 ").arg(p.id).arg(p.addr, 8, 16, QChar('0'));
		if (p.id != (uint8_t)i)
		{
			ok = false;
		}
	}
	s += QString::fromLatin1("\n");

	s += QString::fromLocal8Bit("变量 %1 个：").arg(cfg.vars().size());
	for (int i = 0; i < cfg.vars().size(); ++i)
	{
		s += cfg.vars().at(i).name + QString::fromLatin1(" ");
	}
	s += QString::fromLatin1("\n");

	s += QString::fromLocal8Bit("周期 %1 ms，抖动 %2 us")
		.arg(cfg.timing().cycleMs).arg(cfg.timing().jitterUs);

	report = QString::fromLocal8Bit("TS03 config selftest: %1\n%2")
		.arg(ok ? QString::fromLatin1("OK") : QString::fromLatin1("FAIL"))
		.arg(s);
	return ok;
}

} /* namespace ts */

/* TS19b-3：运行选项的唯一定义点。放在 namespace 外，避免头文件里再暴露
   一个全局对象；实例通过 ts::runOptions() 只读取值。 */
namespace ts
{
static RunOptions g_runOptions;

const RunOptions &runOptions()
{
	return g_runOptions;
}

void setRunOptions(const RunOptions &opt)
{
	g_runOptions = opt;
}
} /* namespace ts */
