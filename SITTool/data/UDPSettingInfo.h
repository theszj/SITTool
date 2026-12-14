#pragma once

/*
	UDPSettingInfo —— UDP 通信配置信息（项目内文件）

	从原 common/MLFT_Tools/UDPSettingInfo.h 移入本项目（SITTool），
	与 MLFT_Tools 项目彻底解耦。

	用途：VariablePlotUI / PlotUI 的通信参数。（原 ToolSettingInfo 的 UDP 配置段已随该结构删除）
*/

#include <QString>

class UDPSettingInfo
{
public:
	QString m_udpType;			// "PTP" 或 "Multicast"

	// PTP（点对点）模式
	QString m_ptpRemoteIp;
	int m_ptpRemotePort = 0;
	int m_ptpLocalPort = 0;

	// Multicast（组播）模式
	QString m_multicastIp;
	int m_multicastPort = 0;
};
