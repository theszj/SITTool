#include "UMSimConvertSetting.h"

#include <QSettings>

UMSimConvertSetting::UMSimConvertSetting(const QString &fileName)
{
	mp_Setting = new QSettings(fileName, QSettings::IniFormat);
}

UMSimConvertSetting::~UMSimConvertSetting()
{
	delete mp_Setting;
}

const QString UMSimConvertSetting::getLanguage()
{
	return mp_Setting->value("UMSimConvert/Language","en").toString();
}

bool UMSimConvertSetting::isLanguageOfEnglish()
{
	return getLanguage() == "en";
}

bool UMSimConvertSetting::isLanguageOfChinese()
{
	return getLanguage() == "zh";
}

void UMSimConvertSetting::setLanguage(const QString &language)
{
	mp_Setting->setValue("UMSimConvert/Language", language);
}

const QString UMSimConvertSetting::getAppVersion()
{
	return mp_Setting->value("UMSimConvert/AppVersion", "V1.00").toString();
}

const QString UMSimConvertSetting::getProVersion()
{
	return mp_Setting->value("UMSimConvert/ProjectVersion", "V1.00").toString();
}

const QString UMSimConvertSetting::getLocalPortCTL()
{
	return mp_Setting->value("UMSimConvert/LocalPortCTL", "20033").toString();
}

const QString UMSimConvertSetting::getLocalPortVMC()
{
	return mp_Setting->value("UMSimConvert/LocalPortVMC", "20031").toString();
}

const QString UMSimConvertSetting::getLocalPortAIR()
{
	return mp_Setting->value("UMSimConvert/LocalPortAIR", "21020").toString();
}

const QString UMSimConvertSetting::getLocalPortSensor()
{
	return mp_Setting->value("UMSimConvert/LocalPortSensor", "20032").toString();
}

const QString UMSimConvertSetting::getLocalPortC()
{
	return mp_Setting->value("UMSimConvert/LocalPortC", "11020").toString();
}

const QString UMSimConvertSetting::getLocalPortU()
{
	return mp_Setting->value("UMSimConvert/LocalPortU", "11021").toString();
}

const QString UMSimConvertSetting::getLocalPortK()
{
	return mp_Setting->value("UMSimConvert/LocalPortK", "11022").toString();
}

const QString UMSimConvertSetting::getRemotePortCTL()
{
	return mp_Setting->value("UMSimConvert/RemotePortCTL", "11047").toString();
}

const QString UMSimConvertSetting::getRemotePortVMC()
{
	return mp_Setting->value("UMSimConvert/RemotePortVMC", "11035").toString();
}

const QString UMSimConvertSetting::getMulticastIP()
{
	return mp_Setting->value("UMSimConvert/MulticastIP", "225.0.0.5").toString();
}

const QString UMSimConvertSetting::getHydLowTime()
{
	return mp_Setting->value("UMSimConvert/HydLowTime", "60").toString();
}

void UMSimConvertSetting::clear()
{
	mp_Setting->clear();
}

void UMSimConvertSetting::save()
{
	mp_Setting->sync();
}
