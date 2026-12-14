#include "DataManager.h"

DataManager DataManager::m_instance;

DataManager::DataManager(QObject *parent)
{

}

DataManager::~DataManager()
{

}

void DataManager::initConfigInfo()
{
	m_configInfo = getConfigInfo();
}

void DataManager::saveConfigInfo()
{
	::saveConfigInfo(m_configInfo);
}
