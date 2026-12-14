#pragma once

#include <QString>
#include <QList>

/*
	通道信息
		通道数量
		每个通道对应的字符串
		0->A
		1->B
		2->C
		3->D
*/
class MultiChannelInfo
{
public:
	MultiChannelInfo() :
		m_channelCount(0)
	{}

	MultiChannelInfo(const int channelCount, const QList<QString> &channelNameList) :
		m_channelCount(channelCount), m_channelNameList(channelNameList)
	{}

	int m_channelCount;	// 通道数量
	QList<QString> m_channelNameList;	// 通道名称列表
};
