#ifndef _ARTCOMX1V_IO_DEVICE_
#define _ARTCOMX1V_IO_DEVICE_

#include "windows.h"

#ifndef HUMANIZED_DATA_TYPE
#define HUMANIZED_DATA_TYPE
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
#endif // HUMANIZED_DATA_TYPE

// 存取寄存器队列
typedef struct _ACCESS_IO_QUEUE
{
	U64 nRegister;		// 寄存器地址(MMIO内存映射IO模式下为寄存器的内存虚拟地址，PMIO端口映射IO模式下为端口的物理地址)，它的基地址由GetBaseAddr()取得
	U64 nData;			// 存取寄存器的数据，包括64位，32位，16位，8位数据，当前主要支持32位数据存取
} ACCESS_IO_QUEUE, *PACCESS_IO_QUEUE;

// ################################ 设备驱动接口申明 ################################
#ifndef _ARTCOMX1V_IO_DRIVER_
#define IOLIB __declspec(dllimport)
#else
#define IOLIB __declspec(dllexport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

	BOOL IOLIB WINAPI ARTCOMX1V_COM_GetBaseAddr(				// 取得设备基地址(物理地址和虚拟地址),成功返回TRUE(1),失败返回FALSE(0)
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U32 nBarIdx,		// BAR编号[0,5]
										U64* pPhysBase,		// 取得的物理基地址，如不需要此信息，可以赋NULL
										U64* pVirtualBase,	// 取得的虚拟基地址，如不需要此信息，可以赋NULL
										U32* pLength,		// BAR空间大小(字节)
										PBOOL pPortMapped);	// 该BAR空间是否为端口映射，=TRUE(1)表示端口映射， =FALSE(0)表示内存映射

	/////////////////////////////////////// 内存映射IO寄存器访问(MMIO=Memory Mapped I/O) ///////////////////////////////////////
	U32 IOLIB WINAPI ARTCOMX1V_COM_MMIO_ReadULong(				// 对指定寄存器读取一个32位整型数据,返回读取到的一个32位数据(等同于DDK中READ_REGISER_ULONG())
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister);		// 寄存器地址,由COM_GetBaseAddr()获得的设备虚拟地址VirtualBase+寄存器编移地址(且IOSpace=0)，必须准确赋值，否则易蓝屏

	U32 IOLIB WINAPI ARTCOMX1V_COM_MMIO_ReadBufferULong(		// 以缓冲批量方式对指定寄存器写入若干32位整型数据,并返回已读取的32位数据个数。注意MMIO模式下，每次读取一个32位整型数据后，nRegister会自动加+4字节
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备虚拟地址VirtualBase+寄存器编移地址(且IOSpace=0)，必须准确赋值，否则易蓝屏
										U32* pDataBuf,		// 数据缓冲,存放读取到的寄存器32位整型数据
										U32 nCount);		// 读取指定寄存器的32位整型数据的个数

	U32 IOLIB WINAPI ARTCOMX1V_COM_MMIO_ReadQueueULong(		// 以队列方式对多个不同的寄存器读取不同的32位整型数据,并返回已读取的32位数据个数。
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 读取寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量

	BOOL IOLIB WINAPI ARTCOMX1V_COM_MMIO_WriteULong(			// 对指定寄存器写入32位整型数据,成功返回TRUE(1),失败返回FALSE(0)
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备虚拟地址VirtualBase+寄存器编移地址(且IOSpace=0)，必须准确赋值，否则易蓝屏
										U32 nValue);		// 写到指定寄存器的32位整型数值

	ULONG IOLIB WINAPI ARTCOMX1V_COM_MMIO_WriteBufferULong(	
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备虚拟地址VirtualBase+寄存器编移地址(且IOSpace=0)，必须准确赋值，否则易蓝屏
										U32* pDataBuf,		// 数据缓冲,存放要写入寄存器的32位整型数据
										U32 nCount);		// 写入指定寄存器的32位整型数据的个数

	// METHOD_OUT_DIRECT
	ULONG IOLIB WINAPI ARTCOMX1V_COM_MMIO_WriteQueueULong(		// 以队列方式对多个不同的寄存器写入不同的32位整型数据，并返回已写入的32位数据个数。
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 写入寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量

	// METHOD_BUFFERED
	ULONG IOLIB WINAPI ARTCOMX1V_COM_MMIO_WriteQueueULongEx(	// 以队列方式对多个不同的寄存器写入不同的32位整型数据，并返回已写入的32位数据个数。
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 写入寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量
	
	/////////////////////////////////////// 端口映射IO寄存器访问(PMIO=Port Mapped I/O) ///////////////////////////////////////
	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_ReadULong(				// 对指定寄存器读取一个32位整型数据,返回读取到的一个32位数据(等同于DDK中READ_PORT_ULONG())
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister);		// 寄存器地址,由COM_GetBaseAddr()获得的设备物理地址PhysBase+寄存器编移地址(且IOSpace=1)，必须准确赋值，不能出现空地址或非法地址，否则易蓝屏

	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_ReadBufferULong(		// 对指定寄存器以缓冲方式批量读取若干个32位整型数据,返回读取到的32位整型数据个数(等同于DDK中READ_PORT_BUFFER_ULONG())
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备物理地址PhysBase+寄存器编移地址(且IOSpace=1)，必须准确赋值，不能出现空地址或非法地址，否则易蓝屏
										U32* pDataBuf,		// 数据缓冲,存放读取到的寄存器32位整型数据
										U32 nCount);		// 写入寄存器的32位整型数据的个数

	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_ReadQueueULong(		// 对多个不同的寄存器以队列方式读取不同的32位整型数据,返回读取到的32位整型数据个数(等同于DDK中READ_PORT_ULONG()快速多次调用)
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 读取寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量

	BOOL IOLIB WINAPI ARTCOMX1V_COM_PMIO_WriteULong(			// 对指定寄存器写入32位整型数据，并返回已写入的32位数据个数。
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备虚拟地址VirtualBase+寄存器编移地址，必须准确赋值，不能出现空地址或非法地址，否则易蓝屏
										U32 nValue);		// 写到指定寄存器的32位整型数值

	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_WriteBufferULong(		// 对指定寄存器以缓冲方式批量写入若干个32位整型数据,返回读取到的32位整型数据个数(等同于DDK中WRITE_PORT_BUFFER_ULONG())
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										U64 nRegister,		// 寄存器地址,由COM_GetBaseAddr()获得的设备物理地址PhysBase+寄存器编移地址(且IOSpace=1)，必须准确赋值，不能出现空地址或非法地址，否则易蓝屏
										U32* pDataBuf,		// 数据缓冲,存放读取到的寄存器32位整型数据	
										U32 nCount);		// 写入寄存器的32位整型数据的个数
	// METHOD_OUT_DIRECT
	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_WriteQueueULong(		// 对多个不同的寄存器以队列方式写入不同的32位整型数据,返回读取到的32位整型数据个数(等同于DDK中WRITE_PORT_ULONG()快速多次调用)
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 读取寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量

	// METHOD_BUFFERED
	U32 IOLIB WINAPI ARTCOMX1V_COM_PMIO_WriteQueueULongEx(		// 对多个不同的寄存器以队列方式写入不同的32位整型数据,返回读取到的32位整型数据个数(等同于DDK中WRITE_PORT_ULONG()快速多次调用)
										HANDLE hDevice,		// COM设备对象句柄,由COM_CreateDevice()创建
										PACCESS_IO_QUEUE pAccessIoQueue, // 存取IO队列,详见ACCESS_IO_QUEUE定义，切记每个队列单元中的nRegister必须准确赋值，不能出现空地址或非法地址，否则易蓝屏。
										U32 nCount);		// 读取寄存器的队列个数，即结构体ACCESS_IO_QUEUE的数组单元数量

#ifdef __cplusplus
}
#endif

#ifndef _CVIDEF_H
	// 自动包含驱动函数导入库
	#ifndef _ARTCOMX1V_IO_DRIVER_
		#ifndef LOAD_ARTCOMX1V_IO_LIB // 如果没有加载LIB库
			#define LOAD_ARTCOMX1V_IO_LIB
			#pragma comment(lib, "ARTCOMX1VPorts.lib")
			#pragma message("======== Welcome to use our art company's products!")
			#pragma message("======== Automatically linking with ARTCOMX1VPorts.dll...")
			#pragma message("======== Successfully linked with ARTCOMX1VPorts.dll")
		#endif // LOAD_ARTCOMX1V_IO_LIB
	#endif // _ARTCOMX1V_IO_DRIVER_
#endif // _CVIDEF_H

#endif // _ARTCOMX1V_IO_DEVICE_