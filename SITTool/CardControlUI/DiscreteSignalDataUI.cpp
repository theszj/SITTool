#include "DiscreteSignalDataUI.h"
#include "BaseWidgetUI.h"
#include "Lib/Art_DAQ.h"

DiscreteSignalDataUI::DiscreteSignalDataUI(QWidget * parent)
	:  QFrame(parent)
{
	ui.setupUi(this);

	initUI();
	initConnects();
}

DiscreteSignalDataUI::~DiscreteSignalDataUI() 
{

}

void DiscreteSignalDataUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();
	if (button == ui.set)
	{
		uInt8 data[8] = { 0,0,0,0,0,0,0,0 };
		for (int i = 0; i < mp_discreteUIList.size(); i++)
		{
			data[i % 8] = mp_discreteUIList.at(i)->getStatus();

			if ((i + 1) % 8 == 0) 
			{
				TaskHandle  taskHandle = 0;
				if (ArtDAQ_CreateTask("", &taskHandle) < 0)
				{
					Log::info(QString::fromLocal8Bit("创建Task任务失败"));
					//char        errBuff[2048] = { '\0' };
					//ArtDAQ_GetExtendedErrorInfo(errBuff, 2048);
				}
				if (ArtDAQ_CreateDOChan(taskHandle, QString("Dev1/port%1/line0:7").arg(i / 8 + 4).toLatin1(), "", ArtDAQ_Val_ChanForAllLines) < 0)
				{
					Log::info(QString::fromLocal8Bit("创建离散量句柄失败"));
				}
				if (ArtDAQ_StartTask(taskHandle) < 0)
				{
					Log::info(QString::fromLocal8Bit("执行Task任务失败"));
				}
				if (ArtDAQ_WriteDigitalLines(taskHandle, 1, 1, 10.0, ArtDAQ_Val_GroupByChannel, data, NULL, NULL) < 0)
				{
					Log::info(QString::fromLocal8Bit("输出离散量执行失败"));
				}

				ArtDAQ_StopTask(taskHandle);
				ArtDAQ_ClearTask(taskHandle);
			}
		}
	}
}

void DiscreteSignalDataUI::slotGetInputStatus(QList<unsigned char> &channelList)
{
	for (unsigned char i = 0; i < CHANNAL; i++)
	{
		if (channelList.contains(i))
		{
			mp_discreteUIList.at(i)->setStatus(1);
		}
	}
}

void DiscreteSignalDataUI::slotStateChanged(unsigned char status)
{
	DiscreteMagnitudeUI * discreteUI = (DiscreteMagnitudeUI *)sender();
	int index = mp_discreteUIList.indexOf(discreteUI);

	emit singalSetOutputState(index, status);
}

void DiscreteSignalDataUI::initUI()
{
	mp_baseWidget = new BaseWidgetUI();
	ui.discreteSignalWidget->layout()->addWidget(mp_baseWidget);

	mp_baseWidget->setWidgetTitile(QString::fromLocal8Bit("离散量输出"));
	setDioScreteMagnitudeInfo();
}

void DiscreteSignalDataUI::initConnects()
{
	connect(ui.set, &QPushButton::clicked, this, &DiscreteSignalDataUI::slotButtonClicked);
}

void DiscreteSignalDataUI::setDioScreteMagnitudeInfo()
{
	mp_discreteUIList.clear();

	QFont ft(QString::fromLocal8Bit("楷体"));
	ft.setPointSize(15);

	int col = 8;	// 列数
	for (int i = 0; i < CHANNAL; ++i)
	{
		int row = i / col + 1;
		int column = i % col;
		const QString &name = QString("DO_CH%1").arg(QString::number(i + 1));
		DiscreteMagnitudeUI *discreteMagnitudeUI = new DiscreteMagnitudeUI();
		discreteMagnitudeUI->setName(name);
		discreteMagnitudeUI->setStatus(0);
		mp_discreteUIList.append(discreteMagnitudeUI);
		mp_baseWidget->getLayout()->addWidget(discreteMagnitudeUI, row, column);
	}
	
}