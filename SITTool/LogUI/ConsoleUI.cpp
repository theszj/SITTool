#include "ConsoleUI.h"

ConsoleUI::ConsoleUI(QWidget *parent)
	: QFrame(parent)
{
	ui.setupUi(this);
	setFrameShape(QFrame::NoFrame);
	initText();
	initActions();
	initToolButton();

	initConnects();
}

ConsoleUI::~ConsoleUI()
{

}

void ConsoleUI::setTitleName(const QString &text)
{
	ui.titleNameLabel->setText(text);
}

void ConsoleUI::slotToolButtoClicked()
{
	QToolButton *toolButton = (QToolButton*)sender();
	if (toolButton == ui.wrapLine)
	{
		m_wrapLine = !m_wrapLine;	
		if (m_wrapLine)
		{
			ui.text->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
		}
		else
		{
			ui.text->setWordWrapMode(QTextOption::NoWrap);
		}
		updateWrapLineToolButton();
	}
	/*else if (toolButton == ui.clear)
	{
		ui.text->clear();
	}*/
}

void ConsoleUI::slotActionTriggered()
{
	QAction *action = (QAction*)sender();
	if (action == mp_actionSelectAll)
	{
		ui.text->selectAll();
	}
	else if (action == mp_actionCopy)
	{
		ui.text->copy();
	}
	else if (action == mp_actionClear)
	{
		QMessageBox box;
		box.setWindowTitle(QString::fromLocal8Bit("提示"));
		box.setText(QString::fromLocal8Bit("是否清除控制台?"));
		box.addButton(QString::fromLocal8Bit("确定"), QMessageBox::AcceptRole);
		box.addButton(QString::fromLocal8Bit("取消"), QMessageBox::RejectRole);
		int ret = box.exec();
		if (ret != 0)
		{
			return;
		}

		ui.text->clear();
	}
	else if (action == mp_actionSaveToFile)
	{
		QString currentTime = QDateTime::currentDateTime().toString("yyyy_MM_dd_hh_mm_ss");
		QString logFile = QString("%1/logFile_%2.txt").arg(ApplicationTools::getLogPath()).arg(currentTime);

		FileTools::writeTextFile(logFile, ui.text->toPlainText());
	}
}

void ConsoleUI::slotTextContextMenu(const QPoint &pos)
{
	QMenu menu;
	
	menu.addAction(mp_actionSelectAll);
	menu.addAction(mp_actionCopy);
	menu.addSeparator();
	menu.addAction(mp_actionClear);

	if (ui.text->toPlainText().isEmpty())
	{
		mp_actionSelectAll->setEnabled(false);
		mp_actionClear->setEnabled(false);
	}
	else
	{
		mp_actionSelectAll->setEnabled(true);
		mp_actionClear->setEnabled(true);
	}

	if (ui.text->textCursor().selectedText().isEmpty())
	{
		mp_actionCopy->setEnabled(false);
	}
	else
	{
		mp_actionCopy->setEnabled(true);
	}

	menu.exec(QCursor::pos());
}

void ConsoleUI::initConnects()
{
	connect(ui.wrapLine, &QToolButton::clicked, this, &ConsoleUI::slotToolButtoClicked);
	connect(ui.clear, &QToolButton::clicked, this, &ConsoleUI::slotToolButtoClicked);
}

void ConsoleUI::initToolButton()
{
	m_wrapLine = false;
	updateWrapLineToolButton();

	ui.clear->setDefaultAction(mp_actionClear);
	ui.wrapLine->hide();

	ui.save->setDefaultAction(mp_actionSaveToFile);
}

void ConsoleUI::initText()
{
	ui.text->setWordWrapMode(QTextOption::NoWrap);
	ui.text->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(ui.text, &QTextBrowser::customContextMenuRequested, this, &ConsoleUI::slotTextContextMenu);
}

void ConsoleUI::updateWrapLineToolButton()
{	
	QIcon iconName = getLocalIcon("wrap");
	QString tipText = QString::fromLocal8Bit("自动换行");
	if (m_wrapLine)
	{
		iconName = getLocalIcon("unwrap"); 
		tipText = QString::fromLocal8Bit("取消自动换行");
	}

	ui.wrapLine->setIcon(iconName);
	ui.wrapLine->setToolTip(tipText);
}

void ConsoleUI::appendText(const QString &text, TextType type)
{
	QList<QString> colorTextList;
	if (text.contains("\n"))
	{
		colorTextList = text.split("\n");
	}
	else
	{
		colorTextList << text;
	}
	
	for (int i = 0; i < colorTextList.size(); i++)
	{
		QString colorText = colorTextList[i];

		if (type == TT_Warn)
		{
			colorText = QString("<font color=#faa755>%1</font>").arg(colorText);
		}
		else if (type == TT_Error)
		{
			colorText = QString("<font color=red>%1</font>").arg(colorText);
		}
		else
		{
			colorText = QString("<font color=black>%1</font>").arg(colorText);
		}
		ui.text->append(colorText);
	}

	//光标移动至底部
	ui.text->moveCursor(ui.text->textCursor().End);
}

void ConsoleUI::setActionInfo(QAction *action, fa::icon icon)
{
	QVariantMap options;
	options.insert("color", IconActionDefaultColor);
	options.insert("color-active", IconActionActiveColor);
	options.insert("color-disabled", IconActionDisableColor);

	action->setIcon(gp_awesomeFont->icon(icon, options));
}

void ConsoleUI::initActions()
{
	mp_actionSelectAll = new QAction(this);
	mp_actionSelectAll->setText(QString::fromLocal8Bit("选择所有"));	
	setActionInfo(mp_actionSelectAll, fa::sendo);
	connect(mp_actionSelectAll, &QAction::triggered, this, &ConsoleUI::slotActionTriggered);

	mp_actionCopy = new QAction(this);
	mp_actionCopy->setText(QString::fromLocal8Bit("复制"));
	setActionInfo(mp_actionCopy, fa::copy);
	connect(mp_actionCopy, &QAction::triggered, this, &ConsoleUI::slotActionTriggered);

	mp_actionClear = new QAction(this);
	mp_actionClear->setText(QString::fromLocal8Bit("清空"));
	setActionInfo(mp_actionClear, fa::trash);
	connect(mp_actionClear, &QAction::triggered, this, &ConsoleUI::slotActionTriggered);

	mp_actionSaveToFile = new QAction(this);
	mp_actionSaveToFile->setText(QString::fromLocal8Bit("保存文档"));
	setActionInfo(mp_actionSaveToFile, fa::save);
	connect(mp_actionSaveToFile, &QAction::triggered, this, &ConsoleUI::slotActionTriggered);
}
