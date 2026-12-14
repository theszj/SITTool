#include "UserDialogUI.h"
#include "../SITToolTools.h"
#include "../Data/DataManager.h"
UserDialogUI::UserDialogUI(QWidget *parent)
	: QDialog(parent)
{
	ui.setupUi(this);
	initUI();
	initConnects();
	
}

UserDialogUI::~UserDialogUI()
{

}
void UserDialogUI::initUI()
{
	
	//设置用户栏正则表达式（中文、英文、数字但不包括下划线等符号）
	/* S18：原写法 "[\u4E00-\u9FA5A-Za-z0-9]+$" 依赖编译器把 \uXXXX 落到"执行字符集"上。
	   本工程没有 /utf-8，窄字符串按代码页 936 编码；而 QRegExp 构造时按 UTF-8 解 ——
	   U+4E00 变成 GBK 的 D2 BB，恰好是合法的 UTF-8 两字节序列（西里尔字母），
	   区间终点 U+9FA5 在 GBK 里没有映射，于是中文名一个字都输不进去。
	   改用 QChar 直接按码位拼区间，绕开源码编码与执行编码两重转换。 */
	QString namePattern = QStringLiteral("[")
		+ QChar(0x4E00) + QChar('-') + QChar(0x9FA5)
		+ QStringLiteral("A-Za-z0-9]+");
	ui.editName->setValidator(new QRegExpValidator(QRegExp(namePattern)));
	ui.editName->setMaxLength(10);
	//设置密码栏正则表达式（英文和数字）
	/* S18：同 UserManageUI —— 原写法 $ 之后还跟一个空格，恒不匹配，密码一个字都输不进去。 */
	ui.editPassWord->setValidator(new QRegExpValidator(QRegExp("[A-Za-z0-9]+")));
	ui.editPassWord->setMaxLength(15);
	ui.editPassWord->setEchoMode(QLineEdit::PasswordEchoOnEdit);

	QList<QPair<QString, QVariant>> permissiontList;
	/* S13：四级角色（F-02），顺序按权限从高到低 */
	permissiontList << QPair<QString, QVariant>(QString::fromLocal8Bit("平台开发人员"), QVariant(UP_PlatformDev))
					<< QPair<QString, QVariant>(QString::fromLocal8Bit("测试开发人员"), QVariant(UP_TestDev))
					<< QPair<QString, QVariant>(QString::fromLocal8Bit("课题人员"), QVariant(UP_TaskWorker))
					<< QPair<QString, QVariant>(QString::fromLocal8Bit("检验"), QVariant(UP_Inspector));

	for (int i = 0; i < permissiontList.size(); i++)
	{
		ui.comboBoxPermission->addItem(permissiontList[i].first, permissiontList[i].second);
	}
}
void UserDialogUI::initConnects()
{
	connect(ui.addButton, &QPushButton::clicked, this, &UserDialogUI::slotButtonClicked);
	connect(ui.cancelButton, &QPushButton::clicked, this, &UserDialogUI::slotButtonClicked);

}

void UserDialogUI::updateAddUserInfo()
{
	m_addUserInfo.m_name = ui.editName->text();
	m_addUserInfo.m_password = ui.editPassWord->text();
	m_addUserInfo.m_permission = ui.comboBoxPermission->currentData().toInt();
	m_addUserInfo.m_department = ui.comboBoxDepartment->currentText();
	m_addUserInfo.m_gender = ui.comboBoxGender->currentText();
}

void UserDialogUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.addButton)
	{
		updateAddUserInfo();
		if (m_addUserInfo.m_name.size() < 2)
		{
			QMessageBox::warning(NULL,"warn", "The minimum length of a name is 2.");
			return;
		}
		if (m_addUserInfo.m_password.size() < 8)
		{
			QMessageBox::warning(NULL, "warn", "The minimum length of a password is 8.");
			return;
		}
		accept();
	}
	else if (button == ui.cancelButton)
	{
		reject();
	}
}


