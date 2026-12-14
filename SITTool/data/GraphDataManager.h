#pragma once

#include <QString>
#include <QObject>
#include <QList>
#include <QSet>
#include <QMap>
#include <QByteArray>
#include <QHash>
#include <QtGlobal>

#include "SITToolForward.h"
#include "data/DataManager.h"

/*
	变量数据
		m_xVector, m_yVector, m_isExcept
*/
class VarData
{
public:
	VarData()
	{
		m_xVector.reserve(10240);
		m_yVector.reserve(10240);
		m_isExceptVector.reserve(10240);
		m_yMinValue = 1000 * 1000;
		m_yMaxValue = -m_yMinValue;
	}

	QVector<double> m_xVector;
	QVector<double> m_yVector;
	QVector<bool> m_isExceptVector;	// 是否异常

	/*
		y最小值、y最大值
		x最小值：m_xVector.first, x最大值：m_xVector.last
	*/
	double m_yMinValue;
	double m_yMaxValue;

	void appendData(double x, double y, bool isExcept);
	double getYMinValue() const;
	double getYMaxValue() const;
};

/*
	Elf 变量协议信息
*/
class ElfVarProtocolInfo
{
public:
	QString m_varName;
	QString m_varType;  // 原始类型
	int m_typeInt;	// 类型对应的int值

	// 如果是位域，则以下三个变量需要（位域相关信息）
	bool m_isBitField = false;
	int m_startBit = 0;
	int m_bitSize = 0;

	int m_typeSize;	// 类型大小（1,2,4,8）

	unsigned int m_address; // 变量所在地址
	int m_protocolIndex;	// 在协议中的索引(0,1,2...)
};

/*
	图像管理器: GraphDataManager
*/
class GraphDataManager : public QObject
{
	Q_OBJECT

public:
	static GraphDataManager *getInstance() { return &m_instance; }
	~GraphDataManager();

	// key: 变量名称; value: VarData
	QHash<QString, VarData> m_elfVarNameDataMap;
	void addElfData(const QString &varName, double x, double y, bool isExcept = false);
	void removeElfVarName(const QString &varName);
	void removeAllElfVarName();

	QList<QColor> m_colorList;
	QColor getColor(int index);
					
private:
	GraphDataManager(QObject *parent = nullptr);
	static GraphDataManager m_instance;
};
