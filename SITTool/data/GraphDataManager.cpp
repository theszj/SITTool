#include "GraphDataManager.h"

void VarData::appendData(double x, double y, bool isExcept)
{
	m_xVector.append(x);
	m_yVector.append(y);

	if (y > m_yMaxValue)
	{
		m_yMaxValue = y;
	}
	if (y < m_yMinValue)
	{
		m_yMinValue = y;
	}
	m_isExceptVector.append(isExcept);
}

double VarData::getYMinValue() const
{
	if (m_yVector.isEmpty())
	{
		return 0;
	}
	return m_yMinValue;
}

double VarData::getYMaxValue() const
{
	if (m_yVector.isEmpty())
	{
		return 0;
	}
	return m_yMaxValue;
}

GraphDataManager GraphDataManager::m_instance;

GraphDataManager::GraphDataManager(QObject *parent /*= nullptr*/) {}

GraphDataManager::~GraphDataManager() {}

void GraphDataManager::addElfData(const QString &varName, double x, double y, bool isExcept /*= false*/)
{
	VarData &varData = m_elfVarNameDataMap[varName];
	varData.appendData(x, y, isExcept);
}

void GraphDataManager::removeElfVarName(const QString &varName)
{
	m_elfVarNameDataMap.remove(varName);
}

void GraphDataManager::removeAllElfVarName()
{
	m_elfVarNameDataMap.clear();
}

QColor GraphDataManager::getColor(int index)
{
	if (m_colorList.isEmpty())
	{
		m_colorList
			<< QColor("#444693")
			<< QColor("#817936")
			<< QColor("#deab8a")
			<< QColor("#f7acbc")
			<< QColor("#003a6c")
			<< QColor("#726930")
			<< QColor("#8f4b2e")
			<< QColor("#f15b6c")
			<< QColor("#6a6da9")
			<< QColor("#a3cf62")
			<< QColor("#8a5d19")
			<< QColor("#d93a49")
			<< QColor("#8552a1")
			<< QColor("#367459")
			<< QColor("#d5c59f")
			<< QColor("#b4534b")
			;
	}

	if (index >= m_colorList.size())
	{
		while (index >= m_colorList.size())
		{
			QColor color(qrand() % 256, qrand() % 256, qrand() % 256);
			m_colorList.append(color);
		}
	}
	
	return m_colorList[index];
}
