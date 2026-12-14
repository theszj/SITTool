#ifndef UMSIMCONVERTSETTING_H
#define UMSIMCONVERTSETTING_H


#include <QString>

class QSettings;

class UMSimConvertSetting 
{
public:
	explicit UMSimConvertSetting(const QString &fileName);
	~UMSimConvertSetting();

	const QString getLanguage();
	bool isLanguageOfEnglish();
	bool isLanguageOfChinese();
	void setLanguage(const QString &language);

	const QString getAppVersion();
	const QString getProVersion();
	
	//组播端口和地址
	const QString getLocalPortCTL();
	const QString getLocalPortVMC();
	const QString getLocalPortAIR();
	const QString getLocalPortSensor();
	const QString getLocalPortC();
	const QString getLocalPortU();
	const QString getLocalPortK();
	const QString getRemotePortCTL();
	const QString getRemotePortVMC();
	const QString getMulticastIP();
	const QString getHydLowTime();

	void clear();
	void save();

private:
	QSettings *mp_Setting;//设置
	
};

#endif // UMSIMCONVERTSETTING_H
