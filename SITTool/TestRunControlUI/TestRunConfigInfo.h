#pragma once
#include <QString>
#include <QByteArray>	// S12：固化四段式负载是二进制，不能走 QString
#include <QList>
#include <QFile>
#include <QDomDocument>
#include <QDomElement>
#include <QDomText>
#include <QTextStream>

#include "../SITToolForward.h"

//QStandardItem树形图的类型（无目标、测试项级、测试任务级、脚本级）
enum ItemType { OtherItem, TestItem, TaskItem, ScriptItem, NullItem };

//命令类型
enum CmdType
{
	CmdRun = 0x01,  //运行
	CmdStop = 0x02,  //停止  【DEPRECATED：U15 转离散量 DIF_ATT 后删】
	CmdReset = 0x03,  //复位  【DEPRECATED：U15 转离散量 DIF_RESET 后删】
	CmdResetAndStop = 0x04,  //复位-停止  【DEPRECATED：U15 转离散量组合后删】
	CmdReadData = 0x05,  //读取内存  【DEPRECATED：U13 已删调用，保留枚举防历史脚本反序列化报错】
	CmdWriteData = 0x06,  //写入内存  【DEPRECATED：同上】
	CmdTimeElapsed = 0x07,  //延时
	CmdStructure = 0x08,  //构型
	CmdSolidify = 0x09,  //固化
	// U14 新增（03 §3.3.1，取值空间待飞控方确认）
	CmdAddrQuery = 0x10,    //地址查询
	CmdSpaceInfo = 0x11,    //空间信息
	CmdCfgDownload = 0x12,  //配置下发
	CmdCfgAck = 0x13,       //配置回执
	CmdDebugStatus = 0x14,  //调试状态
	CmdCancelStructure = 0x15, //取消构型（U53）
};
QString getCmdTypeToStr(CmdType cmdType);
/* S17：形参改 const 引用 —— 函数只读它（内部已 copy 成 name 再处理），
   原来收非 const 引用导致 `QstringTotypeName(combo->currentText())` 这种临时量
   在 GCC 下直接编不过（MSVC 只给 C4239 警告）。 */
CmdType QstringTotypeName(const QString &typeName);
bool isDeprecatedScriptCmd(CmdType cmdType);	//是否已停用的测试项（读取内存/写入内存）

//CPU执行状态
enum CPURunStatus
{
	CPUInit,	//初始状态		
	CPURuning,  //运行中
	CPUStop,	//停止状态
	CPUReset,	//复位状态
	CPUResetAndStop,  //复位-停止状态
	CPUStructureSuccess,	//构型成功
	CPUStructureFailed,		//构型失败
	CPUSolidifying,  //固化中
};

//错误反馈状态
enum ErrorStatus
{
	//执行成功	执行超时	执行错误	停止
	RunSuccess, RunOverTime, RunError, RunStop
};

/*
脚本基本信息
*/

class ScriptInfo
{
public:
	int m_index;					//测试序号

	CmdType m_cmdType;				//测试项(1-7 运行、停止、复位、复位-停止、读取内存、写入内存、延时 8:构型 9:固化)
	QString m_cpuName;				//cpu名称
	QString m_elfName;				//elf名称
	QString m_varName;				//选择变量名称
	QString m_parameterInfo;		//写入或延时的值

	/* S12：二进制负载旁路。
	   表 8 的固化负载含 0x00/≥0x80 字节，若走 m_parameterInfo(QString) 再 .toUtf8()
	   会被当成文本编码重组，字节数与内容都不对。非空时优先用它。 */
	QByteArray m_payloadBytes;

	bool m_status;				//测试结果状态
};

class ScriptFile
{
	QString filePath;
	QList<ScriptInfo> scriptInfos;
};

/*
任务执行进度
用于进度条显示
*/
class TaskProgrss
{
public:
	int m_instructTotal = 0;	//指令总数
	int m_finishCount = 0;	//完成指令计算
};


/*
配置信息 xml管理器
*/
class TestRunConfigInfoXMLManager {
public:
	TestRunConfigInfoXMLManager() {}
	~TestRunConfigInfoXMLManager() {}
	/*
	测试项的xml文件指令获取
	*/

	static bool parseFromScriptXML(QList<ScriptInfo> &scriptInfos, const QString &fullName);	//解析测试脚本信息
	static bool saveToScriptXML(const QList<ScriptInfo> &scriptInfos, const QString &fullName);	//保存测试脚本信息
};