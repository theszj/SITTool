#pragma once
#include <QString>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QList>

#include "../DBTools.h"

const QString UserTable = QStringLiteral("SITTool");

// 第一个一定是自增的，主键，并且为整形，id
class UserEntity {
public:
	int m_id;					//自增主键
	QString m_name;				//用户名
	QString m_password;			//密码
	int m_permission;		    //身份
	QString m_department;		//部门
	QString m_gender;			//性别


	static QString genComCreateTable();
	static QList<QString> genComCreateIndexList();
	static QString getTableName() { return UserTable; }
	static int getFieldCount() { return 6; } // 获取字段数量

	UserEntity() {}
	UserEntity(int id, const QString &name, const QString &password, int permission, const QString &department,const QString &gender)
		:m_id(id), m_name(name), m_password(password), m_permission(permission), m_department(department), m_gender(gender){}
};

class UserDao {
public:
	explicit UserDao() {}

	void doQueryCommand(QSqlQuery &query, const QString &queryCommand, bool &success);

	int getCount(bool &success);
	int getCount(const QString &searchInfo, bool & success);
	bool exist(int id, bool &success);
	bool exist(const QString& name, bool success);
	int getMaxId(bool &success);

	// 添加成功后，需要更新m_id。所以需要传入引用
	void add(UserEntity &entity, bool &success);
	void add(QList<UserEntity> &entityList, bool &success);
	void update(const UserEntity &entity, bool &success);
	void remove(int id, bool &success);
	void remove(const QList<int> idList, bool &success);
	void removeAll(bool &success);

	

	const UserEntity getQueryCommand(const QString &queryCommand, bool &success);
	const UserEntity get(int id, bool & success);
	const UserEntity get(const QString & name, bool & success);
	const UserEntity get(const QString & name, const QString & password, bool & success);

	const QList<UserEntity> listQueryCommand(const QString &queryCommand, bool &success);
	const QList<UserEntity> list(bool &success);
	const QList<UserEntity> list(int start, int count, bool &success);
	const QList<UserEntity> searchList(const QString &searchInfo ,int start, int count, bool &success);

private:
	static QString m_tableName;
};
