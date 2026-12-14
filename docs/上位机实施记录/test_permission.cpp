/* test_permission.cpp —— PermissionGate 单测（S13）
 * 编译：g++ -std=c++11 -o test_permission test_permission.cpp ../../SITTool/data/PermissionGate.cpp -I ../../SITTool
 */
#include <cstdio>
#include <cstring>
#include "data/PermissionGate.h"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
} while(0)

int main()
{
    /* ---- T1: 平台开发人员：8 项能力全开 ---- */
    for (int c = 0; c < CapCount; c++)
    {
        CHECK(permissionAllows(PERM_PLATFORM_DEV, c));
    }

    /* ---- T2: 测试开发人员：除用户管理/平台表外全开 ---- */
    CHECK(!permissionAllows(PERM_TEST_DEV, CapUserManage));
    CHECK(!permissionAllows(PERM_TEST_DEV, CapPlatformTable));
    CHECK(permissionAllows(PERM_TEST_DEV, CapConfigEdit));
    CHECK(permissionAllows(PERM_TEST_DEV, CapConfigDownload));
    CHECK(permissionAllows(PERM_TEST_DEV, CapSolidify));
    CHECK(permissionAllows(PERM_TEST_DEV, CapTestExecute));
    CHECK(permissionAllows(PERM_TEST_DEV, CapDataRecord));
    CHECK(permissionAllows(PERM_TEST_DEV, CapDataView));

    /* ---- T3: 课题人员：可编辑/执行/查看，不可固化/存盘/管用户/改平台表 ---- */
    CHECK(!permissionAllows(PERM_TASK_WORKER, CapUserManage));
    CHECK(!permissionAllows(PERM_TASK_WORKER, CapPlatformTable));
    CHECK(permissionAllows(PERM_TASK_WORKER, CapConfigEdit));
    CHECK(permissionAllows(PERM_TASK_WORKER, CapConfigDownload));
    CHECK(!permissionAllows(PERM_TASK_WORKER, CapSolidify));
    CHECK(permissionAllows(PERM_TASK_WORKER, CapTestExecute));
    CHECK(!permissionAllows(PERM_TASK_WORKER, CapDataRecord));
    CHECK(permissionAllows(PERM_TASK_WORKER, CapDataView));

    /* ---- T4: 检验：只能执行 + 查看 ---- */
    CHECK(!permissionAllows(PERM_INSPECTOR, CapUserManage));
    CHECK(!permissionAllows(PERM_INSPECTOR, CapPlatformTable));
    CHECK(!permissionAllows(PERM_INSPECTOR, CapConfigEdit));
    CHECK(!permissionAllows(PERM_INSPECTOR, CapConfigDownload));
    CHECK(!permissionAllows(PERM_INSPECTOR, CapSolidify));
    CHECK(permissionAllows(PERM_INSPECTOR, CapTestExecute));
    CHECK(!permissionAllows(PERM_INSPECTOR, CapDataRecord));
    CHECK(permissionAllows(PERM_INSPECTOR, CapDataView));

    /* ---- T5: 历史值 1（原开发人员）归一为平台开发人员，权限等同 ---- */
    CHECK(permissionNormalize(PERM_LEGACY_DEVELOP) == PERM_PLATFORM_DEV);
    for (int c = 0; c < CapCount; c++)
    {
        CHECK(permissionAllows(PERM_LEGACY_DEVELOP, c) == permissionAllows(PERM_PLATFORM_DEV, c));
    }

    /* ---- T6: 非法角色按最低权限（检验）处理，不误放 ---- */
    CHECK(permissionNormalize(99) == PERM_INSPECTOR);
    CHECK(permissionNormalize(-1) == PERM_INSPECTOR);
    CHECK(!permissionAllows(99, CapUserManage));
    CHECK(!permissionAllows(-1, CapSolidify));
    CHECK(permissionAllows(99, CapDataView));   // 检验级查看

    /* ---- T7: 非法能力一律拒绝 ---- */
    CHECK(!permissionAllows(PERM_PLATFORM_DEV, -1));
    CHECK(!permissionAllows(PERM_PLATFORM_DEV, CapCount));
    CHECK(!permissionAllows(PERM_PLATFORM_DEV, 999));

    /* ---- T8: 角色合法性与名称 ---- */
    CHECK(permissionRoleValid(PERM_PLATFORM_DEV));
    CHECK(permissionRoleValid(PERM_LEGACY_DEVELOP));
    CHECK(permissionRoleValid(PERM_TEST_DEV));
    CHECK(permissionRoleValid(PERM_TASK_WORKER));
    CHECK(permissionRoleValid(PERM_INSPECTOR));
    CHECK(!permissionRoleValid(5));
    CHECK(std::strstr(permissionName(PERM_PLATFORM_DEV), "平台开发") != nullptr);
    CHECK(std::strstr(permissionName(PERM_TEST_DEV), "测试开发") != nullptr);
    CHECK(std::strstr(permissionName(PERM_TASK_WORKER), "课题") != nullptr);
    CHECK(std::strstr(permissionName(PERM_INSPECTOR), "检验") != nullptr);

    /* ---- T9: 能力名称非空 ---- */
    for (int c = 0; c < CapCount; c++)
    {
        CHECK(permissionCapabilityName(c) != nullptr);
        CHECK(std::strlen(permissionCapabilityName(c)) > 0);
    }

    /* ---- T10: 权限随角色单调（平台开发 ⊇ 其余三人），防止矩阵写错 ---- */
    for (int c = 0; c < CapCount; c++)
    {
        if (permissionAllows(PERM_TEST_DEV, c) ||
            permissionAllows(PERM_TASK_WORKER, c) ||
            permissionAllows(PERM_INSPECTOR, c))
        {
            CHECK(permissionAllows(PERM_PLATFORM_DEV, c));
        }
    }
    /* 检验 ⊂ 课题（检验能做的，课题也能做） */
    for (int c = 0; c < CapCount; c++)
    {
        if (permissionAllows(PERM_INSPECTOR, c))
        {
            CHECK(permissionAllows(PERM_TASK_WORKER, c));
        }
    }

    printf("\n==== PermissionGate: %d pass, %d fail ====\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
