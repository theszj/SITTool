#pragma once

#include <QFrame>
#include <QSet>

#include "ui_GVNameTypeSelectUI.h"
#include "../../../Elf/ElfData/ElfDataProc.h"
#include "../../../Elf/ElfData/GlobalVarInfo.h"
#include "../../../Elf/ElfData/ElfDataManager.h"

class QEventLoop;
class QStandardItemModel;
class QItemSelectionModel;
class QStandardItem;

//cpu同步配置及变量下发信息
class CpuSyncConfigInfo
{
public:
	QString m_fccName;
	QString m_cpuName;
	QString m_cpuFullName;	
	bool m_checkedConfig = true;	//是否勾选同步配置
	QList<GVNameType> m_gvInfoList; //该cpu的全局变量选择
};

//FCC同步信息
class FccSyncConfigInfo
{
public:
	QCheckBox * mp_fccCheckBox;
	QString m_fccName;
	bool m_checkedConfig = true;	//是否勾选同步配置
	QMap<QString, CpuSyncConfigInfo> m_cpuSyncConfigInfoMap; //CPU同步配置信息	key:cpuName  value:cpu同步配置及变量下发信息
};

/*
选择全局变量信息
全局变量
对应的类型

UIType：0；同步配置（变量下发）	1：变量读取		2：单变量选择
*/
class GVNameTypeSelectUI : public QDialog
{
	Q_OBJECT

public:
	GVNameTypeSelectUI(int UIType,QWidget *parent = 0 );
	~GVNameTypeSelectUI();

	void initFccSyncConfigInfoMap(const QList<QString> &syncFccNameList);	//根据配置文件和界面选中的FCCName，初始化同步配置信息

	//获取同步配置信息
	QMap<QString, FccSyncConfigInfo> m_fccSyncConfigInfoMap;	//同步配置总信息 key:FCCname value:该FCC配置信息
	//QMap<QString, FccSyncConfigInfo> getFccSyncConfigInfoMap() { return m_fccSyncConfigInfoMap; };
	
	void setFccChekeBoxState(const QString & fccName,  bool isChecked);

	bool isOk() { return m_isOk; }

	//设置选择变量表格参数
	void setSelectGVNameList(const FccSyncConfigInfo &currentFccSyncConfigInfo);

	virtual bool eventFilter(QObject *watched, QEvent *event);

public slots:
	void slotButtonClicked();
	void slotFilterTextChanged(const QString &text);
	void slotSelectVarTableModelItemChanged(QStandardItem *item);
	void slotSelectVarTableButtonClicked();
	void slotComboBoxTextChanged(const QString &text);
	void slotCloseButtonClicked();

	void getSelectVarList(QStringList &list);
	void slotQCheckBoxStateChanged(int state);
private:
	Ui::GVNameTypeSelectUI ui;

	void initUI();
	void initConnects();
	int m_UIType = 0;	//0；同步配置（变量下发）	1：变量读取		2：单变量选择
	void configUiType();	//根据UI类型（m_UIType）更新界面

	QList<QString> m_syncFccNameList;	//当前同步FCC名称

	void updateUI(); // 更新ui（message，和button）
	bool m_isOk = false;

	ElfDataProc *mp_elfDataProc;

	bool check(QString &message); // 校验选择的变量名称
	ElfDataProc::VarCheckState check(const QString &varName, const QString &varType, const QString &varValue, QString &message);

	void toRight();
	void toLeft();
	/*
	获取选择的全局变量，树索引set
	不包括struct结构体
	不包括数组
	*/
	QSet<int> getSelectGVTreeIndexSet();

	/* 根据tree item，获取原始的变量名称
	a[][].b[].c
	*/
	bool itemToDefaultVarName(QStandardItem *item, QString &varName);


	// tree view（变量名称、类型）
	QStandardItemModel *mp_varTreeModel;
	QItemSelectionModel *mp_varTreeSelectionModel;
	void initVarTreeView();
	void updateVarTreeView();

	// 选择的变量名称（变量名称、类型、值）
	QStandardItemModel *mp_selectVarTableModel;
	QItemSelectionModel *mp_selectVarSelectionModel;
	void initSelectVarTableView();
	void addRowForSelectVarTable(const QString &varName, const QString &typeName);
	void addRowForSelectVarTable(const GVNameType &gvInfo);
	int getRowForSelectVarTableButton(QPushButton *button);

	void initElfDataManager();
	ElfDataManager *mp_elfDataManager;

	QString m_currentCpuFullName;
	QString m_currentElfName;
	
	
	void getSelectGVBaseInfoList();		//获取选择的变量基础信息（未解析elf文件地址信息）	
	void setCPUCheckBoxText(const QString & fccName);
	void updataCpuCombobox();	//CPU选择
};