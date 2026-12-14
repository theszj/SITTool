#pragma once

#include <QWidget>
#include <QAction>
#include <QStandardItemModel>
#include <QMap>
#include <QFileDialog>
#include "CheckItemUI.h"
#include "ui_HealthManageUI.h"
#include "../SITToolForward.h"
#include "../Data/DataManager.h"
#include "ItemTextLeftDelegate.h"
#include "CheckTaskFactory.h"

class CheckItem
{
public:
	//key id
	CheckItem(unsigned int checkItemID);
	~CheckItem() {}
	QWidget* getWidget();						//得到状态checkItemUI,第一次自动初始化
	unsigned int getCheckStatus();
	void getResult(QList<QPair<QString, QString>>& resList);
	void updateResult(const QList<QPair<QString, QString>>& resList);
	void startCheck();
	void stopCheck();
private:
	QSharedPointer<QWidget> mp_checkItemUIPtr;
	unsigned int m_checkItemID;
};


class HealthManageUI : public QWidget
{
	Q_OBJECT
public:
	HealthManageUI(QWidget* parent = nullptr);
	~HealthManageUI();

	void installToolBar(RibbonPage *page);

public slots:
	void slotToolBarActionClicked();
	void slotStartCheck(unsigned int checkItemID);
	void slotRecvResult(unsigned int checkItemID, QStringList resList);
	void slotButtonClicked();
public:
	Ui::HealthManageUI ui;
	void initUI();
	void initConnect();

	//工具按钮
	QAction* mp_importAction = nullptr;
	QAction* mp_exportAction = nullptr;
	QLineEdit* mp_fileSavePath = nullptr;
	QAction* mp_actionSelectFileSavePath = nullptr;
	QLineEdit* mp_fileName = nullptr;
	QAction* mp_configAction = nullptr;
	QAction* mp_reportAction = nullptr;
	void setActionControl(QAction * action, RibbonGroup* group);


	//树形检查框
	QStandardItemModel* mp_treeModel = nullptr;
	QStandardItem* mp_currentItem = nullptr;
	void initTreeView();
	void updateTreeView();
	void clearTreeView();
	int  getTreeItemLevel(const QStandardItem* item = nullptr);
	
	//检查项
	QMap<unsigned int, CheckItem*> m_checkItemMap;
	void clearCheckItemMap();
	//开机自检
	void startBootCheck();

	//配置检查项窗口
	//检查项信息
	/*
	QString: topItemName
	QVector<unsigned int> : checkItemIndex
	*/
	QMap<unsigned int, QVector<unsigned int>> m_checkInfoMap;
	HealthManageDialog m_configDialog;


	QThreadPool* mp_threadPool = nullptr;
};