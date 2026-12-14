#pragma once

#include <QList>
#include "../SITToolForward.h"
#include "../../../../common/db/dbManager/DatabaseManager.h"

#include "entity/UserEntity.h"

bool createAllTables();
bool createAllIndexs();
void insertAdministratorInfo();
/* S13：权限枚举 5→4 的一次性数据迁移：历史值 1（原“开发人员”）→ 0（平台开发人员）。
   幂等：第二次执行命中 0 行。 */
void migrateUserPermissionToFourLevels();

QString genComInsertIntoTable(const QString &tableName, int count);
QString genComInsertIntoTable(const QString &tableName, int columCount, int dataCount);
