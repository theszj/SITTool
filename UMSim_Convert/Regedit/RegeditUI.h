#pragma once
#include <QDialog>
#include "ui_regeditui.h"
#include "UMSimConvertForward.h"
#include "StyleTools.h"
#include "UMSimConvertTools.h"
#include "APITools.h"

class RegeditUI : public QDialog {
	Q_OBJECT

public:
	RegeditUI(QWidget * parent = Q_NULLPTR);
	~RegeditUI();

	public slots:
	void slotButtonClicked();
	void slotLineEditTextChanged(const QString &text);

private:
	Ui::RegeditUI ui;

	void initUI();
	void initConnects();
};
