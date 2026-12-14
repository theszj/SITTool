#include "PrimitiveTypeTool.h"
#include "ElfAbiProbe.h"	// S14：目标 ABI 宽度表（唯一真相）
#include "../../../../common/log/Log.h"	// 从 SITTool/data/ 上溯三级到 Project/common

// key: 原始类型（字符串）、value：对应的原始类型信息
QHash<QString, PTInfo> g_ptNameInfoMap;
/* S14：目标整型模型由 ElfAbiProbe 持有（进程级），本文件只做读写转发 ——
   这样 DcVarMapper（无 Qt）也能拿到同一个值，不必反向依赖 Qt。 */

void initPTNameInfoMap()
{
	if (g_ptNameInfoMap.size() > 0)
	{
		return;
	}

	/* S14（Q-02）：宽度不再用 sizeof(name)。
	   sizeof 取的是**上位机** ABI（Windows LLP64：long=4），
	   目标是 AArch64 Linux（LP64：long=8、long double=16）。
	   直接用 sizeof 会少算 4 字节，槽位与回传解析随之错位。
	   现在统一由 ElfAbiProbe::elfAbiTypeSize 按目标模型给出，
	   模型可由 ELF 头探测（setTargetIntModel / probeTargetIntModelFromElf）。 */
	static const char *kNames[25] = {
	"unsigned char", "char", "signed char", "unsigned short", "short unsigned int",
	"short", "signed short", "short int", "unsigned int", "int",
	"signed int", "unsigned long", "long unsigned int", "long", "signed long",
	"long int", "unsigned long long", "long long unsigned int", "long long", "signed long long",
	"long long int", "float", "double", "long double", "void"
	};

	for (int i = 0; i < 25; ++i)
	{
		PTInfo info(QString::fromLatin1(kNames[i]), elfAbiTypeSize(i, elfTargetIntModel()));
		info.m_intValue = i;
		g_ptNameInfoMap.insert(info.m_name, info);
	}
}

/* ---- S14：目标 ABI 模型 ---- */

void setTargetIntModel(int model)
{
	if (model == elfTargetIntModel() && g_ptNameInfoMap.size() > 0)
	{
		return;	// 没变且表已建好，无需重建
	}
	elfSetTargetIntModel(model);
	g_ptNameInfoMap.clear();	// 下次 isPrimitiveType 时按新模型重建
}

int targetIntModel()
{
	return elfTargetIntModel();
}

bool probeTargetIntModelFromElf(const QString &elfFilePath)
{
	const ElfAbiProbeResult probe = elfProbeFile(elfFilePath.toLocal8Bit().constData());
	if (!probe.ok)
	{
		Log::warn(QString::fromLocal8Bit("ELF 头探测失败，沿用当前 ABI 模型 %1：%2")
			.arg(QString::fromLocal8Bit(elfIntModelName(elfTargetIntModel())))
			.arg(elfFilePath));
		return false;
	}

	if (probe.model != elfTargetIntModel())
	{
		Log::info(QString::fromLocal8Bit("ELF ABI 切换为 %1（class=%2, machine=%3）：%4")
			.arg(QString::fromLocal8Bit(elfIntModelName(probe.model)))
			.arg(probe.elfClass)
			.arg(probe.machine)
			.arg(elfFilePath));
	}
	setTargetIntModel(probe.model);
	return true;
}

bool isPrimitiveType(const QString &type)
{
	initPTNameInfoMap();
	return g_ptNameInfoMap.contains(type);
}

double getValueWithTypeInt(int typeInt, unsigned int *pValue)
{
	/*
		unsigned char: 0, char: 1, signed char: 2
		unsigned short: 3, short unsigned int: 4, short: 5, signed short: 6, short int: 7
		unsigned int: 8, int: 9, signed int: 10
		unsigned long: 11, long unsigned int: 12, long: 13, signed long:14, long int: 15
		unsigned long long:16, long long unsigned int:17, long long:18, signed long long:19, long long int:20
		float:21
		double:22, long double:23
		void:24	
	*/
	double result = 0;
	if (typeInt == 0)
	{
		unsigned int intV = *pValue;
		unsigned char temp = intV;
		unsigned char tempV = temp;
		result = tempV;
	}
	else if (1 <= typeInt && typeInt <= 2)
	{
		unsigned int intV = *pValue;
		unsigned char temp = intV;
		char tempV = *(char*)&temp;		
		result = tempV;
	}
	else if (3 <= typeInt && typeInt <= 4)
	{
		unsigned int intV = *pValue;
		unsigned short temp = intV;
		unsigned short tempV = temp;
		result = tempV;
	}
	else if (5 <= typeInt && typeInt <= 7)
	{
		unsigned int intV = *pValue;
		unsigned short temp = intV;
		short tempV = *(short*)&temp;
		result = tempV;
	}
	else if (typeInt == 8)
	{
		unsigned int intV = *pValue;
		unsigned int temp = intV;
		unsigned int tempV = temp;
		result = tempV;
	}
	else if (9 <= typeInt && typeInt <= 10)
	{
		unsigned int intV = *pValue;
		unsigned int temp = intV;
		int tempV = *(int*)&temp;
		result = tempV;
	}
	else if (11 <= typeInt && typeInt <= 12)
	{
		unsigned int intV = *pValue;
		unsigned long temp = intV;
		unsigned long tempV = temp;
		result = tempV;
	}
	else if (13 <= typeInt && typeInt <= 15)
	{
		unsigned int intV = *pValue;
		unsigned long temp = intV;
		long tempV = *(long*)&temp;
		result = tempV;
	}
	// unsigned long long -> unsigned long
	else if (16 <= typeInt && typeInt <= 17)
	{
		unsigned int intV = *pValue;
		unsigned long temp = intV;
		unsigned long tempV = temp;
		result = tempV;
	}
	// long long -> long
	else if (18 <= typeInt && typeInt <= 20)
	{
		unsigned int intV = *pValue;
		unsigned long temp = intV;
		long tempV = *(long*)&temp;
		result = tempV;
	}
	else if (typeInt == 21)
	{
		unsigned int intV = *pValue;
		float tempV = *(float*)&intV;
		result = tempV;
	}
	// double -> float
	else if (22 <= typeInt && typeInt <= 23)
	{
		unsigned int intV = *pValue;
		float tempV = *(float*)&intV;
		result = tempV;
	}
	
	return result;
}

bool primitiveTypeConvert(const QString &type, const QString &valueStr, double &value)
{
	value = 0;
	if (!isPrimitiveType(type))
	{
		return false;
	}

	bool ok;
	int base = 10;
	if (valueStr.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	if (type == "char" || type == "signed char")
	{
		int i = valueStr.toInt(&ok, base);
		if (!ok || i > 127 || i < -128)
		{
			return false;
		}
		char c = i;
		value = c;
	}
	else if (type == "unsigned char")
	{
		unsigned int i = valueStr.toUInt(&ok, base);
		if (!ok || i > 255)
		{
			return false;
		}
		unsigned char  c = i;
		value = c;
	}
	else if (type == "signed short" || type == "short" || type == "short int")
	{
		short temp = valueStr.toShort(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "unsigned short" || type == "short unsigned int")
	{
		unsigned short temp = valueStr.toUShort(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "signed int" || type == "int")
	{
		int temp = valueStr.toInt(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "unsigned int")
	{
		unsigned int temp = valueStr.toUInt(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "signed long" || type == "long" || type == "long int")
	{
		long temp = valueStr.toLong(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "unsigned long" || type == "long unsigned int")
	{
		unsigned long temp = valueStr.toULong(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "signed long long" || type == "long long" || type =="long long int")
	{
		long long temp = valueStr.toLongLong(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "unsigned long long" || type == "long long unsigned int")
	{
		unsigned long long temp = valueStr.toULongLong(&ok, base);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "float")
	{
		if (base != 10)
		{
			return false;
		}
		float temp = valueStr.toFloat(&ok);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "double")
	{
		if (base != 10)
		{
			return false;
		}
		double temp = valueStr.toDouble(&ok);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else if (type == "long double")
	{
		if (base != 10)
		{
			return false;
		}
		double temp = valueStr.toDouble(&ok);
		if (!ok)
		{
			return false;
		}
		value = temp;
	}
	else
	{
		return false;
	}

	return true;
}

char toChar(const QString &str)
{
	char temp = str.toInt();
	return temp;
}

unsigned char toUnsignedChar(const QString &str)
{
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	unsigned char temp = str.toUInt(nullptr, base);
	return temp;
}

short toShort(const QString &str)
{
	short temp = str.toShort();
	return temp;
}

unsigned short toUnsignedShort(const QString &str)
{
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	unsigned short temp = str.toUShort(nullptr, base);
	return temp;
}

int toInt(const QString &str)
{
	int temp = str.toInt();
	return temp;
}

unsigned int toUnsignedInt(const QString &str)
{
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	unsigned int temp = str.toUInt(nullptr, base);
	return temp;
}

long toLong(const QString &str)
{
	long temp = str.toLong();
	return temp;
}

unsigned long toUnsignedLong(const QString &str)
{
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	unsigned long temp = str.toULong(nullptr, base);
	return temp;
}

long long toLongLong(const QString &str)
{
	long long temp = str.toLongLong();
	return temp;
}

unsigned long long toUnsignedLongLong(const QString &str)
{
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}

	unsigned long long temp = str.toULongLong(nullptr, base);
	return temp;
}

float toFloat(const QString &str)
{
	float temp = str.toFloat();
	return temp;
}

double toDouble(const QString &str)
{
	double temp = str.toDouble();
	return temp;
}

long double toLongDouble(const QString &str)
{
	long double temp = str.toDouble();
	return temp;
}
