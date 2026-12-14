#include <QHostAddress>
#include <QNetworkInterface>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QSysInfo>
#include <QDesktopWidget>
#include <QFileInfoList>
#include <QDir>
#include <QLibrary>
#include <QTimer>
#include <QHostInfo>
#include <QSettings>
#include <QProcess>
#include "Windows.h"
#include "CheckTaskFactory.h"
#include "HealthManageDialog.h"
#include "../Data/DataManager.h"
#include "Lib/DMCSCSL.h"
#include "conio.h"
#include "Lib/StdAfx.h"


CheckTask::CheckTask(QObject *object, const QString &finishFunName, unsigned int checkItemID) :
	mp_object(object), m_finishFunName(finishFunName), m_checkItemID(checkItemID)
{
	QList<QPair<QString, QString>> result;
	HealthManageDialog::getCheckItemInfo(checkItemID, result);
	for (int i = 0; i < result.size(); i++)
	{
		m_checkName << result[i].first;
	}
}

void SoftWareInfoTask::run()
{
	//host
	QString resInfo;
	QString hostName = QHostInfo::localHostName();

	//ip
	QString ip;

	QList<QNetworkInterface> interFaceList = QNetworkInterface::allInterfaces();
	for (int i = 0; i< interFaceList.size(); i++)
	{
		QNetworkInterface interfaceIP = interFaceList.at(i);
		if (interfaceIP.flags().testFlag(QNetworkInterface::IsRunning))
		{
			QList<QNetworkAddressEntry> entryList = interfaceIP.addressEntries();
			foreach(QNetworkAddressEntry entry, entryList)
			{
				if (QAbstractSocket::IPv4Protocol == entry.ip().protocol() &&
					entry.ip() != QHostAddress::LocalHost && entry.ip().toString().startsWith("192.168."))
				{
					ip = entry.ip().toString();
					break;
				}
			}
		}
	}

	//CPU信息
	QString cpuDescribe;
	QSettings cpuSettings("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", QSettings::NativeFormat);
	cpuDescribe = cpuSettings.value("ProcessorNameString").toString();


	//显卡信息
	QProcess process;
	process.start("cmd.exe", QStringList() << "/c" << "wmic path win32_videocontroller get name");
	process.waitForFinished();
	QString output(process.readAllStandardOutput());

	QStringList lines = output.split("\r\r\n");
	QStringList items = lines.at(1).trimmed().split("  ");
	QString dcardDescribe = items.at(0); //获取显卡型号


	//计算机内存
	QString memDescribe;
	MEMORYSTATUSEX statex;
	statex.dwLength = sizeof(statex);
	GlobalMemoryStatusEx(&statex);
	float totalMem = statex.ullTotalPhys  / 1024 /1024 /1024;
	float freeMem = statex.ullAvailPhys / 1024 / 1024 / 1024;

    memDescribe = QString::fromLocal8Bit("可用 %1 GB / 共 %2 GB").
		arg(QString::asprintf("%.2f", freeMem)).arg(QString::asprintf("%.2f", totalMem));

	//计算机操作系统
	QString osDescirbe;
	typedef BOOL(WINAPI *LPFN_ISWOW64PROCESS) (HANDLE, PBOOL);
	LPFN_ISWOW64PROCESS fnIsWow64Process;
	BOOL bIsWow64 = FALSE;
	fnIsWow64Process = (LPFN_ISWOW64PROCESS)GetProcAddress(GetModuleHandle(TEXT("kernel32")), "IsWow64Process");
	if (NULL != fnIsWow64Process)
	{
		fnIsWow64Process(GetCurrentProcess(), &bIsWow64);
	}
	QString sysBit = "unknown";
	if (bIsWow64)
	{
		sysBit = QString::fromLocal8Bit("64位");
	}
	else
	{
		sysBit = QString::fromLocal8Bit("32位");
	}

	osDescirbe = QSysInfo::prettyProductName() + " " + sysBit;
	
	
	//计算机硬盘信息
	QString diskDescribe;
	QFileInfoList list = QDir::drives();
	foreach(QFileInfo dir, list)
	{
		QString dirName = dir.absolutePath();
		dirName.remove("/");
		LPCWSTR lpcwstrDriver = (LPCWSTR)dirName.utf16();
		ULARGE_INTEGER liFreeBytesAvailable, liTotalBytes, liTotalFreeBytes;
		if (GetDiskFreeSpaceEx(lpcwstrDriver, &liFreeBytesAvailable, &liTotalBytes, &liTotalFreeBytes))
		{
			QString free = QString::number((double)liTotalFreeBytes.QuadPart / 1024 / 1024 / 1024, 'f', 1);
			free += "G";
			QString all = QString::number((double)liTotalBytes.QuadPart / 1024 / 1024 / 1024, 'f', 1);
			all += "G";

			QString str = QString::fromLocal8Bit("%1 %2可用; 共%3 \n").arg(dirName, free, all);
			diskDescribe += str;
		}
	}


	//填充检测参数
	QStringList resList;

	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[0]).arg(hostName);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[1]).arg(ip);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[2]).arg(cpuDescribe);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[3]).arg(dcardDescribe);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[4]).arg(memDescribe);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[5]).arg(osDescirbe);
	resList.append(resInfo);
	resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[6]).arg(diskDescribe);
	resList.append(resInfo);

	std::string str = m_finishFunName.toStdString();
	//QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::BlockingQueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
	QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::QueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
}


void CardConnectivityTask::run()
{
	QThread::sleep(5);

	int32 count = 0;
	DMCSCSL_DEV_NODE* pDeviceNode = NULL;
	int bufferSize = 0;

	// 先获取设备数量，以确定申请多大的缓冲区
	DMCSCSL_GetDeviceList(DEV_CLASS_DAQ, NULL, 0, &count);

	bufferSize = count * sizeof(DMCSCSL_DEV_NODE);
	pDeviceNode = new DMCSCSL_DEV_NODE[count];

	// 获取设备信息
	DMCSCSL_GetDeviceList(DEV_CLASS_DAQ, pDeviceNode, bufferSize, &count);

	//for (int i = 0; i < count; i++)
	//{
	//	// 过滤在线设备
	//	if ((pDeviceNode[i].DevNodeStatus & DN_STARTED) != 0)
	//	{
	//		printf("name:%s type:%s SN:%u\n", pDeviceNode[i].DeviceName, pDeviceNode[i].DeviceType, pDeviceNode[i].SerialNumber);
	//	}
	//}

	// 设备发现相关变量
	U64 ProductSerialNumList[32];        // 存储发现的产品序列号列表（最多32个）
	U32 nActDeviceCnt = 0;               // 实际发现的设备数量
	memset(ProductSerialNumList, 0, sizeof(ProductSerialNumList)); // 初始化序列号列表
	ARTCOMX1V_COM_FindProductSerialNum(ProductSerialNumList, 32, &nActDeviceCnt);


	QStringList resList;

	QString resInfo = QString::fromLocal8Bit("%1=%2\n名称:%3 类型:%4 SN:%5").arg(m_checkName[0]).arg(count > 0 ? "success" : "error")
		.arg(pDeviceNode[0].DeviceName).arg(pDeviceNode[0].DeviceType).arg(pDeviceNode[0].SerialNumber);
	resList.append(resInfo);

	resInfo = QString::fromLocal8Bit("%1=%2\n设备序列号:%3").arg(m_checkName[1]).arg(nActDeviceCnt > 0 ? "success" : "error")
		.arg(ProductSerialNumList[0]);
	resList.append(resInfo);

	std::string str = m_finishFunName.toStdString();
	//QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::BlockingQueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
	QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::QueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
}




void UDPConnectivityTask::run()
{
	QThread::sleep(5);

	QStringList resList;

	QProcess pingProcess;
	QString strArg = QString("ping %1 -n 1 -w 2000").arg("127.0.0.1");
	pingProcess.start(strArg, QIODevice::ReadOnly);
	pingProcess.waitForFinished(-1);

	QString p_stdout = QString::fromLocal8Bit(pingProcess.readAllStandardOutput());

	for (int i = 0; i <  m_checkName.size(); i++)
	{
		QString resInfo = QString::fromLocal8Bit("%1=%2").arg(m_checkName[i]).arg(p_stdout.contains("TTL=") ? "success" : "error");
		resList.append(resInfo);
	}

	std::string str = m_finishFunName.toStdString();
	//QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::BlockingQueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
	QMetaObject::invokeMethod(mp_object, str.c_str(), Qt::QueuedConnection, Q_ARG(unsigned int, m_checkItemID), Q_ARG(QStringList, resList));
}