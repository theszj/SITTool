#include "ParseDataWorker.h"
#include "UMSimConvertTools.h"

ParseDataWorker::ParseDataWorker(DataType type, QObject *parent)
	: QObject(parent), m_curDataType(type), m_parseTimeInMS(15)
{
	initDataManager();

}

ParseDataWorker::~ParseDataWorker()
{

}

void ParseDataWorker::slotStart()
{
	initParseTimer();
}

void ParseDataWorker::slotStop()
{
	if (mp_parseTimer)
	{
		mp_parseTimer->stop();
		mp_parseTimer->deleteLater();
		mp_parseTimer = nullptr;
	}
}

void ParseDataWorker::slotParseTimeout()
{
	if (m_curDataType == DT_CC1CPU1)
	{
		doParseData(mp_dataManager->m_receiveQueueCC1Cpu1CircularQueue, mp_dataManager->m_cc1Cpu1DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC1CPU2)
	{
		doParseData(mp_dataManager->m_receiveQueueCC1Cpu2CircularQueue, mp_dataManager->m_cc1Cpu2DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC2CPU1)
	{
		doParseData(mp_dataManager->m_receiveQueueCC2Cpu1CircularQueue, mp_dataManager->m_cc2Cpu1DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC2CPU2)
	{
		doParseData(mp_dataManager->m_receiveQueueCC2Cpu2CircularQueue, mp_dataManager->m_CC2Cpu2DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC3CPU1)
	{
		doParseData(mp_dataManager->m_receiveQueueCC3Cpu1CircularQueue, mp_dataManager->m_CC3Cpu1DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC3CPU2)
	{
		doParseData(mp_dataManager->m_receiveQueueCC3Cpu2CircularQueue, mp_dataManager->m_CC3Cpu2DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC4CPU1)
	{
		doParseData(mp_dataManager->m_receiveQueueCC4Cpu1CircularQueue, mp_dataManager->m_CC4Cpu1DataMapLock, m_curDataType);
	}
	else if (m_curDataType == DT_CC4CPU2)
	{
		doParseData(mp_dataManager->m_receiveQueueCC4Cpu2CircularQueue, mp_dataManager->m_CC4Cpu2DataMapLock, m_curDataType);
	}
}

void ParseDataWorker::initParseTimer()
{
	if (!mp_parseTimer)
	{
		mp_parseTimer = new QTimer(nullptr);
		mp_parseTimer->setTimerType(Qt::PreciseTimer);
		connect(mp_parseTimer, &QTimer::timeout, this, &ParseDataWorker::slotParseTimeout);
		mp_parseTimer->start(m_parseTimeInMS);
	}
}

void ParseDataWorker::doParseData(CircularQueue<QByteArray, 1024> &dataCircularQueue, QReadWriteLock &mapLock , DataType type)
{
	while (!dataCircularQueue.empty())
	{
		DataManager *dataManager = DataManager::getInstance();
		QByteArray data = dataCircularQueue.dequeue();

		if (data.size() > 0)
		{
				int  dataNumber, totalNumber, checkSum = 0;     // ID
				short cmdType,cpuId = 0;		  // id
				QByteArray payload;           // 有效载荷数据
				uint32_t address = 0;
				bool ok = PackDataWork::parsePackData(cmdType, cpuId, dataNumber, totalNumber, address, payload, checkSum,  data);
				if (!ok)
				{
					return;
				}

				QString str(payload);
				switch (cmdType)
				{
				case 1://运行，成功返回OK
				{
					SendStatus status;
					status.m_status = true;
					status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap.insert(m_curDataType, status);
					dataManager->m_sendStatusMapLock.unlock();
					
					break;
				}
				case 2://停止，成功返回OK
				{
					SendStatus status;
					status.m_status = true;
					status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap.insert(m_curDataType, status);
					dataManager->m_sendStatusMapLock.unlock();
					break;
				}
				case 3://复位，成功返回OK
				{
					SendStatus status;
					status.m_status = true;
					status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap.insert(m_curDataType, status);
					dataManager->m_sendStatusMapLock.unlock();
					break;
				}
				case 4://复位停止，成功返回OK
				{
					SendStatus status;
					status.m_status = true;
					status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap.insert(m_curDataType, status);
					dataManager->m_sendStatusMapLock.unlock();
					break;
				}
				case 5://读取，返回读取到的十六进制编码的内存数据，8字节补齐，反之Exx
				{
					int index = str.indexOf(",");

					// 2. 转换为8字节的十六进制内存表示
					QByteArray byteArray;
					byteArray.resize(sizeof(double)); // 确保8字节（double通常是8字节）

					QString  varName;
					QString addr = str.mid(1, index - 1);
					if (addr == "fc88")
					{
						varName = QString("g_int_var:%1").arg(m_var += 20);
						dataManager->m_sendStatusMap[m_curDataType].m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, varName.toUtf8(), doChecksum(varName.toUtf8())));
					}

					if (addr == "fc8c")
					{
						varName = QString("g_float_var:%1").arg(m_var1 += 10);
						dataManager->m_sendStatusMap[m_curDataType].m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, varName.toUtf8(), doChecksum(varName.toUtf8())));
					}
					//QString  varName = QString("g_int_var:%1").arg(var+=10);
					// 接口返回的十六进制数据
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap[m_curDataType].m_status = true;
					dataManager->m_sendStatusMapLock.unlock();
					break;
				}
				case 6://写入，成功返回OK
				{
					SendStatus status;
					status.m_status = true;
					status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
					dataManager->m_sendStatusMapLock.lockForWrite();
					dataManager->m_sendStatusMap.insert(m_curDataType, status);
					dataManager->m_sendStatusMapLock.unlock();
					break;
				}
				case 8://构型
				{
					QString elfNames = str.mid(str.indexOf(":") + 1);
					QStringList elfFiles = elfNames.split(',');
					bool check = false;
					QString result = "ELFStructure:Error,";

					for (QString elfName : elfFiles)
					{
						if (elfName.contains("hello.elf") || elfName.contains("CL.elf"))
						{
							check = true;
							result.append(QString("%1,").arg(elfName));
						}
					}

					if (check)
					{
						SendStatus status;
						status.m_status = true;
						status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, QByteArray("ELFStructure:OK"), doChecksum(QByteArray("ELFStructure:OK"))));
						dataManager->m_sendStatusMapLock.lockForWrite();
						dataManager->m_sendStatusMap.insert(m_curDataType, status);
						dataManager->m_sendStatusMapLock.unlock();
					}
					else
					{
						SendStatus status;
						status.m_status = true;
						status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, result.toUtf8(), doChecksum(result.toUtf8())));
						dataManager->m_sendStatusMapLock.lockForWrite();
						dataManager->m_sendStatusMap.insert(m_curDataType, status);
						dataManager->m_sendStatusMapLock.unlock();
					}
					break;
				}
				case 9://固化
				{
					int curCheckSum = doChecksum(payload);
					if (checkSum == curCheckSum)
					{
						if (dataNumber == 0)
						{
							//查看路径是否存在，不存在创建
							QString filePathDir = QString("%1/%2").arg(ApplicationTools::getDataPath()).arg(m_curDataType);
							QDir dir(filePathDir);
							if (!dir.exists())
							{
								dir.mkpath(".");
							}							

							QString filePathName = QString("%1/%2/%3.bin").arg(ApplicationTools::getDataPath()).arg(m_curDataType).arg(address);
							m_file.setFileName(filePathName);
							if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
							{
								int a = 0;
								return;
							}
							
						}
			
						QByteArray byteArray;
						int result = m_file.write(payload);
						if (result)
						{
							byteArray = QString("success").toUtf8();
						}

						SendStatus status;
						status.m_status = true;
						status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, byteArray, doChecksum(byteArray)));
						dataManager->m_sendStatusMapLock.lockForWrite();
						dataManager->m_sendStatusMap.insert(m_curDataType, status);
						dataManager->m_sendStatusMapLock.unlock();
						if (dataNumber == totalNumber)
						{
							m_file.close();
						}
					}
					else
					{
						QByteArray byteArray;
						int result = m_file.write(payload);
						if (result)
						{
							byteArray = QString("error").toUtf8();
						}

						SendStatus status;
						status.m_status = true;
						status.m_sendArrayVector.append(PackDataWork::makePackData(cmdType, cpuId, dataNumber, totalNumber, address, byteArray, doChecksum(byteArray)));
						dataManager->m_sendStatusMapLock.lockForWrite();
						dataManager->m_sendStatusMap.insert(m_curDataType, status);
						dataManager->m_sendStatusMapLock.unlock();
					}

					break;
				}
				default:
					break;
				}
		}
	}
}


void ParseDataWorker::initDataManager()
{
	mp_dataManager = DataManager::getInstance();
}
