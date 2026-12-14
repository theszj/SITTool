#pragma once
#include <QDialog>
#include <QMap>
#include <QList>
#include <QCheckBox>
#include <QTabWidget>
#include "ui_healthmanagedialog.h"


class HealthManageDialog : public QDialog {
	Q_OBJECT

public:
	enum CheckType { CT_SoftWare, CT_Card, CT_UDP};
	HealthManageDialog(QWidget* parent = Q_NULLPTR);
	~HealthManageDialog();

	/* 两处重载，而不是"给非 const 引用挂默认参数"（S17 编译清理）：
	   原来写 `QList<...>& result = QList<...>()` —— 把临时量绑到非 const 引用，
	   MSVC 只给 C4239 警告就放过了，GCC 直接报错；这本身也是未定义行为。
	   调用方只想要名字时用单参版本，要明细时用双参版本。 */
	static QString getCheckItemInfo(unsigned int checkResultID);
	static QString getCheckItemInfo(unsigned int checkResultID, QList<QPair<QString, QString>>& result);
	static QString getCheckTypeName(CheckType type);
	void getCurrentCheckConfig(QMap<unsigned int, QVector<unsigned int>>& checkConfig);

private slots:
	void slotButtonClicked();
private:
	Ui::HealthManageDialog ui;
	void initUI();
	void initConnect();

	//TabWidget
	QTabWidget* mp_tabWidget = nullptr;

	//检查项BOX
	QMap<CheckType, QList<QCheckBox*>> m_checkBoxMap;
	//控件id,控件
	QMap<unsigned int, QCheckBox*> m_checkInfoMap;
	QVector<unsigned int> m_checkInfoVec; //选中的检查项
	void initCheckBoxInfo(CheckType type, unsigned int checkItemId, QCheckBox* box);
	void updateAllCheckStatus();
	void updateCheckInfo();

};
