#pragma once

/*
	PermissionGate —— 四级角色与能力矩阵（S13 / F-02）

	对应详细设计方案 5.2.1.2：角色分四级
	  ① 平台开发人员  对平台所有功能的开发使用权限
	  ② 测试开发人员  测试配置、测试脚本开发、测试执行、测试数据查看
	  ③ 课题人员      测试程序编辑、测试执行、数据监控
	  ④ 检验          测试执行、结果查看

	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。
	角色值用 int 传入（不 include DataManager.h），避免把 GBK 头拖进纯逻辑测试。
*/

#include <stdint.h>

/* 能力项：一个能力 = 界面上一类入口（页面 / 按钮组） */
enum PermCapability
{
	CapUserManage = 0,	// 用户增删改
	CapPlatformTable,	// 编辑程序点 / 重新加载平台表
	CapConfigEdit,		// 调试配置编辑（变量采集 / 常值写回 / 波形注入）
	CapConfigDownload,	// 配置下发到设备
	CapSolidify,		// 软件固化
	CapTestExecute,		// 运行 / 停止 / 复位 / 构型 / 离散量
	CapDataRecord,		// 存盘 / 导出 CSV
	CapDataView,		// 绘图 / 动态表 / 回放 / 离线对齐
	CapCount
};

/* 角色值（与 DataManager.h 的 UserPermission 数值一致，必须同步改） */
#define PERM_PLATFORM_DEV   0	// 平台开发人员
#define PERM_TEST_DEV       2	// 测试开发人员
#define PERM_TASK_WORKER    3	// 课题人员
#define PERM_INSPECTOR      4	// 检验

/* 历史值：原"开发人员"枚举，S13 合并进平台开发人员。
   数据库里可能残留该值，登录与迁移都要认它。 */
#define PERM_LEGACY_DEVELOP 1

/* 该角色是否有该能力 */
bool permissionAllows(int role, int capability);

/* 角色是否合法（4 级之一，或历史值 1） */
bool permissionRoleValid(int role);

/* 历史值归一到现行角色（1 → 0，其余原样） */
int permissionNormalize(int role);

/* 中文名（UTF-8）。非法值返回 "未知角色" */
const char *permissionName(int role);

/* 能力中文名（UTF-8），用于日志 */
const char *permissionCapabilityName(int capability);
