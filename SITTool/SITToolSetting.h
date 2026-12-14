#pragma once

#include <QString>

class QSettings;

class SITToolSetting
{
public:
	explicit SITToolSetting(const QString &fileName);
	~SITToolSetting();
	
	const QString getLanguage();
	bool isLanguageOfEnglish();
	bool isLanguageOfChinese();

	const QString getAppVersion();
	const QString getProVersion();

	void clear();
	void save();

private:
	QSettings *mp_Setting; // 设置
};

