/**************************************************************************************************
                                   版本所有(C), 2012-2013, 西安XXXXX公司
***************************************************************************************************
 文 件 名：DMCSCSL.h
 版 本 号: 1.00初版
 作    者: ZHW
 生成日期：2021－03－03
 最近修改:
 功能描述: DMCSCSL库声明，负责提供DMC服务通信支持.
 函数列表:
 修改历史:
     1.日    期 : 20221-03-03
       作    者 : ZHW
       修改内容 : 创建文件

**************************************************************************************************/
#ifndef ___ART_DMC_SCSL_H___
#define ___ART_DMC_SCSL_H___

#ifdef __cplusplus
extern "C" {
#endif

#define ART_API                 __stdcall
#define ART_API_C               __cdecl
#define ART_CALLBACK            __cdecl


#ifndef __ART_INT_8_TYPE_DEFINED__
#define __ART_INT_8_TYPE_DEFINED__
    typedef char                int8;
#endif

#ifndef __ART_INT_16_TYPE_DEFINED__
#define __ART_INT_16_TYPE_DEFINED__
    typedef short               int16;
#endif

#ifndef __ART_INT_32_TYPE_DEFINED__
#define __ART_INT_32_TYPE_DEFINED__
    typedef long                int32;
#endif

#ifndef __ART_INT_64_TYPE_DEFINED__
#define __ART_INT_64_TYPE_DEFINED__
    typedef __int64             int64;
#endif

#ifndef __ART_FLOAT_32_TYPE_DEFINED__
#define __ART_FLOAT_32_TYPE_DEFINED__
    typedef float               float32;
#endif

#ifndef __ART_FLOAT_64_TYPE_DEFINED__
#define __ART_FLOAT_64_TYPE_DEFINED__
    typedef double              float64;
#endif

#ifndef __ART_UNSIGNED_INT_8_TYPE_DEFINED__
#define __ART_UNSIGNED_INT_8_TYPE_DEFINED__
    typedef unsigned char       uInt8;
#endif

#ifndef __ART_UNSIGNED_INT_16_TYPE_DEFINED__
#define __ART_UNSIGNED_INT_16_TYPE_DEFINED__
    typedef unsigned short      uInt16;
#endif

#ifndef __ART_UNSIGNED_INT_32_TYPE_DEFINED__
#define __ART_UNSIGNED_INT_32_TYPE_DEFINED__
    typedef unsigned long       uInt32;
#endif

#ifndef __ART_UNSIGNED_INT_64_TYPE_DEFINED__
#define __ART_UNSIGNED_INT_64_TYPE_DEFINED__
    typedef unsigned __int64    uInt64;
#endif

#ifndef __ART_BOOL_32_TYPE_DEFINED__
#define __ART_BOOL_32_TYPE_DEFINED__
    typedef unsigned long       bool32;
#endif

    ///<
#ifndef TRUE
#define TRUE           (1L)
#endif
#ifndef FALSE
#define FALSE          (0L)
#endif

    ///<
#ifndef NULL
#define NULL           (0L)
#endif

typedef void*           TaskHandle;

// 设备状态定义
#define DN_ROOT_ENUMERATED              (0x00000001) // Was enumerated by ROOT
#define DN_DRIVER_LOADED                (0x00000002) // Has Register_Device_Driver
#define DN_ENUM_LOADED                  (0x00000004) // Has Register_Enumerator
#define DN_STARTED                      (0x00000008) // Is currently configured
#define DN_MANUAL                       (0x00000010) // Manually installed
#define DN_NEED_TO_ENUM                 (0x00000020) // May need reenumeration
#define DN_NOT_FIRST_TIME               (0x00000040) // Has received a config
#define DN_HARDWARE_ENUM                (0x00000080) // Enum generates hardware ID
#define DN_LIAR                         (0x00000100) // Lied about can reconfig once
#define DN_HAS_MARK                     (0x00000200) // Not CM_Create_DevInst lately
#define DN_HAS_PROBLEM                  (0x00000400) // Need device installer
#define DN_FILTERED                     (0x00000800) // Is filtered
#define DN_MOVED                        (0x00001000) // Has been moved
#define DN_DISABLEABLE                  (0x00002000) // Can be disabled
#define DN_REMOVABLE                    (0x00004000) // Can be removed
#define DN_PRIVATE_PROBLEM              (0x00008000) // Has a private problem
#define DN_MF_PARENT                    (0x00010000) // Multi function parent
#define DN_MF_CHILD                     (0x00020000) // Multi function child
#define DN_WILL_BE_REMOVED              (0x00040000) // DevInst is being removed

#define DEVICE_ID_MAX                   128
#define TASK_NAMELEN_MAX                64
#define DEV_NAMELEN_MAX                 64
#define DEV_TYPELEN_MAX                 16
#define DEV_CATLEN_MAX                  16
#define ALIAS_MAX                       64

// 获取当前设备列表,DevClass可由以下一个或多个值组成：
#define DEV_CLASS_DAQ       (1 << 0)
#define DEV_CLASS_SCOPE     (1 << 1)
#define DEV_CLASS_SWITCH    (1 << 2)
#define DEV_CLASS_DMM       (1 << 3)
#define DEV_CLASS_ALL       (0xFFFFFFFF)

// 获取当前设备列表,DevBus可由以下一个或多个值组成：
#define BUS_TYPE_USB        (1 << 0)
#define BUS_TYPE_PCI        (1 << 1)
#define BUS_TYPE_TCPIP      (1 << 2)

#define DEV_NODE_MAX        1024 // 最多支持添加256个设备

#pragma pack(push) //保存对齐状态
#pragma pack(4)//设定为4字节对齐

typedef struct _DMCSCSL_DEV_NODE 
{
    char    DeviceName[DEV_NAMELEN_MAX];        // DMC设备管理器分配的设备名
    char    DeviceType[DEV_TYPELEN_MAX];        // 设备类型
    char    DeviceInstanceId[DEVICE_ID_MAX];    // 设备实例ID，由windows对当前连接到系统的设备分配的一个唯一标识，为空字符串表示当前设备未连接
    char    DeviceCategory[DEV_CATLEN_MAX];     // 设备实例ID，由windows对当前连接到系统的设备分配的一个唯一标识，为空字符串表示当前设备未连接
    uInt32  DeviceClass;                        // 设备类别
    uInt32  BusType;                            // 总线类型：PCI：包含PXI/PXIe/PCI/PCIe/CPCI/CPCIe等走PCI协议的总线, USB：USB总线 TCPIP：TCP/IP
    uInt32  SerialNumber;                       // 设备的序列号，每个设备出厂应该具备唯一串行ID
    uInt32  slotInfo;                           // 设备位置信息，PCI: ((SlotNumber & 0xFF) << 24) + ((BusNumber & 0xFF) << 16) + ((dev & 0xFF) << 8) + (func & 0xFF);
                                                //               USB: SPDRP_ADDRESS信息
                                                //               TCPIP：IP地址
    uInt32  DevNodeStatus;                      // 设备节点状态，由windows设备管理器维护，见上述设备状态定义
}DMCSCSL_DEV_NODE;

#pragma pack(pop)//恢复对齐状态

int32 ART_API DMCSCSL_ServiceEnable(bool32 bEnable);

// 获取当前socket客户端的端口号
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
int32 ART_API DMCSCSL_GetClientPort(int32* port);

// 扫描硬件信息，更新设备树
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
int32 ART_API DMCSCSL_UpdateDeviceTree();

// 检测与服务通信是否正常
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
int32 ART_API DMCSCSL_CheckAlive();

// 重新分配硬件资源使用标志所使用的共享内存
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
int32 ART_API DMCSCSL_ReAllocateMHWRCSM();

// 获取设备类型，序列号，设备状态，设备位置信息
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_DeviceNotExist
//         DMCSCSL_ERR_InvalidDeviceName
int32 ART_API DMCSCSL_GetDeviceInfo(const char deviceName[], char* DevType, uInt32* SerialNumber, uInt32 *DevStatus, uInt32* slotInfo);

// 通过给定名字创建任务，如果为空，则默认分配一个名字。如果传入的viName不为空，则说明该任务是由VI创建的，会返回vi是否已存在
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_DuplicateTask                
int32 ART_API DMCSCSL_CreateTaskByName(const char* taskNameIn, char* taskNameOut, const char* viName, int* IsViLinked);

// 通过任务名清理任务，并清理任务相关的资源占有，用于进程非正常退出时的资源清理工作
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_InvalidTaskName
int32 ART_API DMCSCSL_ClearTaskByName(const char* taskName);

// 向任务添加设备
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_InvalidTaskName
//         DMCSCSL_ERR_InvalidDeviceName
int32 ART_API DMCSCSL_AddDeviceToTask(const char* taskName, const char deviceName[]);

// 复位设备，并将设备相关任务都清理
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_InvalidDeviceName
int32 ART_API DMCSCSL_ResetDevice(const char deviceName[]);

// 如果bufferSize为0，则只返回DevCount，然后根据设备数量分配内存，再次调用该函数来获取设备列表
// 设备列表结构,见DMCSCSL_DEV_NODE
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_FileNotFound
//         DMCSCSL_ERR_ReadBufferTooSmall
int32 ART_API DMCSCSL_GetDeviceList(uInt32 DevClass, void* buffer, int32 bufferSize, int32* DevCount);

// 添加设备到设备列表
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_FileCannotAccess
//         DMCSCSL_ERR_InvalidDeviceName
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_DeviceAlreadyExist
//         DMCSCSL_ERR_PALDeviceNotSupported
//         DMCSCSL_ERR_SerivesResponseError
int32 ART_API DMCSCSL_AddDevice(char deviceName[], const char BusType[], const char Category[], const char DevType[], uInt32 SerialNumber, const char DeviceInstanceId[], uInt32 DevStatus, uInt32 slotInfo);

// 从设备列表移除设备
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_FileCannotAccess
//         DMCSCSL_ERR_DeviceNotExist
//         DMCSCSL_ERR_FileNotFound
//         DMCSCSL_ERR_InvalidDeviceName
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SerivesResponseError
int32 ART_API DMCSCSL_RemoveDevice(const char deviceName[]);

// 重命名设备
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_FileCannotAccess
//         DMCSCSL_ERR_DeviceNotExist
//         DMCSCSL_ERR_FileNotFound
//         DMCSCSL_ERR_InvalidDeviceName
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_DeviceAlreadyExist
int32 ART_API DMCSCSL_RenameDevice(const char deviceName[], const char newName[]);

// 重置设备列表
// 返回值：DMCSCSL_SUCCESS
//         DMCSCSL_ERR_SerivesCanNotConnect
//         DMCSCSL_ERR_PALMemoryConfigurationFault
//         DMCSCSL_ERR_SendSerivesData
//         DMCSCSL_ERR_RecieveSerivesData
//         DMCSCSL_ERR_SerivesResponseError
//         DMCSCSL_ERR_FileNotFound
//         DMCSCSL_ERR_FileCannotAccess
int32 ART_API DMCSCSL_ResetDeviceList();


// Error Code
#define DMCSCSL_SUCCESS                                                             0
#define DMCSCSL_ERR_PALMemoryConfigurationFault                                     (-50350)    // 分配内存失败
#define DMCSCSL_ERR_PALDeviceNotSupported                                           (-50302)    // 设备不支持
#define DMCSCSL_ERR_PALDeviceUnknown                                                (-50301)    // 未知设备
#define DMCSCSL_ERR_SerivesCanNotConnect                                            (-229779)   // 无法连接到服务
#define DMCSCSL_ERR_SendSerivesData                                                 (-229778)   // 发送数据失败
#define DMCSCSL_ERR_RecieveSerivesData                                              (-229776)   // 接收数据失败
#define DMCSCSL_ERR_SerivesResponseError                                            (-229775)   // 服务应答错误，操作未正常完成
#define DMCSCSL_ERR_DuplicateTask                                                   (-200089)   // 重复的任务名
#define DMCSCSL_ERR_DeviceNotExist                                                  (-200220)   // 设备不存在
#define DMCSCSL_ERR_FileNotFound                                                    (-26103)    // 文件找不到
#define DMCSCSL_ERR_FileCannotAccess                                                (-26104)    // 文件无法访问
#define DMCSCSL_ERR_DeviceAlreadyExist                                              (-26105)    // 设备已存在
#define DMCSCSL_ERR_ReadBufferTooSmall                                              (-200229)   // 读取缓存区太小
#define DMCSCSL_ERR_NULLPtr                                                         (-200604)   // 参数为空
#define DMCSCSL_ERR_InvalidTaskName                                                 (-201340)   // 无效的任务名
#define DMCSCSL_ERR_InvalidDeviceName                                               (-201339)   // 无效的设备名
#define DMCSCSL_ERR_InvalidBusType                                                  (-201338)   // 无效的总线类型
#define DMCSCSL_ERR_InvalidCategory                                                 (-201337)   // 无效的Category
#define DMCSCSL_ERR_TooManyDevices                                                  (-201336)   // 设备超过了最大限制，不能再添加设备


#ifdef __cplusplus
}
#endif


#endif // ___ART_DAQ_H___