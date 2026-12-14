#include <QApplication>
#include <QEventLoop>

#include "UserInUI.h"
#include "../db/entity/UserEntity.h"
#include "../Data/DataManager.h"
#include "../data/PermissionGate.h"	// S13：角色归一与权限门禁
#include "../SITTool.h"
#include "../SITToolTools.h"
#include "../StyleTools.h"

UserInUI::UserInUI(QWidget *parent)
	: QDialog(parent)
{
	ui.setupUi(this);

	QVariantMap options;
	options.insert("color", IconWindowDefaultColor);
	this->setWindowIcon(gp_awesomeFont->icon(fa::addresscardo, options));


	initUI();
	initConnect();

	//方便测试，后续删除
	ui.NameEdit->setText(QString("admin"));
	ui.PassWordEdit->setText(QString("admin"));
}

UserInUI::~UserInUI()
{
	if (mp_SITTool != nullptr)
	{
		mp_SITTool->deleteLater();
		mp_SITTool = nullptr;
	}
}

void UserInUI::slotButtonClicked()
{
	
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.LogButton)
	{
		if (m_busy)
		{
			return;		// 正在建主界面，防重复点击
		}

		if (ui.NameEdit->text().isEmpty() || ui.PassWordEdit->text().isEmpty())
		{
			// U48：提示统一显示在底部那行，不再弹框打断操作
			showTip(QString::fromLocal8Bit("信息不全！"), true);
			if (ui.NameEdit->text().isEmpty())
			{
				ui.NameEdit->setFocus();
			}
			else
			{
				ui.PassWordEdit->setFocus();
			}
			return;
		}
		//获取数据并进行数据库比对
		UserDao dao;
		bool result;
		UserEntity userEntity = dao.get(ui.NameEdit->text(), ui.PassWordEdit->text(), result);
				
		//登录成功
		if (!userEntity.m_name.isEmpty())
		{
			//根据权限进行界面设置
			DataManager *dataManager = DataManager::getInstance();
			/* S13：四级角色。历史值 1（原“开发人员”）由 permissionNormalize 归一为
			   平台开发人员 —— 老账号不必改密码，登录后自动落到正确角色。 */
			const int normalized = permissionNormalize(userEntity.m_permission);
			dataManager->m_userPermission = (UserPermission)normalized;

			if (normalized != userEntity.m_permission)
			{
				Log::info(QString::fromLocal8Bit("账号 %1 的角色值 %2 已归一为 %3（%4）")
					.arg(userEntity.m_name)
					.arg(userEntity.m_permission)
					.arg(normalized)
					.arg(QString::fromLocal8Bit(permissionName(normalized))));
			}
			/* U48：SITTool 的构造是阻塞的（建各功能页 + 读配置/ELF 数据），
			   期间 UI 线程没有机会重绘 —— 先把提示画出来再进构造，
			   否则登录框会一段时间完全没反应，看起来像卡死。 */
			setBusy(true);

			mp_SITTool = new SITTool;
			mp_SITTool->show();

			setBusy(false);
		}
		else
		{
			// 密码错误：清空密码栏 + 底部红字提示（U48：不再弹框）
			ui.PassWordEdit->clear();
			showTip(QString::fromLocal8Bit("密码错误！"), true);
			ui.PassWordEdit->setFocus();
			return;
		}
		/* S13：用 accept() 而不是 close() —— main() 用 exec() 等待登录结果，close() 会让 exec 返回 Rejected，被误判为"取消登录"。 */
		this->accept();
	}
	else if (button == ui.QuitButton)
	{
		this->reject();
	}
	
}

void UserInUI::slotParseICDFinished()
{
	//ui.LogButton->setEnabled(true);
	//ui.QuitButton->setEnabled(true);
}

void UserInUI::initUI()
{
	//ui.LogButton->setEnabled(false);
	//ui.QuitButton->setEnabled(false);
}

void UserInUI::initConnect()
{
	connect(ui.LogButton, &QPushButton::clicked, this, &UserInUI::slotButtonClicked);
	connect(ui.QuitButton, &QPushButton::clicked, this, &UserInUI::slotButtonClicked);

	// U48：一改输入就把上一条错误提示清掉，不用再点一次登录才消失
	connect(ui.NameEdit, &QLineEdit::textEdited, this, [this](const QString &) { clearTip(); });
	connect(ui.PassWordEdit, &QLineEdit::textEdited, this, [this](const QString &) { clearTip(); });
}

void UserInUI::setBusy(bool busy)
{
	m_busy = busy;

	showTip(busy
		? QString::fromLocal8Bit("登录成功，数据加载中…")
		: QString(), false);
	ui.LogButton->setEnabled(!busy);
	ui.QuitButton->setEnabled(!busy);
	ui.NameEdit->setEnabled(!busy);
	ui.PassWordEdit->setEnabled(!busy);

	if (busy)
	{
		/* 同步画一帧：主窗口构造开始后事件循环就停了，不先 repaint 的话
		   这句提示要等构造结束才可能被画出来（等于没显示）。
		   只处理绘制/布局，不派发用户输入，避免构造期间又被点一次。 */
		ui.loadingLabel->repaint();
		QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
	}
}

void UserInUI::showTip(const QString &text, bool isError)
{
	/* 底部那一行同时承担"状态"和"错误提示"：
	   蓝色=进行中/成功，红色=失败；换色用样式表覆盖 .ui 里的默认蓝色。
	   没有文字时整行隐藏 —— 登录前不留一条空白，登录框按内容自然长高。 */
	ui.loadingLabel->setVisible(!text.isEmpty());
	ui.loadingLabel->setStyleSheet(isError
		? QString::fromLatin1("color: #c62828;")
		: QString::fromLatin1("color: #0078d7;"));
	ui.loadingLabel->setText(text);

	if (!text.isEmpty())
	{
		// 提示行是隐藏时不占位的，出现后让登录框按内容长高一点
		adjustSize();
	}
}

void UserInUI::clearTip()
{
	if (m_busy)
	{
		return;		// 加载中那行是状态，别被输入事件清掉
	}
	ui.loadingLabel->clear();
	ui.loadingLabel->setVisible(false);
}
