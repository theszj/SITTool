#ifndef UMSIMCONVERTTOOLS_H
#define UMSIMCONVERTTOOLS_H

#include <QObject>

#include "UMSimConvertForward.h"
#include "UMSimConvertSetting.h"

class UMSim_Convert;
extern UMSim_Convert *gp_UMSim_Convert;

extern UMSimConvertSetting *gp_setting;
void initUMSimConvertSetting();

void initLanguage();

extern QtAwesome *gp_awesomeFont;
bool initAwesomeFont();

const QString getICDPath();
bool createICDPath();
const QString getICDBasePath();
bool createICDBasePath();
const QString getICDConvertPath();
bool createICDConvertPath();
const QString getDataPath();
bool createDataPath();

#endif // UMSIMCONVERTTOOLS_H
