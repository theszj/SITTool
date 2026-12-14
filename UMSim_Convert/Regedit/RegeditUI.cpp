#include "RegeditUI.h"

RegeditUI::RegeditUI(QWidget * parent)
	: QDialog(parent)
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

RegeditUI::~RegeditUI()
{

}

void RegeditUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.generatedButton)
	{
		QString serialNum = ui.serialNumLineEdit->text();
		QString registerNum = getRegisterNumber(serialNum);

		ui.registerNumLineEdit->setText(registerNum);
	}
	else if (button == ui.cancelButton)
	{
		reject();
	}
}

void RegeditUI::slotLineEditTextChanged(const QString &text)
{
	QLineEdit *lineEdit = (QLineEdit*)sender();
	if (lineEdit == ui.serialNumLineEdit)
	{
		if (text.isEmpty())
		{
			ui.generatedButton->setEnabled(false);
		}
		else
		{
			ui.generatedButton->setEnabled(true);
		}
	}
}

void RegeditUI::initUI()
{
	// 设置应用程序名称、图标
	QVariantMap options;
	options.insert("color", AppIconColor);
	setWindowIcon(gp_awesomeFont->icon("registered", options));

	ui.generatedButton->setEnabled(false);
}

void RegeditUI::initConnects()
{
	connect(ui.generatedButton, &QPushButton::clicked, this, &RegeditUI::slotButtonClicked);
	connect(ui.cancelButton, &QPushButton::clicked, this, &RegeditUI::slotButtonClicked);

	connect(ui.serialNumLineEdit, &QLineEdit::textChanged, this, &RegeditUI::slotLineEditTextChanged);
}
