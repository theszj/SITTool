/*
	原始类型工具：原始类型
		unsigned char, char, signed char
		unsigned short, short, signed short, short unsigned int, short int
		unsigned int, int, signed int
		unsigned long, long, signed long, long unsigned int, long int
		unsigned long long, long long, signed long long, long long unsigned int, long long int
		float
		double, long double
		void
*/

#pragma once
#include <QString>
#include <QHash>

/*
	原始类型信息
		primitive type
*/
class PTInfo
{
public:

	PTInfo() {}
	PTInfo(const QString &name, int size)
		:m_name(name), m_size(size)
	{}

	QString m_name; // 名称
	int m_size;		// 大小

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
	int m_intValue = 0; // int 值
};

extern QHash<QString, PTInfo> g_ptNameInfoMap;	// key: 原始类型（字符串）、value：对应的原始类型信息
void initPTNameInfoMap();						// 初始化原始类型Map

/* S14（Q-02）：目标 ABI 模型。宽度按目标 ABI 计算，不再用上位机 sizeof。 */
void setTargetIntModel(int model);			// 切换模型并清空类型表（下次查询时重建）
int  targetIntModel();						// 当前模型（ElfModelLp64 / ElfModelIlp32）
/* 从 ELF 头探测并切换模型；失败返回 false 并沿用当前模型 */
bool probeTargetIntModelFromElf(const QString &elfFilePath);
bool isPrimitiveType(const QString &type);		// 判断一个类型是否是原始类型
// 根据类型，获取值
double getValueWithTypeInt(int typeInt, unsigned int *pValue);

// 原始类型转换。输入：类型、值（字符串）；输出：值、是否成功
bool primitiveTypeConvert(const QString &type, const QString &valueStr, double &value);

char toChar(const QString &str);
unsigned char toUnsignedChar(const QString &str);
short toShort(const QString &str);
unsigned short toUnsignedShort(const QString &str);
int toInt(const QString &str);
unsigned int toUnsignedInt(const QString &str);
long toLong(const QString &str);
unsigned long toUnsignedLong(const QString &str);
long long toLongLong(const QString &str);
unsigned long long toUnsignedLongLong(const QString &str);
float toFloat(const QString &str);
double toDouble(const QString &str);
long double toLongDouble(const QString &str);
