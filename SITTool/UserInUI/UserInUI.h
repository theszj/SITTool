#pragma once
#include <QDialog>
#include <QHBoxLayout>

#include "ui_UserInUI.h"
#include "../SITToolForward.h"

class SITTool;

class UserInUI : public QDialog
{
	Q_OBJECT

public:
	UserInUI(QWidget *parent = 0);
	~UserInUI();
signals:
	void sigAppQuit();
public slots:
	void slotButtonClicked();
	void slotParseICDFinished();

private:
	Ui::UserInUI ui;

	void initUI();
	void initConnect();

	/* U48：登录成功后主界面要建好几页（ELF / 配置 / 绘图），这一整段是阻塞的。
	   先把"数据加载中，请稍后…"画出来并禁用输入，再进构造，避免看起来像卡死。 */
	void setBusy(bool busy);

	/* U48：登录框里的提示统一走这一处（底部那行），不再弹 QMessageBox：
	   isError=true 用红色，false 用蓝色（与"登录成功，数据加载中…"一致）。 */
	void showTip(const QString &text, bool isError);
	void clearTip();

	int m_userPower;
	bool m_busy = false;

	SITTool *mp_SITTool = nullptr;
};