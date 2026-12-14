#include <QApplication>
#include <QDesktopWidget>
#include <QMessageBox>

#include <QtnRibbonDef.h>

#include "RibbonWindow.h"

#define Font_Default        "System Default"
#define Font_Normal         "Normal"
#define Font_Large          "Large"
#define Font_ExLarge        "Extra Large"
#define DPI_100_percent     "DPI 100%"

RibbonWindow::RibbonWindow(QWidget* parent)
    : Qtitan::RibbonMainWindow(parent)
    , mp_ribbonStyle(qobject_cast<Qtitan::RibbonStyle*>(qApp->style()))
{
    RibbonToolTip::setWrapMode(RibbonToolTip::NativeWrap);
	move(QPoint(100, 50));
	QRect geom = QApplication::desktop()->availableGeometry();
	this->resize(4 * geom.width() / 5, 9 * geom.height() / 10);

	// Options
    //createOptions();

	ribbonBar()->setFrameThemeEnabled(true);
	mp_ribbonStyle = qobject_cast<Qtitan::RibbonStyle*>(qApp->style());
	mp_ribbonStyle->setTheme(OfficeStyle::Office2016Colorful);
	
	// about
	mp_actionAbout = ribbonBar()->addAction(QIcon(":/RibbonWindow/res/about.png"), tr("About"), Qt::ToolButtonIconOnly);
	mp_actionAbout->setToolTip(tr("Display about information."));
    connect(mp_actionAbout, &QAction::triggered, this, &RibbonWindow::slotAbout);

	// min
    mp_actionRibbonMinimize = ribbonBar()->addAction(QIcon(":/RibbonWindow/res/ribbonMinimize.png"), tr("Minimize the Ribbon"), Qt::ToolButtonIconOnly);
	mp_actionRibbonMinimize->setStatusTip(tr("Show only the tab names on the Ribbon"));
	mp_actionRibbonMinimize->setShortcut(tr("Ctrl+F1"));
	connect(mp_actionRibbonMinimize, &QAction::triggered, this, &RibbonWindow::slotMaximizeToggle);
    connect(ribbonBar(), &RibbonBar::minimizationChanged, this, &RibbonWindow::slotMinimizationChanged);

	/*mp_actionRibbonMinimizeMenu = new QAction(tr("Minimize the Ribbon"), this);
	mp_actionRibbonMinimizeMenu->setCheckable(true);
	connect(mp_actionRibbonMinimizeMenu, &QAction::triggered, this, &RibbonWindow::slotMaximizeToggle);
	connect(ribbonBar()->quickAccessBar(), &RibbonQuickAccessBar::showCustomizeMenu, this, &RibbonWindow::showQuickAccessCustomizeMenu);
	connect(ribbonBar(), &RibbonBar::showRibbonContextMenu, this, &RibbonWindow::showRibbonContextMenu);
	updateActionsTheme();*/
}

void RibbonWindow::createOptions()
{
	/*
		Office2007Blue,
		Office2007Black,
		Office2007Silver,
		Office2007Aqua,
		Windows7Scenic,
		Office2010Silver,
		Office2010Blue,
		Office2010Black,
		Office2013White,
		Office2013Gray,
		Office2013Dark,
		Office2016Colorful,
		Office2016White,
		Office2016DarkGray,
		Office2016Black,
	*/
    Qtitan::RibbonStyle::Theme themeId = Qtitan::RibbonStyle::Office2007Blue;
	if (mp_ribbonStyle)
	{
		themeId = mp_ribbonStyle->getTheme();
	}

	mp_menuOptions = ribbonBar()->addMenu(tr("Options"));

	// Style Menu
	{
		mp_styleActionGroup = new QActionGroup(this);

		QMenu* menuStyle = mp_menuOptions->addMenu(tr("Style"));

		// Office 2007
		QMenu* menuStyle2007 = menuStyle->addMenu(tr("Office 2007"));
		QAction* actionBlue = menuStyle2007->addAction(tr("Blue"));
		actionBlue->setCheckable(true);
		actionBlue->setChecked(themeId == RibbonStyle::Office2007Blue);
		actionBlue->setObjectName("Office2007Blue");

		QAction* actionBlack = menuStyle2007->addAction(tr("Black"));
		actionBlack->setObjectName("Office2007Black");
		actionBlack->setCheckable(true);
		actionBlack->setChecked(themeId == RibbonStyle::Office2007Black);

		QAction* actionSilver = menuStyle2007->addAction(tr("Silver"));
		actionSilver->setObjectName("Office2007Silver");
		actionSilver->setCheckable(true);
		actionSilver->setChecked(themeId == RibbonStyle::Office2007Silver);

		QAction* actionAqua = menuStyle2007->addAction(tr("Aqua"));
		actionAqua->setObjectName("Office2007Aqua");
		actionAqua->setCheckable(true);
		actionAqua->setChecked(themeId == RibbonStyle::Office2007Aqua);

		// separator
		menuStyle->addSeparator();

		// Windows 7 Scenic
		QAction* actionScenic = menuStyle->addAction(tr("Windows 7 Scenic"));
		actionScenic->setObjectName("Windows7Scenic");
		actionScenic->setCheckable(true);
		actionScenic->setChecked(themeId == RibbonStyle::Windows7Scenic);

		// separator
		menuStyle->addSeparator();

		// Office 2010
		QMenu* menuStyle2010 = menuStyle->addMenu(tr("Office 2010"));
		QAction* action2010Blue = menuStyle2010->addAction(tr("Blue"));
		action2010Blue->setObjectName("Office2010Blue");
		action2010Blue->setCheckable(true);
		action2010Blue->setChecked(themeId == RibbonStyle::Office2010Blue);

		QAction* action2010Silver = menuStyle2010->addAction(tr("Silver"));
		action2010Silver->setObjectName("Office2010Silver");
		action2010Silver->setCheckable(true);
		action2010Silver->setChecked(themeId == RibbonStyle::Office2010Silver);

		QAction* action2010Black = menuStyle2010->addAction(tr("Black"));
		action2010Black->setObjectName("Office2010Black");
		action2010Black->setCheckable(true);
		action2010Black->setChecked(themeId == RibbonStyle::Office2010Black);
	
		// separator
		menuStyle->addSeparator();

		// Office 2003
		QMenu* menuStyle2013 = menuStyle->addMenu(tr("Office 2013"));
		QAction* action2013White = menuStyle2013->addAction(tr("White"));
		action2013White->setObjectName("Office2013White");
		action2013White->setCheckable(true);
		action2013White->setChecked(themeId == RibbonStyle::Office2013White);

		QAction* action2013Gray = menuStyle2013->addAction(tr("Light Gray"));
		action2013Gray->setObjectName("Office2013Gray");
		action2013Gray->setCheckable(true);
		action2013Gray->setChecked(themeId == RibbonStyle::Office2013Gray);
		menuStyle->addMenu(menuStyle2013);

		QAction* action2013Dark = menuStyle2013->addAction(tr("Dark Gray"));
		action2013Dark->setObjectName("Office2013Dark");
		action2013Dark->setCheckable(true);
		action2013Dark->setChecked(themeId == RibbonStyle::Office2013Dark);

		menuStyle->addSeparator();

		// Office 2016
		QMenu* menuStyle2016 = menuStyle->addMenu(tr("Office 2016"));
		QAction* action2016Colorful = menuStyle2016->addAction(tr("Colorful"));
		action2016Colorful->setObjectName("Office2016Colorful");
		action2016Colorful->setCheckable(true);
		action2016Colorful->setChecked(themeId == RibbonStyle::Office2016Colorful);

		QAction* action2016White = menuStyle2016->addAction(tr("White"));
		action2016White->setObjectName("Office2016White");
		action2016White->setCheckable(true);
		action2016White->setChecked(themeId == RibbonStyle::Office2016White);

		QAction* action2016DarkGray = menuStyle2016->addAction(tr("Dark Gray"));
		action2016DarkGray->setObjectName("Office2016DarkGray");
		action2016DarkGray->setCheckable(true);

		QAction* action2016Black = menuStyle2016->addAction(tr("Black"));
		action2016Black->setObjectName("Office2016Black");
		action2016Black->setCheckable(true);

		mp_styleActionGroup->addAction(actionBlue);
		mp_styleActionGroup->addAction(actionBlack);
		mp_styleActionGroup->addAction(actionSilver);
		mp_styleActionGroup->addAction(actionAqua);
		mp_styleActionGroup->addAction(actionScenic);
		mp_styleActionGroup->addAction(action2010Blue);
		mp_styleActionGroup->addAction(action2010Silver);
		mp_styleActionGroup->addAction(action2010Black);
		mp_styleActionGroup->addAction(action2013White);
		mp_styleActionGroup->addAction(action2013Gray);
		mp_styleActionGroup->addAction(action2013Dark);
		mp_styleActionGroup->addAction(action2016Colorful);
		mp_styleActionGroup->addAction(action2016White);
		mp_styleActionGroup->addAction(action2016DarkGray);
		mp_styleActionGroup->addAction(action2016Black);
	}
	
    connect(mp_styleActionGroup, &QActionGroup::triggered, this, &RibbonWindow::slotOptionsThemeActionTriggered);

	mp_menuOptions->addSeparator();

	// Animation
    QAction* actionAnimation = mp_menuOptions->addAction(tr("Animation"));
    actionAnimation->setCheckable(true);
    actionAnimation->setChecked(true);
    connect(actionAnimation, &QAction::triggered, this, &RibbonWindow::slotIncludingAnimation);

	mp_menuOptions->addSeparator();

	// title groups visible
    QAction* actionTitleGroupsVisible = mp_menuOptions->addAction(tr("Title Groups Visible"));
    actionTitleGroupsVisible ->setCheckable(true);
    actionTitleGroupsVisible ->setChecked(true);
    connect(actionTitleGroupsVisible , &QAction::triggered, this, &RibbonWindow::slotSetTitleGroupsVisible);

#ifdef Q_OS_WIN
    QAction* actionFrameTheme = mp_menuOptions->addAction(tr("Frame Theme"));
    actionFrameTheme->setCheckable(true);
    actionFrameTheme->setChecked(true);
    connect(actionFrameTheme, &QAction::triggered, this, &RibbonWindow::slotFrameTheme);
#endif // Q_WIN

	mp_menuOptions->addSeparator();

	// Font menu
	{
		QActionGroup *actionGroup = new QActionGroup(this);
		QMenu* menuFont = mp_menuOptions->addMenu(tr("Font"));		

		mp_actionFontDefault = menuFont->addAction(Font_Default);
		mp_actionFontDefault->setCheckable(true);
		mp_actionFontDefault->setChecked(true);
		mp_actionFontDefault->setObjectName(Font_Default);

		menuFont->addSeparator();

		mp_actionFontNormal = menuFont->addAction(Font_Normal);
		mp_actionFontNormal->setCheckable(true);
		mp_actionFontNormal->setObjectName(Font_Normal);

		mp_actionFontLarge = menuFont->addAction(Font_Large);
		mp_actionFontLarge->setCheckable(true);
		mp_actionFontLarge->setObjectName(Font_Large);

		mp_actionFontExLarge = menuFont->addAction(Font_ExLarge);
		mp_actionFontExLarge->setCheckable(true);
		mp_actionFontExLarge->setObjectName(Font_ExLarge);

		actionGroup->addAction(mp_actionFontDefault);
		actionGroup->addAction(mp_actionFontNormal);
		actionGroup->addAction(mp_actionFontLarge);
		actionGroup->addAction(mp_actionFontExLarge);

		connect(actionGroup, &QActionGroup::triggered, this, &RibbonWindow::slotOptionsFont);

		menuFont->addSeparator();

		QAction* actionDPI_100_percent = menuFont->addAction(tr("DPI Aware (new)"));
		actionDPI_100_percent->setObjectName(DPI_100_percent);
		actionDPI_100_percent->setCheckable(true);
		actionDPI_100_percent->setChecked(mp_ribbonStyle->isDPIAware());
		connect(actionDPI_100_percent, &QAction::toggled, this, &RibbonWindow::slotSetDPIToggled);
	}
   
    QAction* actionNativeScrollBars = mp_menuOptions->addAction(tr("Native Scroll Bars (new)"));
    actionNativeScrollBars->setCheckable(true);
#ifdef Q_OS_MAC
    m_ribbonStyle->setScrollBarsIgnored(true);
#endif
    actionNativeScrollBars->setChecked(mp_ribbonStyle->isScrollBarsIgnored());
    connect(actionNativeScrollBars, &QAction::toggled, this, &RibbonWindow::slotSetNativeScrollBarsToggled);

    QAction* actionNativeDialogs = mp_menuOptions->addAction(tr("Native Dialogs"));
    actionNativeDialogs->setCheckable(true);
    actionNativeDialogs->setChecked(mp_ribbonStyle->isDialogsIgnored());
    connect(actionNativeDialogs, &QAction::toggled, this, &RibbonWindow::slotSetNativeDialogsToggled);
}

void RibbonWindow::createRibbonBarPosActions()
{
	mp_actionShowBelowRibbon = new QAction(tr("Show Below the Ribbon"), this);
	mp_actionShowAboveRibbon = new QAction(tr("Show Above the Ribbon"), this);
	connect(mp_actionShowBelowRibbon, &QAction::triggered, this, &RibbonWindow::switchQuickAccessBarPosition);
	connect(mp_actionShowAboveRibbon, &QAction::triggered, this, &RibbonWindow::switchQuickAccessBarPosition);
}

void RibbonWindow::slotAbout()
{
	QMessageBox *msgBox = new QMessageBox(this);
	msgBox->setWindowIcon(QIcon(":/RibbonWindow/res/aboutDark.png"));
	QString title = QString::fromLocal8Bit("关于软件");
	QString text = QString::fromLocal8Bit("飞行控制系统集成验证测试设备");
	QString infoText = QString::fromLocal8Bit("飞行控制系统集成验证测试设备 V1.0\n成都蒲莱科技有限公司");

	QPixmap pm(":/UI/Resources/UI/icon.png");
	pm = pm.scaled(32, 32);
	if (!pm.isNull())
	{
		msgBox->setIconPixmap(pm);
	}
	
	msgBox->setAttribute(Qt::WA_DeleteOnClose);
	msgBox->setWindowTitle(title);
	msgBox->setText(text);
	msgBox->setInformativeText(infoText);
	msgBox->exec();
}

void RibbonWindow::slotOptionsThemeActionTriggered(QAction* action)
{
    Qtitan::RibbonStyle::Theme themeId = Qtitan::RibbonStyle::Office2007Blue;
    if (action->objectName() == "Office2007Black")
        themeId = RibbonStyle::Office2007Black;
    else if (action->objectName() == "Office2007Silver")
        themeId = RibbonStyle::Office2007Silver;
    else if (action->objectName() == "Office2007Aqua")
        themeId = RibbonStyle::Office2007Aqua;
    else if (action->objectName() == "Windows7Scenic")
        themeId = OfficeStyle::Windows7Scenic;
    else if (action->objectName() == "Office2010Blue")
        themeId = OfficeStyle::Office2010Blue;
    else if (action->objectName() == "Office2010Silver")
        themeId = OfficeStyle::Office2010Silver;
    else if (action->objectName() == "Office2010Black")
        themeId = OfficeStyle::Office2010Black;
    else if (action->objectName() == "Office2013White")
        themeId = OfficeStyle::Office2013White;
    else if (action->objectName() == "Office2013Gray")
        themeId = OfficeStyle::Office2013Gray;
    else if (action->objectName() == "Office2013Dark")
        themeId = OfficeStyle::Office2013Dark;
    else if (action->objectName() == "Office2016Colorful")
        themeId = OfficeStyle::Office2016Colorful;
    else if (action->objectName() == "Office2016White")
        themeId = OfficeStyle::Office2016White;
    else if (action->objectName() == "Office2016DarkGray")
        themeId = OfficeStyle::Office2016DarkGray;
    else if (action->objectName() == "Office2016Black")
        themeId = OfficeStyle::Office2016Black;

    setStyleTheme(themeId);
}

RibbonStyle::Theme RibbonWindow::styleTheme() const
{
    if (mp_ribbonStyle == Q_NULL)
    {
        Q_ASSERT(false);
        return (RibbonStyle::Theme)-1;
    }
    return mp_ribbonStyle->getTheme();
}

void RibbonWindow::setStyleTheme(RibbonStyle::Theme themeId)
{
    if (mp_ribbonStyle == Q_NULL)
    {
        Q_ASSERT(false);
        return;
    }
    setButtonStyleTheme(themeId);
	mp_ribbonStyle->setTheme(themeId);
    updateActionsTheme();
}

void RibbonWindow::setButtonStyleTheme(RibbonStyle::Theme themeId)
{
    if (QToolButton* button = ribbonBar()->getSystemButton())
    {
        if (themeId == OfficeStyle::Windows7Scenic   || 
            themeId == OfficeStyle::Office2010Blue   ||
            themeId == OfficeStyle::Office2010Silver ||
            themeId == OfficeStyle::Office2010Black  ||
            themeId == OfficeStyle::Office2013White  ||
            themeId == OfficeStyle::Office2013Gray   ||
            themeId == OfficeStyle::Office2013Dark   ||
            themeId == OfficeStyle::Office2016Colorful ||
            themeId == OfficeStyle::Office2016White  ||
            themeId == OfficeStyle::Office2016DarkGray ||
            themeId == OfficeStyle::Office2016Black)
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        else
            button->setToolButtonStyle(Qt::ToolButtonFollowStyle);
    }
}

void RibbonWindow::updateActionsTheme()
{
    OfficeStyle::Theme theme = mp_ribbonStyle->getTheme();

    QString strTheme = "Office2007Blue";
    if (theme == OfficeStyle::Office2007Black)
        strTheme = "Office2007Black";
    else if (theme == OfficeStyle::Office2007Silver)
        strTheme = "Office2007Silver";
    else if (theme == OfficeStyle::Office2007Aqua)
        strTheme = "Office2007Aqua";
    else if (theme == OfficeStyle::Windows7Scenic)
        strTheme = "Windows7Scenic";
    else if (theme == OfficeStyle::Office2010Silver)
        strTheme = "Office2010Silver";
    else if (theme == OfficeStyle::Office2010Blue)
        strTheme = "Office2010Blue";
    else if (theme == OfficeStyle::Office2010Black)
        strTheme = "Office2010Black";
    else if (theme == OfficeStyle::Office2013White)
        strTheme = "Office2013White";
    else if (theme == OfficeStyle::Office2013Gray)
        strTheme = "Office2013Gray";
    else if (theme == OfficeStyle::Office2013Dark)
        strTheme = "Office2013Dark";
    else if (theme == OfficeStyle::Office2016Colorful)
        strTheme = "Office2016Colorful";
    else if (theme == OfficeStyle::Office2016White)
        strTheme = "Office2016White";
    else if (theme == OfficeStyle::Office2016DarkGray)
        strTheme = "Office2016DarkGray";
    else if (theme == OfficeStyle::Office2016Black)
        strTheme = "Office2016Black";

    QList<QAction*> list = mp_styleActionGroup->actions();
	for (int i = 0, count = list.count(); count > i; i++)
	{
		list[i]->setChecked(list[i]->objectName() == strTheme);
	}        
}

void RibbonWindow::slotIncludingAnimation(bool checked)
{
	if (Qtitan::OfficeStyle* style = qobject_cast<Qtitan::OfficeStyle*>(qApp->style()))
	{
		style->setAnimationEnabled(checked);
	}        
}

void RibbonWindow::slotSetTitleGroupsVisible(bool checked)
{
    ribbonBar()->setTitleGroupsVisible(checked);
}

void RibbonWindow::slotMaximizeToggle()
{
    ribbonBar()->setMinimized(!ribbonBar()->isMinimized());
}

void RibbonWindow::slotMinimizationChanged(bool minimized)
{
    mp_actionRibbonMinimize->setChecked(minimized);
    //mp_actionRibbonMinimizeMenu->setChecked(minimized);
    mp_actionRibbonMinimize->setIcon(minimized ? QIcon(":/RibbonWindow/res/ribbonMaximize.png") :  
        QIcon(":/RibbonWindow/res/ribbonMinimize.png"));
}

void RibbonWindow::slotOptionsFont(QAction* action)
{
    QFont fnt = mp_ribbonStyle->font(ribbonBar());
    int psz = fnt.pointSize();

	if (action == mp_actionFontNormal)
	{
		fnt.setPointSize(psz);
	}        
	else if (action == mp_actionFontLarge)
	{
		fnt.setPointSize(psz + 3);
	}        
	else if (action == mp_actionFontExLarge)
	{
		fnt.setPointSize(psz + 5);
	}        

    ribbonBar()->setFont(fnt);
}

void RibbonWindow::slotSetDPIToggled(bool on)
{
    mp_ribbonStyle->setDPIAware(on);

    QAction* actChecked = mp_actionFontDefault;
	if (mp_actionFontNormal->isChecked())
	{
		actChecked = mp_actionFontNormal;
	}        
	if (mp_actionFontLarge->isChecked())
	{
		actChecked = mp_actionFontLarge;
	}
	if (mp_actionFontExLarge->isChecked())
	{
		actChecked = mp_actionFontExLarge;
	}

    slotOptionsFont(actChecked);
}

void RibbonWindow::slotSetNativeScrollBarsToggled(bool on)
{
    mp_ribbonStyle->setScrollBarsIgnored(on);
}

void RibbonWindow::slotSetNativeDialogsToggled(bool on)
{
	mp_ribbonStyle->setDialogsIgnored(on);
}

void RibbonWindow::showQuickAccessCustomizeMenu(QMenu* menu)
{
    menu->addSeparator()->setText(tr("Common Customization"));
    menu->addAction(ribbonBar()->quickAccessBarPosition() == RibbonBar::QATopPosition ? mp_actionShowBelowRibbon : mp_actionShowAboveRibbon);
    menu->addSeparator();
    //menu->addAction(mp_actionRibbonMinimizeMenu);
}

void RibbonWindow::switchQuickAccessBarPosition()
{
    ribbonBar()->setQuickAccessBarPosition(ribbonBar()->quickAccessBarPosition() == RibbonBar::QATopPosition ? 
        RibbonBar::QABottomPosition : RibbonBar::QATopPosition);
}

void RibbonWindow::showRibbonContextMenu(QMenu* menu, QContextMenuEvent* event)
{
    Q_UNUSED(menu)
    event->setAccepted(false);
}

#ifdef Q_OS_WIN
void RibbonWindow::slotFrameTheme(bool checked)
{
    ribbonBar()->setFrameThemeEnabled(checked);
}
#endif // Q_WIN

