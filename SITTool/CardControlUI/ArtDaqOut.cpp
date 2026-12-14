#include "ArtDaqOut.h"

#include "Lib/Art_DAQ.h"

#include <QString>

ArtDaqOut::ArtDaqOut()
{
	for (int i = 0; i < kPortCount; ++i)
	{
		m_doTask[i] = nullptr;
		m_diTask[i] = nullptr;
		m_doOpen[i] = false;
		m_diFailed[i] = false;
	}
}

ArtDaqOut::~ArtDaqOut()
{
	for (int i = 0; i < kPortCount; ++i)
	{
		closePort(kFirstPort + i);
	}
}

int ArtDaqOut::indexOf(int portNum) const
{
	if (portNum < kFirstPort || portNum >= kFirstPort + kPortCount)
	{
		return -1;
	}
	return portNum - kFirstPort;
}

int ArtDaqOut::openPort(int portNum)
{
	const int idx = indexOf(portNum);
	if (idx < 0)
	{
		return -1;
	}
	if (m_doOpen[idx])
	{
		return 0;
	}

	TaskHandle task = 0;
	int32 rc = ArtDAQ_CreateTask("", &task);
	if (rc < 0)
	{
		return int(rc);
	}

	// 每台设备一个端口，8 位全用（P4.0~P4.4 / P5.0~P5.4 / P6.0~P6.4 / P7.0~P7.4，高 3 位闲置）
	const QByteArray lines =
		QString::fromLatin1("Dev1/port%1/line0:7").arg(portNum).toLatin1();

	rc = ArtDAQ_CreateDOChan(task, lines.constData(), "", ArtDAQ_Val_ChanForAllLines);
	if (rc < 0)
	{
		ArtDAQ_ClearTask(task);
		return int(rc);
	}

	m_doTask[idx] = task;
	m_doOpen[idx] = true;
	return 0;
}

int ArtDaqOut::writePort(int portNum, uint8_t data)
{
	const int idx = indexOf(portNum);
	if (idx < 0)
	{
		return -1;
	}
	if (!m_doOpen[idx])
	{
		const int openRc = openPort(portNum);
		if (openRc != 0)
		{
			return openRc;
		}
	}

	// autoStart=1：首个样点自动启动 Task，之后每次写就是"刷新一次输出"（软件定时、单点）
	const int32 rc = ArtDAQ_WriteDigitalLines(static_cast<TaskHandle>(m_doTask[idx]),
		1, 1, 10.0, ArtDAQ_Val_GroupByChannel, &data, nullptr, nullptr);

	// ArtDAQ 负值=错误、正值=warning；warning 不该让上层判"写失败"
	return (rc < 0) ? int(rc) : 0;
}

int ArtDaqOut::readPort(int portNum, uint8_t &data)
{
	const int idx = indexOf(portNum);
	if (idx < 0)
	{
		return -1;
	}
	if (m_diFailed[idx])
	{
		return -2;	// 已知不支持回读，别再反复建任务
	}

	if (m_diTask[idx] == nullptr)
	{
		TaskHandle task = 0;
		int32 rc = ArtDAQ_CreateTask("", &task);
		if (rc < 0)
		{
			m_diFailed[idx] = true;
			return int(rc);
		}

		const QByteArray lines =
			QString::fromLatin1("Dev1/port%1/line0:7").arg(portNum).toLatin1();

		rc = ArtDAQ_CreateDIChan(task, lines.constData(), "", ArtDAQ_Val_ChanForAllLines);
		if (rc < 0)
		{
			ArtDAQ_ClearTask(task);
			m_diFailed[idx] = true;		// 该端口不能既做 DO 又做 DI
			return int(rc);
		}
		m_diTask[idx] = task;
	}

	uInt8 buf[1] = { 0 };
	int32 sampsPerChanRead = 0;
	int32 numBytesPerSamp = 0;

	const int32 rc = ArtDAQ_ReadDigitalLines(static_cast<TaskHandle>(m_diTask[idx]),
		1, 10.0, ArtDAQ_Val_GroupByChannel, buf, 1,
		&sampsPerChanRead, &numBytesPerSamp, nullptr);
	if (rc < 0)
	{
		return int(rc);
	}

	data = static_cast<uint8_t>(buf[0]);
	return 0;
}

void ArtDaqOut::closePort(int portNum)
{
	const int idx = indexOf(portNum);
	if (idx < 0)
	{
		return;
	}

	if (m_doTask[idx] != nullptr)
	{
		TaskHandle task = static_cast<TaskHandle>(m_doTask[idx]);
		ArtDAQ_StopTask(task);
		ArtDAQ_ClearTask(task);
		m_doTask[idx] = nullptr;
	}

	if (m_diTask[idx] != nullptr)
	{
		TaskHandle task = static_cast<TaskHandle>(m_diTask[idx]);
		ArtDAQ_StopTask(task);
		ArtDAQ_ClearTask(task);
		m_diTask[idx] = nullptr;
	}

	m_doOpen[idx] = false;
}
