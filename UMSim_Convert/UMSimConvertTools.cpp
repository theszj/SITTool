#include "UMSimConvertTools.h"

UMSimConvertSetting *gp_setting = nullptr;

void initUMSimConvertSetting()
{
	QString configPath = ApplicationTools::getConfigPath();
	QString fileName = QString("%1%2%3").arg(configPath).arg(QDir::separator()).arg("UMSimConvert.init");
	gp_setting = new UMSimConvertSetting(fileName);
}

QtAwesome *gp_awesomeFont = nullptr;
bool initAwesomeFont()
{
	gp_awesomeFont = new QtAwesome();
	return gp_awesomeFont->initFontAwesome();
}

const QString getICDPath()
{
	return QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg("ICD");
}
bool createICDPath()
{
	QDir dir;
	return dir.mkpath(getICDPath());
}
const QString getICDBasePath()
{
	return QString("%1/%2").arg(getICDPath()).arg("Base");
}

bool createICDBasePath()
{
	QDir dir;
	return dir.mkpath(getICDBasePath());
}

const QString getICDConvertPath()
{
	return QString("%1/%2").arg(getICDPath()).arg("Convert");
}

bool createICDConvertPath()
{
	QDir dir;
	return dir.mkpath(getICDConvertPath());
}

const QString getDataPath()
{
	return QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg("data");
}

bool createDataPath()
{
	QDir dir;
	return dir.mkpath(getDataPath());
}
void initLanguage()
{
	QString qmName;
	bool isEnglish = true;

	if (gp_setting->isLanguageOfChinese())
	{
		qmName += ":/UMSimConvert/UMSimConvert_zh.qm";
		isEnglish = false;
	}
	if (!isEnglish)
	{
		QTranslator *globalTranslator = ApplicationTools::getTranslator();
		bool ok = globalTranslator->load(qmName);
		ok = qApp->installTranslator(globalTranslator);
		int a = 0;
	}
	else
	{
		QTranslator *globalTranslator = ApplicationTools::getTranslator();
		qApp->removeTranslator(globalTranslator);
	}
	if (isEnglish)
	{
		Log::info(QString("Set language of English."));
	}
	else
	{
		Log::info(QString("Set language of Chinese."));
	}
}