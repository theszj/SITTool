#ifndef _ARTCOMX1V_PORTS_DEVICE_
#define _ARTCOMX1V_PORTS_DEVICE_

#include "windows.h"

#ifndef _HUMANIZED_DATA_TYPE
#define _HUMANIZED_DATA_TYPE
	// #################### 人性化的数据类型定义 #####################
	// Humanized data types definition
	typedef char				I8;		// 8位有符号整型数据
	typedef unsigned char		U8;		// 8位无符号整型数据
	typedef short				I16;	// 16位有符号整型数据
	typedef unsigned short		U16;	// 16位无符号整型数据
	typedef long				I32;	// 32位有符号整型数据
	typedef unsigned long		U32;	// 32位无符号整型数据
	typedef __int64				I64;	// 64位有符号整型数据
	typedef unsigned __int64	U64;	// 64位无符号整型数据
	typedef float				F32;	// 32位浮点数据(单精度，同为labVIEW中的SGL)
	typedef double				F64;	// 64位浮点数据(双精度，同为labVIEW中的DBL)
#endif // _HUMANIZED_DATA_TYPE

// ARTCOMX1V版本信息(=152Bytes)
typedef struct _ARTCOMX1V_COM_VERSION_INFO
{
	U64 nComDrvVersion;	// 串口驱动程序(ARTCOMX1VCom.sys)版本号(若等于20240522101532,表示2024年5月22日 10点15分32秒)
	U64 nBusDrvVersion;	// 总线驱动程序(ARTCOMX1VBus.sys)版本号(若等于20240522101532,表示2024年5月22日 10点15分32秒)
	U64 nDllVersion;	// 动态库ARTCOMX1VPorts.dll版本号(若等于20241206101532,表示2024年12月06日 10点15分32秒)

	U32 nPcbVersion;	// PCB板的版本号
	U32 nFpgaVersion;	// 硬件FPGA版本号

	U32 nReserved[32];	// 保留
} ARTCOMX1V_COM_VERSION_INFO, *PARTCOMX1V_COM_VERSION_INFO;

// ARTCOMX1V设备信息(=360Bytes)
typedef struct _ARTCOMX1V_COM_DEVICE_INFO
{
	U16 nVendorId;					// 厂商Id, 固定为0x1E42
	U16 nDeviceId;					// 设备Id，如0x6216, 0x6233
	U32 nBusNum;					// 当前串口所在总线号[0, N-1], N为总线个数
	U32 nSlotNum;					// 槽位号(即指当前设备在nBusNum上的设备号)
	U32 nFunctionNum;				// 当前串口所在功能号[0, 3]

	U32 nBusType;					// 总线类型(产品总线类型：PXI、PCI等,厂商有约定， 0x2008：表示为PXI总线产品  0x2012：表示为PXI-E总线产品)
	U16 nMainProductType;			// 主产品型号(如PXI6216,则此值等于0x6216)
	U16 nSubProductType;			// 子产品类型(0=PXI6216, 1=PXI6216A, 1=PXI6216B), 该值来自于PCI配置空间RevisionId

	U32 nDeviceCount;				// 该设备在本系统中的总台数
	U32 nDeviceNum;					// 当前串口所在设备号[0, N-1], N为设备台数， 该设备号为逻辑号，以系统加载它的设备驱动程序时的顺序号。
	U64 nProductSerialNum;			// 产品序列号

	U32 nDevLogicIdx;				// 当前设备的逻辑号
	U32 nDevPhysIdx;				// 当前设备的物理号
	U32 nUserId;					// 用户Id号

	U32 nPortCount;					// 该设备所提供的端口总数量(PXI6216=16, PXI6216=24, PXIe6216=24)
	U32 nPortNum;					// 当前串口所在设备中的端口号[0, N], N为该设备的总串口数量(PXI6216=16, PXI6216=24, PXIe6216=24)
	U32 nReserved0[16];				// 保留

	U64 nRecvFifoDepth;				// 接收FIFO深度(Byte)
	U64 nRecvBufDepth;				// 接收Buffer深度(Byte)
	U32 nReserved1[16];				// 保留

	U64 nSendFifoDepth;				// 发送FIFO深度(Byte)
	U64 nSendBufDepth;				// 发送Buffer深度(Byte)
	U32 nReserved2[16];				// 保留

	U32 nE2pSize;					// E2P空间大小(字节数)
	U32 nReserved3[31];				// 保留
} ARTCOMX1V_COM_DEVICE_INFO, *PARTCOMX1V_COM_DEVICE_INFO;

// 总线类型(BusType)定义
#define BUS_TYPE_USB		0x0000 // USB总线
#define BUS_TYPE_PCI		0x2007 // PCI总线
#define BUS_TYPE_PXI		0x2008 // PXI总线
#define BUS_TYPE_PC104PLUS	0x2009 // PC104＋总线
#define BUS_TYPE_CPCI		0x2010 // CPCI总线
#define BUS_TYPE_PCIE		0x2011 // PCI-E总线
#define BUS_TYPE_PXIE		0x2012 // PXI-E总线
#define BUS_TYPE_CPCIE		0x2013 // CPCI-E总线
#define BUS_TYPE_ENET		0x2024 // 以太网总线

// ARTCOMX1V端口信息(=200Bytes)
typedef struct _ARTCOMX1V_COM_PORT_INFO
{
	U64 nProductSerialNum;		// 产品序列号
	U32 nPortCount;				// 该设备所提供的端口总数量(PXI6216=16, PXI6216=24, PXIe6216=24)
	U32 nPortNum;				// 当前串口所在设备中的端口号[0, N], N为该设备的总串口数量(PXI6216=16, PXI6216=24, PXIe6216=24)
	U32 nComNum;				// 当前COM号,若串口名称为"COM3",则该信息值为3, 若串口名称为"COM12",则该信息值为12 
	char szPortName[16];		// 当前端口的串口名称(窄字符),如"COM3", "COM12"等
	WCHAR wzPortName[16];		// 当前端口的串口名称(宽字符),如"COM3", "COM12"等

	U32 nReserved[32];			// 保留
} ARTCOMX1V_COM_PORT_INFO, *PARTCOMX1V_COM_PORT_INFO;

// ARTCOMX1V工作参数(=328Bytes)
typedef struct _ARTCOMX1V_COM_WORK_PARAM
{
	U32 nBaudRate;				// 用户设定的波特率,单位：bps,取值有: 75, 110, 134, 300, 600, 1200, 2400, 4800, 9600, 14400, 19200, 38400, 56000, 57600, 115200, 128000, 230400, 460800, 921600, 1843300, 2000000, 2500000, 5000000, 8000000, 10000000(具体范围应根据指定设备的支持)
	U32 nParity;				// 校验位(0=无校验(None), 1=奇数校验(Odd), 2=偶数校验(Even), 3=Mark， 4=Space)
	U32 nDataBits;				// 数据位数(5,6,7,8位)
	U32 nStopBits;				// 停止位数(0=1位， 1=1.5位， 2=2位)
	U32 nFlowControl;			// 流控(0=FlowNone, 1=FlowXonXoff, 2=FlowRtsCts, 3=FlowDtrDsr)
	U32 nPortMode;				// 端口模式(0=RS485, 1=RS232, 2=RS422)
	U32 nActBaudRate;			// 设备实际波特率(actual baud rate),单位：bps, 只读参数，只能在COM_SetWorkParam()成功返回后能得到，或者通过COM_GetWorkParam()取得
	U32 nReserved0[15];			// 保留

	U32 bRecvTermResistorEn;	// 当前接收通道是否使用终端电阻(120Ω), =0:禁用终端电阻， =1:使用终端电阻(仅PXIe/PCI/PXI/CPCI/PCIe622x(0,1,2)有效)
	U32	nRecvRefreshBytes;			// 当前接收通道数据刷新时机字节数(只读)
	U64	nRecvRefreshTimeoutTicks;	// 当前接收通道数据刷新超时的时钟滴答计数,取值范围32位宽度[1, 4294967295](只读)
	F64 fRecvRefreshTimeoutTime;	// 当前接收通道数据刷新超时时间,单位:秒,它由nRecvTimeoutIntTicks和60MHz时钟决定,范围[0.00000001666, 71.55]秒(只读)
	U32 nReserved1[16];			// 保留

	U32 bSendTermResistorEn;	// 当前发送通道是否使用终端电阻(120Ω), =0:禁用终端电阻， =1:使用终端电阻(仅PXIe/PCI/PXI/CPCI/PCIe622x(0,1,2)有效)
	U32	nSendRefreshBytes;			// 当前发送通道数据刷新时机字节数(只读)(暂未使用)
	U64	nSendRefreshTimeoutTicks;	// 当前发送通道数据刷新超时的时钟滴答计数,取值范围32位宽度[1, 4294967295](只读)(暂未使用)
	F64 fSendRefreshTimeoutTime;	// 当前发送通道数据刷新超时时间,单位:秒,它由nRecvTimeoutIntTicks和60MHz时钟决定,范围[0.00000001666, 71.55]秒(只读)(暂未使用)

	U32 nReserved2[32];			// 保留
} ARTCOMX1V_COM_WORK_PARAM, *PARTCOMX1V_COM_WORK_PARAM;

// 串口校验位参数nParity的选择项
typedef enum _PARITY_SEL
{
	None,	// 0=无校验(None)
	Odd,	// 1=奇数校验(Odd)
	Even,	// 2=偶数校验(Even)
	Mark,	// 3=Mark
	Space	// 4=Space
} PARITY_SEL;

// 串口数据位数参数nDataBits的选择项
typedef enum _DATA_BITS_SEL
{
	Data5Bits = 5,	// 5=5Bits
	Data6Bits,		// 6=6Bits
	Data7Bits,		// 7=7Bits
	Data8Bits		// 8=8Bits
} DATA_BITS_SEL;

// 串口停止位数参数nStopBits的选择项
typedef enum _STOP_BITS_SEL
{
	Stop1Bits,		// 0=1Bits
	Stop1_5Bits,	// 1=1.5Bits
	Stop2Bits,		// 2=2Bits
} STOP_BITS_SEL;

// 串口流控参数nFlowControl的选择项
typedef enum _FLOW_CONTROL_SEL
{
	FlowNone,		// 0=FlowNone
	FlowXonXoff,	// 1=FlowXonXoff
	FlowRtsCts,		// 2=FlowRtsCts
	FlowDtrDsr		// 3=FlowDtrDsr
} FLOW_CONTROL_SEL;

// 串口端口模式参数nPortMode的选择项
typedef enum _PORT_MODE_SEL
{
	RS485,	// 0=RS485
	RS232,	// 1=RS232
	RS422	// 2=RS422
} PORT_MODE_SEL;

// ARTCOMX1V工作状态(=752Bytes)
typedef struct _ARTCOMX1V_COM_WORK_STATUS
{
	U64	nGetWorkStatusCnt;				// 取得WorkStatus()的总次数
	U64	nPciMainIntCnt;					// PCI总中断次数(属于本设备的)
	U64 nInvalidIntCount;				// 无效中断次数(即进入了总中断，但无任何通道中断时的次数)
	U64	nOtherIntCount;					// 其他中断次数，即不属于本设备的中断计数
	U64	nReserved0[16];					// 保留

	U64 nRecvIntWhenCnt;				// 当前接收通道中断时机引起的中断次数
	U64 nRecvIntTimeoutCnt;				// 当前接收通道超时引起的中断次数
	U64 nRecvDpcCount;					// 当前接收通道DPC响应次数
	U64	nRecvIntTimeoutTicks;			// 当前接收通道的超时中断的时钟实时计数(如果提前赋值ARTCOMX1V_COM_WORK_STATUS,则会获取实时数据，并同时更新)
	F64 fRecvIntTimeoutTime;			// 当前接收通道超时中断的时间长度值,单位:秒,它由nRecvTimeoutIntTicks和60MHz时钟决定,范围[0.00000001666, 71.55]秒
	U32 nRecvIntFlag;					// 当前接收通道在中断时的中断标志, 0=未产生中断, 1=已产生中断
	U32 nRecvFifoOverflowFlag;			// 当前接收通道的FIFO满标志
	U32 nRecvFifoOverflowCnt;			// 当前接收通道的FIFO溢出次数
	U32	nRecvFifoCanReadBytes;			// 当前接收通道的可读字节数(来自FIFO的实时状态)
	U32	nRecvFifoCanReadBytesMin;		// 当前接收通道可读FIFO的最小字节数
	U32	nRecvFifoCanReadBytesMax;		// 当前接收通道可读FIFO的最大字节数
	U64 nRecvFifoCanReadBytesZeroCnt;	// 当前接收通道FIFO的nCanReadBytes=0的次数
	U64	nRecvFifoTotalBytes;			// 当前接收通道从RXD FIFO中读取到并写入驱动缓冲pRecvBuf的总字节数
	U32 nRecvBufOverflowCnt;			// 当前接收通道的Buffer溢出次数
	I32 nRecvBufCanReadBytes;			// 当前接收通道缓冲的可读字节数
	U32	nRecvBufCanReadBytesMin;		// 当前接收通道缓冲的最小可读字节数
	U32	nRecvBufCanReadBytesMax;		// 当前接收通道缓冲的最大可读字节数
	U64 nRecvBufCanReadBytesZeroCnt;	// 当前接收通道缓冲的可读字节数=0的次数
	U64	nRecvBufTotalBytes;				// 当前接收通道从驱动缓冲区pRecvBuf中读取并写入用户缓冲中的总字节数
	U64	nReserved2[16];					// 保留

	U64 nSendIntWhenCnt;				// 当前发送通道中断时机引起的中断次数
	U64 nSendIntTimeoutCnt;				// 当前发送通道超时引起的中断次数(暂未使用)
	U64 nSendDpcCount;					// 当前发送通道的DPC响应次数
	U64	nSendIntTimeoutTicks;			// 当前发送通道的超时中断的时钟实时计数(如果提前赋值ARTCOMX1V_COM_WORK_STATUS,则会获取实时数据，并同时更新)
	F64 fSendIntTimeoutTime;			// 当前发送通道超时中断的时间长度值,单位:秒,它由nRecvTimeoutIntTicks和60MHz时钟决定,范围[0.00000001666, 71.55]秒
	U32 nSendIntFlag;					// 当前发送通道在中断时的中断标志, 0=未产生中断, 1=已产生中断
	U32 nSendFifoUnderflowFlag;			// 当前发送通道的FIFO满标志
	U32 nSendFifoUnderflowCnt;			// 当前发送通道的FIFO下溢次数
	U32	nSendFifoCanWriteBytes;			// 当前发送通道的可读字节数(来自FIFO的实时状态)
	U32	nSendFifoCanWriteBytesMin;		// 当前发送通道可读FIFO的最大字节数
	U32	nSendFifoCanWriteBytesMax;		// 当前发送通道可读FIFO的最大字节数
	U64 nSendFifoCanWriteBytesZeroCnt;	// 当前发送通道FIFO的nCanReadBytes=0的次数
	U64	nSendFifoTotalBytes;			// 当前发送通道从RXD FIFO中读取到并写入驱动缓冲pRecvBuf的总字节数
	U32 nSendBufUnderflowCnt;			// 当前发送通道缓冲的可读字节数
	I32 nSendBufCanWriteBytes;			// 当前发送通道缓冲的可读字节数
	U32	nSendBufCanWriteBytesMin;		// 当前发送通道缓冲的最小可读字节数
	U32	nSendBufCanWriteBytesMax;		// 当前发送通道缓冲的最大可读字节数
	U64 nSendBufCanWriteBytesZeroCnt;	// 当前发送通道缓冲的可写字节数=0的次数(即SendBuf被写满时)
	U64	nSendBufTotalBytes;				// 当前发送通道从驱动缓冲区pRecvBuf中读取并写入用户缓冲中的总字节数

	U64	nReserved4[32];					// 保留
} ARTCOMX1V_COM_WORK_STATUS, *PARTCOMX1V_COM_WORK_STATUS;

#define UPDATE_FROM_DEVICE 0xFFFFFFFFFFFFFFFF // 要求从设备(寄存器)更新

//#################### 性能信息描述 #####################
typedef struct _ARTCOMX1V_PERFORMANCE_INFO
{
	F64 fReadRate;			// 每秒从普通寄存器中可读取数据的MBytes, 这个跟主板, CPU, 系统, 总线类型有关
	F64 fWriteRate;			// 每秒往普通寄存器中可写入数据的MBytes, 这个跟主板, CPU, 系统, 总线类型有关
	F64 fReadWriteRate;		// 每秒往普通寄存器中可交替读写数据的MBytes, 这个跟主板, CPU, 系统, 总线类型有关
	F64 fRing3ToRing0Time;	// 每次从Ring3切换到Ring0的时间(单位:us)
	F64 fReadFifoRate;		// 每秒从FIFO数据寄存器中可读取数据的MBytes, 这个跟FPGA处理逻辑有关
	F64 fWriteFifoRate;		// 每秒从FIFO数据寄存器中可写入数据的MBytes, 这个跟FPGA处理逻辑有关
	U64 nReserved0[14];     // 保留便于扩展
} ARTCOM1V_PERFORMANCE_INFO, *PARTCOMX1V_PERFORMANCE_INFO;

// ################################ 设备驱动接口申明 ################################
#ifndef ARTCOMX1V_PORTS_DRIVER
#define DEVLIB __declspec(dllimport)
#else
#define DEVLIB __declspec(dllexport)
#endif

#ifdef __cplusplus
extern "C" {
#endif
	// ************************* 基于ARTCOMX1VCom.sys的支持API ************************* 
	HANDLE DEVLIB WINAPI ARTCOMX1V_COM_CreateDevice(				// 由指定的产品序列号和端口号来创建设备对象，用于后面的设备访问。若成功返回hDevice, 失败返回INVALID_HANDLE_VALUE(-1),它创建的设备句柄同Win32 API函数CreateFile()一样
											U64 nProductSerialNum,	// [in] 产品序列号，在串口卡的背面有产品序列号标签，也可以在设备管理器中看到，如"ART ARTCOMX1V-2407290401 Port00 (COM3)"中的"2407290401"就是序列号(十进制)
											U32 nPortNum);			// [in] 端口号，即通道号，Port0, Port1, Port2..., 取值范围为设备的最大通道数nPortCount-1, 即[0,nPortCount-1]

	HANDLE DEVLIB WINAPI ARTCOMX1V_COM_CreateDeviceEx(			// 由nParamType指定的参数类型，以COM号(nComNum) / 端口名称(窄字符szPortName) / 端口名称(宽字符wzPortName) 来创建设备对象，用于后面的设备访问。若成功返回hDevice, 失败返回INVALID_HANDLE_VALUE(-1),它创建的设备句柄同Win32 API函数CreateFile()一样
											U32 nParamType,		// [in] 参数类型, 0=参数nComNum有效; 1=szPortName有效，2=wzPortName有效
											U32 nComNum,		// [in] COM号,如果端口名称为"COM3",则该参数值为3, 端口名称为"COM12",则该参数值为12, 当nParamType=0时此参数必须赋值，否则可以赋任意值
											char* szPortName,	// [in] 端口名称,如"COM3", "COM4", 当nParamType=1时此参数必须赋值，否则可以赋成NULL
											WCHAR* wzPortName);	// [in] 端口名称,如L"COM3", L"COM4", 当nParamType=2时此参数必须赋值，否则可以赋成NULL

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_ReleaseDevice(HANDLE hDevice); // [in] 释放由COM_CreateDevice()/COM_CreateDeviceEx()创建的设备对象hDevice

	U32 DEVLIB WINAPI ARTCOMX1V_COM_ReadyComInfo(void); // 准备COM信息，便于FindCom()查找指定产品序列号(nProductSerialNum)和端口号(nPortNum)对应的串口号，端口名称

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_FindCom(					// 从ReadyComInfo()准备的COM信息中查找指定产品序列号(nProductSerialNum)和端口号(nPortNum)对应的串口号及端口名称
									U64 nProductSerialNum,		// [in] 产品序列号，在串口卡的背面有产品序列号标签，也可以在设备管理器中看到，如"ART ARTCOMX1V-2407290401 Port00 (COM3)"中的"2407290401"就是序列号(十进制)
									U32 nPortNum,				// [in] 端口号，即通道号，Port0, Port1, Port2..., 取值范围为设备的最大通道数nPortCount-1, 即[0,nPortCount-1]
									U32* pComNum,				// [out] 取得的COM号，如果端口名称为"COM3",则该参数值为3, 端口名称为"COM12",则该参数值为12, 如果不需要该信息，可以赋NULL
									char szPortName[16],		// [out] 取得的端口名称(窄字符)，如"COM3", "COM12"... 如果不需要该信息，可以赋NULL
									WCHAR wzPortName[16]);		// [out] 取得的端口名称(宽字符)，如L"COM3", L"COM12"... 如果不需要该信息，可以赋NULL

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetVersionInfo(								// 取得各种版本信息,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_VERSION_INFO pVersionInfo); // [out] 取得的各种版本信息(详见上面的COM_VERSION_INFO结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetDeviceInfo(									// 取得设备的各种信息,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_DEVICE_INFO pDeviceInfo);// [out] 取得设备信息(详见上面的COM_DEVICE_INFO结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetPortInfo(									// 取得端口信息,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_PORT_INFO pPortInfo);	// [out] 取得端口信息(详见上面的COM_PORT_INFO结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetWorkParam(									// 取得端口的工作参数,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_WORK_PARAM pWorkParam);	// [out] 取得端口的工作参数(详见上面的COM_WORK_PARAM结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_SetWorkParam(									// 设置端口的工作参数,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_WORK_PARAM pWorkParam);	// [out] 设置端口的工作参数(详见上面的COM_WORK_PARAM结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetWorkStatus(									// 取得端口的工作状态,成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											PARTCOMX1V_COM_WORK_STATUS pWorkStatus);// [out] 取得端口工作状态(详见上面的COM_WORK_STATUS结构体描述)

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_SetProductSerialNum(							// 设置产品序列号(用户无权操作),成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											U64 nProductSerialNum);					// [in] 指定的产品序列号

	BOOL DEVLIB WINAPI ARTCOMX1V_COM_GetProductSerialNum(							// 取得产品序列号(用户无权操作),成功返回TRUE(1),失败返回FALSE(0)
											HANDLE hDevice,							// [in] COM设备对象句柄,由COM_CreateDevice()创建
											U64* pProductSerialNum);				// [out] 取得的产品序列号


	BOOL DEVLIB WINAPI ARTCOMX1V_COM_FindProductSerialNum(							// 查找系统中所有ARTCOMX1V设备的产品序列号
											U64 ProductSerialNumList[],				// [out] 找到的产品序列号列表,如果返回的实际数量ActDeviceCnt=1,则表示只有ProductSerialNumList[0]中的序列号有效;
																					// 若ActDeviceCnt=2,则表示只有ProductSerialNumList[0],ProductSerialNumList[1]中的序列号有效,依此类推
											U32 nMaxDeviceCnt,						// [in] 允许查找的设备数量[1,32]
											U32* pActDeviceCnt);					// [out] 取得实际找到的设备数量,其值小于或等于nMaxDeviceCnt
	
	// ************************* 基于ARTCOMX1VBus.sys的支持API ************************* 
	HANDLE DEVLIB WINAPI ARTCOMX1V_BUS_CreateDevice(U32 nLogicIdx);	// 调试函数，用户不必关心
	BOOL DEVLIB WINAPI ARTCOMX1V_BUS_ReleaseDevice(HANDLE hDevice);	// 调试函数，用户不必关心
	BOOL DEVLIB WINAPI ARTCOMX1V_BUS_GetIOPerformance(							// 取得IO访问的性能信息
													HANDLE hDevice,				// [in] BUS设备对象句柄,由BUS_CreateDevice()创建
													PARTCOMX1V_PERFORMANCE_INFO pPerformanceInfo);// [out] 性能信息

	BOOL DEVLIB WINAPI ARTCOMX1V_BUS_ReadDebugReg(HANDLE hDevice);	// [in] 调试函数，用户不必关心

	// #################################### AUX辅助(Auxiliary)函数 ############################################
	U64 DEVLIB WINAPI ARTCOMX1V_AUX_GetDllVersion(void); // 取得本动态库的版本号(若等于20240522101532,表示2024年5月22日 10点15分32秒)
	BOOL DEVLIB WINAPI ARTCOMX1V_AUX_SetPassword(									// 设置权限密码(用户无权操作),,成功返回TRUE(1),失败返回FALSE(0)
											U64 nPassword);							// [in] 权限密码

#ifdef __cplusplus
}
#endif

#ifndef _CVIDEF_H
	// 自动包含驱动函数导入库
	#ifndef _ARTCOMX1V_PORTS_DRIVER_
		#ifndef LOAD_ARTCOMX1V_PORTS_LIB // 如果没有加载LIB库
			#define LOAD_ARTCOMX1V_PORTS_LIB
			#pragma comment(lib, "ARTCOMX1VPorts.lib")
			#pragma message("======== Welcome to use our art company's products!")
			#pragma message("======== Automatically linking with ARTCOMX1VPorts.dll...")
			#pragma message("======== Successfully linked with ARTCOMX1VPorts.dll")
		#endif // LOAD_ARTCOMX1V_PORTS_LIB
	#endif // _ARTCOMX1V_PORTS_DRIVER_
#endif // _CVIDEF_H

#endif // _ARTCOMX1V_PORTS_DEVICE_

