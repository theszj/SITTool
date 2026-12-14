#include <QSettings>

#include "SITToolSetting.h"

SITToolSetting::SITToolSetting(const QString &fileName)
{
	mp_Setting = new QSettings(fileName, QSettings::IniFormat);
}

SITToolSetting::~SITToolSetting()
{
	delete mp_Setting;
}

const QString SITToolSetting::getLanguage()
{
	return mp_Setting->value("SITTool/Language", "en").toString();
}

bool SITToolSetting::isLanguageOfEnglish()
{
	return getLanguage() == "en";
}

bool SITToolSetting::isLanguageOfChinese()
{
	return getLanguage() == "zh";
}

const QString SITToolSetting::getAppVersion()
{
	return mp_Setting->value("SITTool/AppVersion", "V1.00").toString();
}

const QString SITToolSetting::getProVersion()
{
	return mp_Setting->value("SITTool/ProjectVersion", "1.00").toString();
}

void SITToolSetting::clear()
{
	mp_Setting->clear();
}

void SITToolSetting::save()
{
	mp_Setting->sync();
}
