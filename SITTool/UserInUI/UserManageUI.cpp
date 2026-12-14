#include "UserManageUI.h"
#include <iostream>
#include <QFile>
#include <QFileDialog>
#include <QIODevice>
#include <QMessageBox>

#include "../StyleTools.h"
#include "../SITToolTools.h"
#include "../SITToolForward.h"

UserManageUI::UserManageUI(QWidget* parent)
	: QWidget(parent)
{
	ui.setupUi(this);

	initUI();
	initConnect();
}

UserManageUI::~UserManageUI()
{
}


void UserManageUI::installToolBar(RibbonPage *page)
{
	int groupIndex = 0;

	// 用户管理
	{
		RibbonGroup* group = new RibbonGroup(page, QString::fromLocal8Bit("用户管理"));
		page->insertGroup(groupIndex++, group);

		mp_actionAddUser = new QAction(QString::fromLocal8Bit("新增用户"));
		setMenuAction(mp_actionAddUser, fa::userplus);
		group->addAction(mp_actionAddUser, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionAddUser, group);
		mp_actionAddUser->setChecked(false);
		connect(mp_actionAddUser, &QAction::triggered, this, &UserManageUI::slotActionTriggered);

		mp_actionModifyUser = new QAction(QString::fromLocal8Bit("信息修改"));
		setMenuAction(mp_actionModifyUser, fa::pencilsquareo);
		group->addAction(mp_actionModifyUser, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionModifyUser, group);
		mp_actionModifyUser->setCheckable(true);
		mp_actionModifyUser->setChecked(false);
		connect(mp_actionModifyUser, &QAction::triggered, this, &UserManageUI::slotActionTriggered);

		mp_actionDeleteUser = new QAction(QString::fromLocal8Bit("删除用户"));
		setMenuAction(mp_actionDeleteUser, fa::usertimes);
		group->addAction(mp_actionDeleteUser, Qt::ToolButtonTextUnderIcon);
		setActionControl(mp_actionDeleteUser, group);
		mp_actionDeleteUser->setChecked(false);
		connect(mp_actionDeleteUser, &QAction::triggered, this, &UserManageUI::slotActionTriggered);
	}
}

void UserManageUI::initUI()
{
	initTableView();
	//设置正则表达式（只能输入数字）
	ui.currentPage->setValidator(new QRegExpValidator(QRegExp("[0-9]+$")));
	/* S18：原正则 [A-Za-z0-9]+$ 的引号内末尾多了一个空格。QRegExp 的 $ 恒表示"串尾"，
	   再要求串尾之后跟一个空格 = 永不匹配，密码框一个字都输不进去。
	   本界面此前从未被实例化，所以这个 bug 一直没暴露。改为 [A-Za-z0-9]+，与注释一致。 */
	ui.editPassword->setValidator(new QRegExpValidator(QRegExp("[A-Za-z0-9]+")));
	ui.editPassword->setMaxLength(15);
	/* S18：原用 ":/Resources/fonts/pwd_Look.png" 切换明文，但这两个 png 从未进过 SITTool.qrc
	   （Resources/fonts 下也没有该文件），运行期是一个 20x20 的空白块。
	   改为"编辑时可见、失焦遮蔽"，与 UserDialogUI 一致，不再依赖图标资源。 */
	ui.editPassword->setEchoMode(QLineEdit::PasswordEchoOnEdit);
	ui.label_4->hide();
	ui.editID->hide();

	ui.currentPage->setAlignment(Qt::AlignCenter);
	//设置当前页数
	bool success;
	int count = m_dao.getCount(success);
	if (count > 0)
	{
		m_currentPage = 1;
		ui.currentPage->setText("1");
	}

	initEditPage();

	// S18：图标不存在（见上），直接隐藏这个空白按钮，不留视觉垃圾
	ui.showPwdButton->hide();
}

void UserManageUI::initConnect()
{
	connect(ui.modifyButton, &QPushButton::clicked, this, &UserManageUI::slotButtonClicked);
	connect(ui.pageUp, &QPushButton::clicked, this, &UserManageUI::slotButtonClicked);
	connect(ui.pageDown, &QPushButton::clicked, this, &UserManageUI::slotButtonClicked);
	connect(ui.searchButton, &QPushButton::clicked, this, &UserManageUI::slotButtonClicked);

	connect(ui.currentPage, &QLineEdit::returnPressed, this, &UserManageUI::slotSaveEditinfo);

	connect(ui.userTableView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &UserManageUI::slotGetSelectedItems);
	
	connect(ui.editFilter, &QLineEdit::textChanged, this, &UserManageUI::slotFilterTextChanged);
	connect(ui.editSearch, &QLineEdit::textChanged, this, &UserManageUI::slotFilterTextChanged);

	
}

void UserManageUI::refreshUserInfoList()
{
	m_userList.clear();
	//分页查询数据，每次最多10条
	int  ignoreNumber = 0;
	if (m_currentPage - 1 > 0)
	{
		ignoreNumber = (m_currentPage - 1) * MaxQueryNumber;
	}

	bool success;
	if (m_displayMode == DM_All)
	{
		m_totalCount = m_dao.getCount(success);
	}
	else if (m_displayMode == DM_Search)
	{
		m_totalCount = m_dao.getCount(ui.editSearch->text(), success);
	}
	
	setPageInfo();

	int queryNumber = (m_totalCount - ignoreNumber) > MaxQueryNumber ? MaxQueryNumber : (m_totalCount - ignoreNumber);

	if (m_displayMode == DM_All)
	{
		m_userList = m_dao.list(ignoreNumber, queryNumber, success);
	}
	else if (m_displayMode == DM_Search)
	{
		m_userList = m_dao.searchList(ui.editSearch->text(), ignoreNumber, queryNumber, success);
	}

	QString log;
	if (success)
	{
		log = QString("The user table was parsed successfully.");	
	}
	else
	{
		log = QString("The user table was parsed failured.");
	}
	Log::info(log);
}

QString UserManageUI::getUserPermissionName(UserPermission permission)
{
	QString name;
	/* S13：四级角色（F-02）。数值沿用历史值，见 DataManager.h 的枚举注释。 */
	switch (permission)
	{
	case UP_PlatformDev:
		name = QString::fromLocal8Bit("平台开发人员");
		break;
	case UP_TestDev:
		name = QString::fromLocal8Bit("测试开发人员");
		break;
	case UP_TaskWorker:
		name = QString::fromLocal8Bit("课题人员");
		break;
	case UP_Inspector:
		name = QString::fromLocal8Bit("检验");
		break;
	default:
		break;
	}
	return name;
}


void UserManageUI::setActionControl(QAction * action, RibbonGroup* group)
{
	RibbonControl* control = group->controlByAction(action);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupLarge)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupMedium)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
	control->sizeDefinition(RibbonControlSizeDefinition::GroupSmall)->setImageSize(RibbonControlSizeDefinition::ImageLarge);
}

void UserManageUI::initTableView()
{
	QTableView* tableView = ui.userTableView;

	tableView->horizontalHeader()->setStretchLastSection(true);
	tableView->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

	tableView->setFocusPolicy(Qt::NoFocus);							//无虚线
	tableView->setFrameShape(QFrame::NoFrame);
	tableView->setEditTriggers(QAbstractItemView::NoEditTriggers);
	tableView->setSelectionBehavior(QAbstractItemView::SelectRows);//设置整行选中
	tableView->setAlternatingRowColors(true);						//交替显示颜色

	QHeaderView* view = const_cast<QHeaderView*>(tableView->horizontalHeader());
	QFont font = view->font();	//设置表头文字加粗
	font.setBold(true);
	view->setFont(font);
	view->setStretchLastSection(true); //设置充满表宽度
	view->setSectionResizeMode(QHeaderView::Stretch); //宽度自适应
	view = const_cast<QHeaderView*>(tableView->verticalHeader());
	view->setVisible(false);
	view->setDefaultSectionSize(53); //设置默认行高

	QList<QString> headerList;
	headerList
//		<< QString::fromLocal8Bit("ID")
		<< QString::fromLocal8Bit("姓名")
		<< QString::fromLocal8Bit("性别")
		<< QString::fromLocal8Bit("身份")
		<< QString::fromLocal8Bit("部门");

	mp_tabelModel = new QStandardItemModel();
	mp_tabelModel->setHorizontalHeaderLabels(headerList);
	tableView->setModel(mp_tabelModel);
	updateTable();
}

void UserManageUI::updateTable()
{
	ui.userTableView->clearSelection();
	mp_currentItem = nullptr;

	refreshUserInfoList();

	mp_tabelModel->setRowCount(0);
	for (int i = 0; i < m_userList.size(); ++i)
	{
		addRowToTabel(m_userList[i]);
	}

}

void UserManageUI::addRowToTabel(const UserEntity& userInfo)
{
	QList< QStandardItem*> itemList;
	itemList
//		<< new QStandardItem(QString::number(userInfo.m_id))
		<< new QStandardItem(userInfo.m_name)
		<< new QStandardItem(userInfo.m_gender)
		<< new QStandardItem(getUserPermissionName((UserPermission)userInfo.m_permission))
		<< new QStandardItem(userInfo.m_department);

	for (int i = 0; i < itemList.size(); i++)
	{
		itemList[i]->setTextAlignment(Qt::AlignCenter);
	}

	mp_tabelModel->appendRow(itemList);
}


void UserManageUI::setPageInfo()
{
	int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);
	ui.totalPage->setText(QString::fromLocal8Bit("共%1页").arg(totolPage));
	ui.currentPage->setText(QString::number(m_currentPage));
}

void UserManageUI::initEditPage()
{
	ui.currentPage->setAlignment(Qt::AlignCenter);
	ui.editID->clear();
	ui.editName->clear();
	ui.editPassword->clear();
	ui.comboBoxGender->setCurrentIndex(0);
	ui.comboBoxDepartment->setCurrentIndex(0);

	ui.comboBoxPermission->clear();
	QList<QPair<QString, QVariant>> permissiontList;
	/* S13：四级角色，顺序按权限从高到低 */
	permissiontList << QPair<QString, QVariant>(QString::fromLocal8Bit("平台开发人员"), QVariant(UP_PlatformDev))
		<< QPair<QString, QVariant>(QString::fromLocal8Bit("测试开发人员"), QVariant(UP_TestDev))
		<< QPair<QString, QVariant>(QString::fromLocal8Bit("课题人员"), QVariant(UP_TaskWorker))
		<< QPair<QString, QVariant>(QString::fromLocal8Bit("检验"), QVariant(UP_Inspector));

	for (int i = 0; i < permissiontList.size(); i++)
	{
		ui.comboBoxPermission->addItem(permissiontList[i].first, permissiontList[i].second);
	}

	isEdit = false;
	setEditPageState();
	
}

void UserManageUI::updateEditPage(const UserEntity &info)
{
	ui.editID->setText(QString::number(info.m_id));
	ui.editName->setText(info.m_name);
	ui.editPassword->setText(info.m_password);

	{
		int index = ui.comboBoxDepartment->findText(info.m_department);
		if (index != -1)
		{
			ui.comboBoxDepartment->setCurrentIndex(index);
		}
	}

	{
		int index = ui.comboBoxGender->findText(info.m_gender);
		if (index != -1)
		{
			ui.comboBoxGender->setCurrentIndex(index);
		}
	}
	
	{
		int index = ui.comboBoxPermission->findData(info.m_permission);
		if (index != -1)
		{
			ui.comboBoxPermission->setCurrentIndex(index);
		}
	}

}


void UserManageUI::setEditPageState()
{
	if (isEdit)
	{
		if (!mp_currentItem)
		{
			return;
		}

		int row = mp_currentItem->index().row();
		const UserEntity &info = m_userList[row];

		if (info.m_id == 1 && info.m_name.compare("admin") == 0)
		{
			/* S18：原这里直接 return，控件状态停在上一个人的状态（多半是"全部可编辑"），
			   等于仍然改得掉 admin 的密码与角色 —— 一旦把 admin 改成非平台开发人员，
			   就再也没人进得了权限管理页。按原意（admin 不可改）做成只读。 */
			ui.editName->setEnabled(false);
			ui.editID->setEnabled(false);
			ui.editPassword->setEnabled(false);
			ui.comboBoxDepartment->setEnabled(false);
			ui.comboBoxGender->setEnabled(false);
			ui.comboBoxPermission->setEnabled(false);
			ui.modifyButton->setEnabled(false);
			return;
		}
		
		ui.editName->setEnabled(false);
		ui.editID->setEnabled(false);
		ui.editPassword->setEnabled(true);
		ui.comboBoxDepartment->setEnabled(true);
		ui.comboBoxGender->setEnabled(true);
		ui.comboBoxPermission->setEnabled(true);
		ui.modifyButton->setEnabled(true);
	}
	else
	{
		ui.editID->setEnabled(false);
		ui.editName->setEnabled(false);
		ui.editPassword->setEnabled(false);
		ui.comboBoxDepartment->setEnabled(false);
		ui.comboBoxGender->setEnabled(false);
		ui.comboBoxPermission->setEnabled(false);
		ui.modifyButton->setEnabled(false);
	}
}

void UserManageUI::slotButtonClicked()
{
	QPushButton* button = (QPushButton*)sender();
	if (button == ui.pageUp)
	{
		if (m_currentPage - 1 >= 1)
		{
			m_currentPage--;
			updateTable();
			ui.editFilter->textChanged(ui.editFilter->text());
		}
	}
	else if (button == ui.pageDown)
	{
		int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);

		if (m_currentPage + 1 <= totolPage)
		{
			m_currentPage++;
			updateTable();
			ui.editFilter->textChanged(ui.editFilter->text());
		}
	}
	else if (button == ui.modifyButton)
	{
		if (ui.editPassword->text().isEmpty())
		{
			QMessageBox::warning(NULL, "warn", "The password cannot be empty.");
			return;
		}

		UserEntity info;
		info.m_id = ui.editID->text().toInt();
		info.m_name = ui.editName->text();
		bool success = false;
		bool exist = m_dao.exist(info.m_name, success);
		if (!exist)
		{
			return;
		}

		info.m_password = ui.editPassword->text();
		info.m_permission = ui.comboBoxPermission->currentData().toInt();
		info.m_department = ui.comboBoxDepartment->currentText();
		info.m_gender = ui.comboBoxGender->currentText();

		m_dao.update(info, success);
		if (success)
		{
			updateTable();

			/* S18：列 0 已是「姓名」（ID 列被注释掉了），原来拿 id 与姓名 toInt() 比较恒为 0，
			   selectRow 永远命中不了 —— 改完密码后选中行会丢。改为按 m_userList 里的 id 定位。 */
			int id = ui.editID->text().toInt();
			for (int i = 0; i < m_userList.size(); ++i)
			{
				if (m_userList.at(i).m_id == id)
				{
					ui.userTableView->selectRow(i);
					break;
				}
			}


			QString log = QString("update User %1 info in %2 table success").arg(info.m_name).arg(info.getTableName());
			Log::info(log);
			QMessageBox::information(NULL, "tip", "update user successed.");
		}

	}
	else if (button == ui.searchButton)
	{
		if (ui.editSearch->text().isEmpty())
		{
			return;
		}

		if (m_displayMode == DM_All)
		{
			m_lastPage = m_currentPage;
			m_displayMode = DM_Search;
		}

		ui.editFilter->clear();

		bool success;
		int count = m_dao.getCount(ui.editSearch->text(), success);
		if (count > 0)
		{
			m_currentPage = 1;	
		}
		else
		{
			m_currentPage = 0;
		}

		updateTable();
	}
}

void UserManageUI::slotActionTriggered()
{
	QAction *action = (QAction*)sender();

    if (action == mp_actionAddUser)
    {
		ui.userTableView->clearSelection();
		UserDialogUI userDialog;
		int result = userDialog.exec();
		if (result == QDialog::Accepted) 
		{
			bool success = false;
			bool exist = m_dao.exist(userDialog.m_addUserInfo.m_name, success);
			if (exist)
			{
				return;
			}

			m_dao.add(userDialog.m_addUserInfo, success);
			if (success)
			{
				//显示最后一页
				bool success;

				if (m_displayMode == DM_All)
				{
					m_totalCount = m_dao.getCount(success);
				}
				else if (m_displayMode == DM_Search)
				{
					m_totalCount = m_dao.getCount(ui.editSearch->text(), success);
				}
				int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);
				
				m_currentPage = totolPage;
				updateTable();

				QString log = QString("add User %1 info to  %2 table success").arg(userDialog.m_addUserInfo.m_name).arg(userDialog.m_addUserInfo.getTableName());
				Log::info(log);
				QMessageBox::information(NULL, "tip", "add user successed.");
			}
		}      
    }
    else if (action == mp_actionModifyUser)
    {
		if (isEdit)
		{
			isEdit = false;
		}
		else
		{
			isEdit = true;
		}
		setEditPageState();
    }
    else if (action == mp_actionDeleteUser)
    {
		if (!mp_currentItem)
		{
			return;
		}

		int row = mp_currentItem->index().row();
		UserEntity info = m_userList[row];
		if (info.m_id == 1 && info.m_name.compare("admin") == 0)
		{
			QMessageBox::information(NULL, "tip", QString::fromLocal8Bit("无法删除管理员账户！"));
			return;
		}

		bool success = false;
		bool exist = m_dao.exist(info.m_name, success);
		if (!exist)
		{
			return;
		}

		m_dao.remove(info.m_id, success);
		if (success)
		{
			//显示最后一页
			bool success;
			m_totalCount = m_dao.getCount(success);
			int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);

			if (m_currentPage > totolPage)
			{
				m_currentPage = totolPage;
			}
			updateTable();

			//初始化修改页状态
			mp_actionModifyUser->setChecked(false);
			initEditPage();

			QString log = QString("remove User %1 info in %2 table success").arg(info.m_name).arg(info.getTableName());
			Log::info(log);
			QMessageBox::information(NULL, "tip", "remove user successed.");
		}

    }
}

void UserManageUI::slotSaveEditinfo()
{
	bool success;
	if (m_displayMode == DM_All)
	{
		m_totalCount = m_dao.getCount(success);
	}
	else if (m_displayMode == DM_Search)
	{
		m_totalCount = m_dao.getCount(ui.editSearch->text(), success);
	}

	int skipPage = ui.currentPage->text().toInt();
	int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);

	if (skipPage >= 1  && skipPage <= totolPage)
	{
		m_currentPage = skipPage;
		updateTable();
	}
}

void UserManageUI::slotGetSelectedItems(const QItemSelection &selected, const QItemSelection &deselected)
{

	QItemSelectionModel *selections = ui.userTableView ->selectionModel();
	QModelIndexList indexList = selections->selectedIndexes();

	/* S18：取消选中时 indexList 为空，若沿用上一次的 mp_currentItem，
	   该指针可能已在 updateTable() 的 setRowCount(0) 里失效 → 显式置空并直接返回。 */
	if (indexList.isEmpty())
	{
		mp_currentItem = nullptr;
		return;
	}

	for (int i = 0; i < indexList.size(); ++i)
	{
		QStandardItem *item = mp_tabelModel->itemFromIndex(indexList[i]);
		mp_currentItem = item;
	}

	if (mp_currentItem == nullptr)
	{
		return;
	}

	int row = mp_currentItem->index().row();
	if (row < 0 || row >= m_userList.size())
	{
		return;
	}
	const UserEntity &info = m_userList[row];
	updateEditPage(info);
}

void UserManageUI::slotFilterTextChanged(const QString & text)
{
	QLineEdit* lineEdit = (QLineEdit*)sender();

	if (lineEdit == ui.editSearch)
	{
		if (m_displayMode != DM_Search)
		{
			return;
		}

		if (text.isEmpty())
		{			
			m_displayMode = DM_All;
			m_currentPage = m_lastPage;
			
			ui.editFilter->clear();
			//修正页数
			bool success;
			m_totalCount = m_dao.getCount(success);
			int totolPage = (m_totalCount % MaxQueryNumber == 0) ? (m_totalCount / MaxQueryNumber) : (m_totalCount / MaxQueryNumber + 1);
			if (m_currentPage > totolPage)
			{
				m_currentPage = totolPage;
			}
			updateTable();
		}
	}
	else if (lineEdit == ui.editFilter)
	{
		if (text.isEmpty())
		{
			for (int i = 0; i < mp_tabelModel->rowCount(); ++i)
			{
				ui.userTableView->showRow(i);
			}
		}
		else
		{
			for (int i = 0; i < m_userList.size(); ++i)
			{
				bool isExist = false;
				if (QString::number(m_userList[i].m_id).contains(text))
				{
					isExist = true;
				}
				else if (m_userList[i].m_name.contains(text))
				{
					isExist = true;
				}
				else if (m_userList[i].m_gender.contains(text))
				{
					isExist = true;
				}
				else if (m_userList[i].m_department.contains(text))
				{
					isExist = true;

				}
				else if (getUserPermissionName((UserPermission)m_userList[i].m_permission).contains(text))
				{
					isExist = true;
				}

				if (isExist)
				{
					ui.userTableView->showRow(i);
				}
				else
				{
					ui.userTableView->hideRow(i);
				}
			}
		}
	}


}

bool UserManageUI::eventFilter(QObject * obj, QEvent * event)
{
	switch (event->type()) 
	{
	case QEvent::HoverEnter: // 按钮进入
		if (obj == ui.showPwdButton)
		{
			ui.showPwdButton->setIcon(QIcon(":/Resources/fonts/pwd_Look.png"));
			ui.editPassword->setEchoMode(QLineEdit::Normal);
		}
		break;
	case QEvent::HoverLeave:// 按钮离开，恢复默认
		if (obj == ui.showPwdButton)
		{
			ui.showPwdButton->setIcon(QIcon(":/Resources/fonts/pwd_NotLook.png"));
			ui.editPassword->setEchoMode(QLineEdit::Password);
		}
		break;
	default:
		break;
	}
	return QWidget::eventFilter(obj, event);

}
