#include "UserEntity.h"

QString UserEntity::genComCreateTable()
{
	QString queryCommand;
	queryCommand += "create table if not exists ";
	queryCommand += UserTable;
	queryCommand += "(id integer PRIMARY KEY AUTOINCREMENT, name VARCHAR(255) NOT NULL UNIQUE, password VARCHAR(255) NOT NULL, permission integer NOT NULL, department VARCHAR(30), gender VARCHAR(10))";
	return queryCommand;
}

QList<QString> UserEntity::genComCreateIndexList()
{
	QList<QString> result;

	// name
	{
		QString queryCommand;
		queryCommand += "create index if not exists ";
		queryCommand += getTableName();
		queryCommand += "_name";
		queryCommand += " on ";
		queryCommand += getTableName();
		queryCommand += "(name)";
		result.append(queryCommand);
	}
	return result;
}


void UserDao::doQueryCommand(QSqlQuery &query, const QString &queryCommand, bool &success)
{
	if (!query.exec(queryCommand))
	{
		success = false;
		QString warn = QString("Query command failed. Command: %1. Error: %2")
			.arg(queryCommand).arg(query.lastError().text());
		Log::warn(warn);
		return;
	}
	success = true;
}

void UserDao::add(UserEntity &entity, bool &success)
{
	QString queryCommand = QString("insert into %1(name, password, permission, department, gender) values('%2', '%3', %4, '%5', '%6')")
		.arg(m_tableName).arg(entity.m_name).arg(entity.m_password).arg(entity.m_permission).arg(entity.m_department).arg(entity.m_gender);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);

	// 如果成功，需要查询生成的id
	if (success)
	{
		queryCommand = QString("select max(id) from %1").arg(m_tableName);
		doQueryCommand(query, queryCommand, success);
		if (query.next())
		{
			entity.m_id = query.value(0).toInt();
		}
	}
}

void UserDao::add(QList<UserEntity> &entityList, bool &success)
{
	if (entityList.isEmpty())
	{
		success = true;
		return;
	}
	int maxId = getMaxId(success);
	if (!success)
	{
		return;
	}
	// 设置id值	
	for (int i = 0; i < entityList.size(); ++i)
	{
		entityList[i].m_id = maxId + i + 1;
	}
	// 注意一次性最多只能插入100条数据。所以，这里插入80条
	int startIndex = 0;
	while (startIndex < entityList.size())
	{
		int dataCount = entityList.size() - startIndex < 80 ? entityList.size() - startIndex : 80;

		QString queryCommand = genComInsertIntoTable(m_tableName, entityList[0].getFieldCount(), dataCount);
		// prepare
		QSqlQuery query(DatabaseManager::database());
		success = query.prepare(queryCommand);
		if (!success)
		{
			QString error = query.lastError().text();
			return;
		}
		// bind value
		for (int i = 0; i < dataCount; ++i)
		{
			const UserEntity &entity = entityList[startIndex + i];
			query.addBindValue(QVariant(entity.m_id));
			query.addBindValue(QVariant(entity.m_name));
			query.addBindValue(QVariant(entity.m_password));
			query.addBindValue(QVariant(entity.m_permission));
			query.addBindValue(QVariant(entity.m_department));
			query.addBindValue(QVariant(entity.m_gender));
		}

		if (!query.exec())
		{
			success = false;
			QString warn = QString("Query command failed. Command: %1. Error: %2")
				.arg(queryCommand).arg(query.lastError().text());
			Log::warn(warn);
			return;
		}
		startIndex += dataCount;
	}
	success = true;
}

void UserDao::update(const UserEntity &entity, bool &success)
{
	//insert into %1(name, password, permission, department, gender
	QString queryCommand = QString("update %1 set name='%2', password = '%3', permission = %4, department = '%5',  gender = '%6' where id='%7'")
		.arg(m_tableName).arg(entity.m_name).arg(entity.m_password).arg(entity.m_permission).arg(entity.m_department).arg(entity.m_gender).arg(entity.m_id);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
}

void UserDao::remove(int id, bool &success)
{
	QString queryCommand = QString("delete from %1 where id='%2'").arg(m_tableName).arg(id);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
}

void UserDao::remove(const QList<int> idList, bool &success)
{
	QString idStr = StringTools::joinForIntList(idList);
	if (idStr.isEmpty())
	{
		success = true;
		return;
	}
	QString queryCommand = QString("delete from %1 where id in(%2)").arg(m_tableName).arg(idStr);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
}

void UserDao::removeAll(bool &success)
{
	QString queryCommand = QString("delete from %1").arg(m_tableName);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (success)
	{
		// 将递增数归零
		queryCommand = QString("delete from sqlite_sequence where name = '%1'").arg(m_tableName);
		doQueryCommand(query, queryCommand, success);
	}
}

const UserEntity UserDao::getQueryCommand(const QString &queryCommand, bool &success)
{
	UserEntity entity;
	QSqlQuery query(DatabaseManager::database());

	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return entity;
	}

	if (query.next())
	{
		int index = 0;
		entity.m_id = query.value(index++).toInt();
		entity.m_name = query.value(index++).toString();
		entity.m_password = query.value(index++).toString();
		entity.m_permission = query.value(index++).toInt();
		entity.m_department = query.value(index++).toString();
		entity.m_gender = query.value(index++).toString();
	}
	success = true;
	return entity;
}

const UserEntity UserDao::get(int id, bool &success)
{
	QString queryCommand = QString("select * from %1 where id='%2'").arg(m_tableName).arg(id);
	return getQueryCommand(queryCommand, success);
}

const UserEntity UserDao::get(const QString &name, bool &success)
{
	QString queryCommand = QString("select * from %1 where name='%2'").arg(m_tableName).arg(name);
	return getQueryCommand(queryCommand, success);
}

const UserEntity UserDao::get(const QString & name, const QString & password, bool & success)
{

	QString queryCommand = QString("select * from %1 where name='%2' and password ='%3'").arg(m_tableName).arg(name).arg(password);
	return getQueryCommand(queryCommand, success);
}

const QList<UserEntity> UserDao::listQueryCommand(const QString &queryCommand, bool &success)
{
	QList<UserEntity> list;
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return list;
	}
	while (query.next())
	{
		UserEntity entity;
		int index = 0;
		entity.m_id = query.value(index++).toInt();
		entity.m_name = query.value(index++).toString();
		entity.m_password = query.value(index++).toString();
		entity.m_permission = query.value(index++).toInt();
		entity.m_department = query.value(index++).toString();
		entity.m_gender = query.value(index++).toString();
		list.append(entity);
	}
	return list;
}

int UserDao::getCount(bool & success)
{
	QString queryCommand = QString("select count(*) from %1").arg(m_tableName);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return 0;
	}
	int count = 0;
	if (query.next())
	{
		count = query.value(0).toInt();
	}
	return count;
}

int UserDao::getCount(const QString &searchInfo, bool & success)
{
	QString queryCommand = QString("select count(*) from %1 where name='%2' or department = '%3' or gender = '%4'").arg(m_tableName).arg(searchInfo).arg(searchInfo).arg(searchInfo);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return 0;
	}
	int count = 0;
	if (query.next())
	{
		count = query.value(0).toInt();
	}
	return count;
}

bool UserDao::exist(int id, bool &success)
{
	QString queryCommand = QString("select count(*) from %1 where id='%2'").arg(m_tableName).arg(id);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return 0;
	}
	int count = 0;
	if (query.next())
	{
		count = query.value(0).toInt();
	}
	return count > 0;
}

bool UserDao::exist(const QString &name, bool success)
{
	QString queryCommand = QString("select count(*) from %1 where name='%2'").arg(m_tableName).arg(name);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (!success)
	{
		return 0;
	}
	int count = 0;
	if (query.next())
	{
		count = query.value(0).toInt();
	}
	return count > 0;
}

int UserDao::getMaxId(bool &success)
{
	int maxId = 0;
	QString queryCommand = QString("select max(id) from %1").arg(m_tableName);
	QSqlQuery query(DatabaseManager::database());
	doQueryCommand(query, queryCommand, success);
	if (query.next())
	{
		maxId = query.value(0).toInt();
	}
	return maxId;
}

const QList<UserEntity> UserDao::list(bool &success)
{
	return list(0, 1000 * 1000 * 1000, success);
}

const QList<UserEntity> UserDao::list(int start, int count, bool &success)
{
	QString queryCommand = QString("select * from %1 order by id limit %2,%3 ").arg(m_tableName).arg(start).arg(count);
	return listQueryCommand(queryCommand, success);
}

const QList<UserEntity> UserDao::searchList(const QString &searchInfo, int start, int count, bool & success)
{
	QString queryCommand = QString("select  * from %1 where name='%2' or department = '%3' or gender = '%4' order by id limit %5,%6").arg(m_tableName).arg(searchInfo).arg(searchInfo).arg(searchInfo).arg(start).arg(count);
	return listQueryCommand(queryCommand, success);
}

QString UserDao::m_tableName = UserTable;

