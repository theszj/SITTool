#include "DBTools.h"
#include "../Data/DataManager.h"
#include "../data/PermissionGate.h"	// S13：PERM_LEGACY_DEVELOP
bool createAllTables()
{
	QSqlDatabase connection = DatabaseManager::database();
	QStringList commandList;
	commandList
		<< UserEntity::genComCreateTable()
		;

	for (int i = 0; i < commandList.size(); ++i)
	{
		QSqlQuery query(connection);
		QString queryCommand = commandList[i];
		if (!queryCommand.isEmpty())
		{
			bool ok = query.exec(queryCommand);
			if (!ok)
			{
				QString warn = QString("Exec:%1 failed. Error: %2")
					.arg(queryCommand).arg(query.lastError().text());
				Log::warn(warn);
				return false;
			}
		}		
	}
	return true;
}

bool createAllIndexs()
{
	QSqlDatabase connection = DatabaseManager::database();
	QStringList commandList;
	commandList
		<< UserEntity::genComCreateIndexList()
		;

	for (int i = 0; i < commandList.size(); ++i)
	{
		QSqlQuery query(connection);
		QString queryCommand = commandList[i];
		if (!queryCommand.isEmpty())
		{
			bool ok = query.exec(queryCommand);
			if (!ok)
			{
				QString warn = QString("Exec:%1 failed. Error: %2")
					.arg(queryCommand).arg(query.lastError().text());
				Log::warn(warn);
				return false;
			}
		}
	}
	return true;
}

void insertAdministratorInfo()
{
	UserDao dao;
	bool success = false;
	bool exist = dao.exist("admin", success);
	if (exist)
	{
		return;
	}

	UserEntity userInfo;
	userInfo.m_name = "admin";
	userInfo.m_password = "admin";
	userInfo.m_permission = UP_PlatformDev;	// S13：四级角色，默认账号为平台开发人员
	userInfo.m_department = QString::fromLocal8Bit("软件部");

	dao.add(userInfo, success);
	if (success)
	{
		QString log = QString("add administrator info to  %1 table success").arg(userInfo.getTableName());
		Log::info(log);
	}
}


/* S13：权限枚举 5→4 的一次性数据迁移。
   原 5 级里的“开发人员”值为 1，已并入平台开发人员（0）。
   不做这一步，老账号登录后 m_permission=1 会落到 permissionNormalize 的
   “历史值”分支（功能上等价于 0），但库里留着已废弃的值，管理界面显示为空。
   幂等：第二次执行命中 0 行。 */
void migrateUserPermissionToFourLevels()
{
	QSqlDatabase connection = DatabaseManager::database();
	QSqlQuery query(connection);

	const QString command = QString("UPDATE %1 SET permission = %2 WHERE permission = %3")
		.arg(UserEntity::getTableName())
		.arg((int)UP_PlatformDev)
		.arg(PERM_LEGACY_DEVELOP);

	if (!query.exec(command))
	{
		Log::warn(QString("migrate user permission failed: %1").arg(query.lastError().text()));
		return;
	}

	const int rows = query.numRowsAffected();
	if (rows > 0)
	{
		Log::info(QString("migrate user permission 1->0: %1 row(s)").arg(rows));
	}
}

QString genComInsertIntoTable(const QString &tableName, int count)
{
	QString queryCommand;
	queryCommand += "insert into ";
	queryCommand += tableName;
	queryCommand += " values(";
	for (int i = 0; i < count; ++i)
	{
		if (0 != i)
		{
			queryCommand += ",";
		}
		queryCommand += "?";
	}
	queryCommand += ")";
	return queryCommand;
	/**
	* queryCommand: insert into tableName values(?,?,?,?)
	*/
}

QString genComInsertIntoTable(const QString &tableName, int columCount, int dataCount)
{
	QString queryCommand;
	queryCommand += "insert into ";
	queryCommand += tableName;
	queryCommand += " values";
	for (int j = 0; j < dataCount; ++j)
	{
		queryCommand += "(";
		for (int i = 0; i < columCount; ++i)
		{
			if (0 != i)
			{
				queryCommand += ",";
			}
			queryCommand += "?";
		}
		queryCommand += "),";
	}
	queryCommand = queryCommand.remove(queryCommand.size() - 1, 1);

	return queryCommand;
}


