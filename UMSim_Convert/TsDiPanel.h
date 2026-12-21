#ifndef TS_DI_PANEL_H
#define TS_DI_PANEL_H

/*
 * TsDiPanel.h —— 虚拟 DI 面板（TS15c，QDockWidget）
 *
 * 4 行（FCC1/FCC2/FCC3/BFCC）× 5 路（GSE / DIF_RESET / DIF_ATT /
 * DIF_FAIL_RESET / DIF_FLASH_WR_EN），电平与判定全部交给 ts::DiscreteBank：
 *   · GSE、写使能：复选框（电平）；
 *   · 复位、停止、故障复位：可锁定按钮（上升沿触发一次，需拨回再拨起）；
 *   · GSE 低时其余 4 路仍可拨，但只记电平、不产生动作（状态栏显示"被屏蔽"）。
 *
 * 线程：本类只在 UI 主线程使用；判定出的动作通过 discreteChanged 发给主窗口，
 * 由主窗口对该 FCC 的 2 个实例调用 TsInstance::applyDiscrete()（内部再投递到实例线程）。
 *
 * 本文件不 include proto_def.h；Q_OBJECT 头的 moc 命令行没有 shared/proto 路径。
 */

#include <QDockWidget>

#include "TargetSim/TsDiscrete.h"

class QCheckBox;
class QLabel;
class QPushButton;

class TsDiPanel : public QDockWidget
{
	Q_OBJECT

public:
	explicit TsDiPanel(QWidget *parent = 0);
	~TsDiPanel();

	/* 实例重建后调用：把 4 台设备的当前电平推给实例（action=None）。
	   面板是唯一输入源，实例只认它推来的值。 */
	void notifyAll();
	void highlightDevice(int device);	/* U1：高亮当前选中 CPU 对应的 FCC 行 */

signals:
	/* device = DISC_FCC1..DISC_BFCC；action = ts::DiAction（0 = 只有电平变化）。
	   接收方按 device 找到该 FCC 的 2 个实例，调用 TsInstance::applyDiscrete。 */
	void discreteChanged(int device, bool gse, bool writeEnabled, int action);

private slots:
	void onLevelToggled(int device, int signal, bool on);
	void onResetAllClicked();

private:
	struct DeviceRow
	{
		QLabel *nameLabel;
		QCheckBox *gse;
		QPushButton *rst;
		QPushButton *att;
		QPushButton *freset;
		QCheckBox *wr;

		DeviceRow()
			: nameLabel(NULL), gse(NULL), rst(NULL), att(NULL), freset(NULL), wr(NULL)
		{
		}
	};

	void buildUi();
	void pushDevice(int device, int action);
	void setStatus(const QString &text);
	static QString signalText(int signal);

	ts::DiscreteBank m_bank;
	DeviceRow m_rows[ts::kDiDeviceCount];
	QLabel *m_statusLabel;
};

#endif /* TS_DI_PANEL_H */
