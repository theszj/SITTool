#include "UDPOperWorker.h"

UDPOperWorker::UDPOperWorker(int softwareType, int targetSoftware, QObject *parent)
	: QObject(parent), m_softwareType(softwareType), m_targetSoftware(targetSoftware)
{
}

UDPOperWorker::~UDPOperWorker()
{
	if (mp_udpSocket)
	{
		mp_udpSocket->close();
		delete mp_udpSocket;
		mp_udpSocket = nullptr;
	}
}

void UDPOperWorker::slotStartDeal()
{
	m_running = true;
	if (mp_udpSocket == nullptr)
	{
		mp_udpSocket = new QUdpSocket(this);
	}
}

void UDPOperWorker::slotStopDeal()
{
	m_running = false;
	if (mp_udpSocket)
	{
		mp_udpSocket->close();
	}
}
