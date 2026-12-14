#pragma once

#include <QWidget>
#include <QAction>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include "ui_UserManageUI.h"
#include "../SITToolForward.h"
#include "../Data/DataManager.h"
#include "UserDialogUI.h"

#define MaxQueryNumber  10
class UserManageUI : public QWidget
{
	Q_OBJECT
public:
	UserManageUI(QWidget* parent = nullptr);
	~UserManageUI();
	void installToolBar(RibbonPage *page);

public slots:
	void slotButtonClicked();
	void slotActionTriggered();
	void slotSaveEditinfo();		//lineEdit回车事件
	void slotGetSelectedItems(const QItemSelection &selected, const QItemSelection &deselected);
	void slotFilterTextChanged(const QString &text);
protected:
	bool eventFilter(QObject* obj, QEvent* event);

private:
	Ui::UserManageUI ui;
	void initUI();
	void initConnect();
	
	//当前显示状态
	enum DisplayMode{DM_All, DM_Search};
	DisplayMode m_displayMode = DM_All;

	//用户信息
	UserDao m_dao;
	QList<UserEntity> m_userList;			
	void refreshUserInfoList();
	QString getUserPermissionName(UserPermission permission);

	//tool按钮
	QAction *mp_actionAddUser = nullptr;			//添加用户
	QAction *mp_actionModifyUser = nullptr;			       //修改用户信息
	QAction *mp_actionDeleteUser = nullptr;			//删除用户
	void setActionControl(QAction * action, RibbonGroup* group);

	//用户Table表
	int m_totalCount = 0;						//查询到满足条件的数目
	int m_lastPage = 0;
	int m_currentPage = 0;
	QStandardItem *mp_currentItem = nullptr;	//当前选中Item
	QStandardItemModel* mp_tabelModel = nullptr;
	void initTableView();
	void updateTable();
	void addRowToTabel(const UserEntity& userInfo);
	
	//翻页操作
	void setPageInfo();

	//编辑页面
	bool isEdit = false;
	void initEditPage();
	void updateEditPage(const UserEntity &info);
	void setEditPageState();
};