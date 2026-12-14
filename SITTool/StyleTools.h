#pragma once
#include <QColor>

#pragma once
#include <QColor>
#include<QObject>
#include<QFile>

//const QColor IconDefaultColor = QColor("#2b579a");		//浅蓝

const QColor IconDefaultColor = QColor("#5DD1DF");		//浅蓝
const QColor IconActiveColor = QColor("#7FFFD4");		//蓝绿
const QColor IconDisableColor = QColor("#A9A9A9");		//灰色
const QColor IconSelectedColor = QColor("#00FFFF");		//亮蓝
const QColor IconWarningRedColor = QColor("#FF0000");	//红色
const QColor IconColourlessColor = QColor("#FFFFFF");	//无色
const QColor IconBlueColor = QColor("#00008B");			//深蓝
//const QColor IconGreenColor = QColor("#90EE90");		//浅绿
const QColor IconGreenColor = QColor("#00DA00");		//绿色
const QColor IconWhiteColor = QColor(Qt::white);		//白色

const QColor IconActionDefaultColor = IconDefaultColor;
const QColor IconActionActiveColor = IconActiveColor;
const QColor IconActionDisableColor = IconDisableColor;
const QColor IconActionSelectedColor = IconSelectedColor;
const QColor IconActionWarningColor = IconWarningRedColor;

const QColor IconWindowDefaultColor = IconDefaultColor;
const QColor IconWindowActiveColor = IconActiveColor;
const QColor IconWindowDisableColor = IconDisableColor;
const QColor IconWindowSelectedColor = IconSelectedColor;
const QColor IconWindowWarningColor = IconWarningRedColor;

//测试运行控制界面灯的颜色
const QColor IconChangeColor = IconColourlessColor;
const QColor IconScriptErrorColor = IconWarningRedColor;
const QColor IconFinishSuccessColor = IconBlueColor;
const QColor IconTestingStatusColor = IconGreenColor;
const QColor IconNoTestStatusColor = IconDisableColor;

const QColor AppIconColor = IconDefaultColor;

class StyleTool :public QObject
{
public:
	StyleTool();
	~StyleTool();
};

