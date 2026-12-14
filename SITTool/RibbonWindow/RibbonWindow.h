#pragma once

#include "QtitanRibbon.h"

/* 
	RibbonWindow 
*/
class RibbonWindow : public Qtitan::RibbonMainWindow
{
  Q_OBJECT
public:
    explicit RibbonWindow(QWidget* parent = Q_NULL);

	QAction* getActionAbout() { return mp_actionAbout; }

protected Q_SLOTS:
    virtual void slotAbout();
    virtual void slotOptionsThemeActionTriggered(QAction*);
	void slotIncludingAnimation(bool);
	void slotSetTitleGroupsVisible(bool);

	void slotOptionsFont(QAction* action);
	void slotSetDPIToggled(bool);
 
    void slotMaximizeToggle();
    void slotMinimizationChanged(bool minimized);    
   
    void slotSetNativeScrollBarsToggled(bool);
    void slotSetNativeDialogsToggled(bool);

    void showQuickAccessCustomizeMenu(QMenu* menu);
    void switchQuickAccessBarPosition();
    virtual void showRibbonContextMenu(QMenu* menu, QContextMenuEvent* event);

#ifdef Q_OS_WIN
    void slotFrameTheme(bool);
#endif // Q_OS_WIN

protected:
    RibbonStyle::Theme styleTheme() const;
    void setStyleTheme(RibbonStyle::Theme themeId);
    void setButtonStyleTheme(RibbonStyle::Theme themeId);
    virtual void updateActionsTheme();

protected:
    QMenu* mp_menuOptions;
    QActionGroup* mp_styleActionGroup;
	
	QAction *mp_actionFontDefault;
	QAction *mp_actionFontNormal;
	QAction *mp_actionFontLarge;
	QAction *mp_actionFontExLarge;

    QAction* mp_actionRibbonMinimize;
    QAction* mp_actionRibbonMinimizeMenu;

	// ribbon pos
    QAction* mp_actionShowBelowRibbon;
    QAction* mp_actionShowAboveRibbon;

    Qtitan::RibbonStyle* mp_ribbonStyle;

	QAction* mp_actionAbout;

private:
	void createOptions();
	void createRibbonBarPosActions();

    Q_DISABLE_COPY(RibbonWindow)
};

