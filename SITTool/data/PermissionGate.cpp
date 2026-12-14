#include "PermissionGate.h"

/*
	能力矩阵（见 00d S13 / 详细设计方案 5.2.1.2）

	能力 \ 角色      平台开发(0)  测试开发(2)  课题(3)  检验(4)
	用户管理            ✓           —          —        —
	平台表              ✓           —          —        —
	配置编辑            ✓           ✓          ✓        —
	配置下发            ✓           ✓          ✓        —
	固化                ✓           ✓          —        —
	测试执行            ✓           ✓          ✓        ✓
	存盘导出            ✓           ✓          —        —
	数据查看            ✓           ✓          ✓        ✓

	读法：
	  · "测试配置/测试脚本开发" 归测试开发人员；"测试程序编辑" 归课题人员 ——
	    本工具里两者都落在调试配置页，故配置编辑/下发对 0/2/3 开放；
	  · 固化是平台级维护动作，只给 0/2；
	  · 存盘导出属于"测试数据"范畴（测试开发），课题人员只做"监控"（看），不落盘；
	  · 检验只有"测试执行 + 结果查看"，编辑类一律不给。
*/

namespace
{
	struct CapRow
	{
		bool platformDev;
		bool testDev;
		bool taskWorker;
		bool inspector;
	};

	/* 索引 = PermCapability */
	const CapRow kMatrix[CapCount] =
	{
		/* CapUserManage     */ { true,  false, false, false },
		/* CapPlatformTable  */ { true,  false, false, false },
		/* CapConfigEdit     */ { true,  true,  true,  false },
		/* CapConfigDownload */ { true,  true,  true,  false },
		/* CapSolidify       */ { true,  true,  false, false },
		/* CapTestExecute    */ { true,  true,  true,  true  },
		/* CapDataRecord     */ { true,  true,  false, false },
		/* CapDataView       */ { true,  true,  true,  true  },
	};
}

int permissionNormalize(int role)
{
	/* 历史值 1（原"开发人员"）并入平台开发人员；未知值按最低权限（检验）处理，
	   宁可少给权限也不误放 —— 与"越权入口隐藏"的要求一致。 */
	if (role == PERM_LEGACY_DEVELOP) return PERM_PLATFORM_DEV;

	switch (role)
	{
	case PERM_PLATFORM_DEV:
	case PERM_TEST_DEV:
	case PERM_TASK_WORKER:
	case PERM_INSPECTOR:
		return role;
	default:
		return PERM_INSPECTOR;
	}
}

bool permissionRoleValid(int role)
{
	return role == PERM_PLATFORM_DEV || role == PERM_LEGACY_DEVELOP ||
	       role == PERM_TEST_DEV || role == PERM_TASK_WORKER || role == PERM_INSPECTOR;
}

bool permissionAllows(int role, int capability)
{
	if (capability < 0 || capability >= CapCount)
	{
		return false;
	}

	switch (permissionNormalize(role))
	{
	case PERM_PLATFORM_DEV: return kMatrix[capability].platformDev;
	case PERM_TEST_DEV:     return kMatrix[capability].testDev;
	case PERM_TASK_WORKER:  return kMatrix[capability].taskWorker;
	case PERM_INSPECTOR:    return kMatrix[capability].inspector;
	default:                return false;
	}
}

const char *permissionName(int role)
{
	switch (role)
	{
	case PERM_PLATFORM_DEV:   return "平台开发人员";
	case PERM_LEGACY_DEVELOP: return "平台开发人员（历史：开发人员）";
	case PERM_TEST_DEV:       return "测试开发人员";
	case PERM_TASK_WORKER:    return "课题人员";
	case PERM_INSPECTOR:      return "检验";
	default:                  return "未知角色";
	}
}

const char *permissionCapabilityName(int capability)
{
	switch (capability)
	{
	case CapUserManage:     return "用户管理";
	case CapPlatformTable:  return "平台程序点表";
	case CapConfigEdit:     return "调试配置编辑";
	case CapConfigDownload: return "配置下发";
	case CapSolidify:       return "软件固化";
	case CapTestExecute:    return "测试执行";
	case CapDataRecord:     return "数据存盘导出";
	case CapDataView:       return "数据查看";
	default:                return "未知能力";
	}
}
