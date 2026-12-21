#pragma once

/*
	TimeAlignDialog —— 离线对齐对话框（R3 方案 3A）

	极简 3 列：CPU / 偏移拍数(±拍) / 说明
	  ① 选择录制目录（已加载回放时默认直连当前录盘；可点「切换目录…」）
	  ② 选基准 CPU
	  ③ 一键自动估算 / 全部归零 / 手动微调
	  ④ 应用到回放并保存：写回 record.json 的 alignment（baseCpu/baseCpuId/maxShift/offsets），
	     并通过回调让当前回放立即按新 shiftK 重新步进。
*/

#include <QDialog>
#include <QComboBox>
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QStringList>
#include <functional>
#include <vector>

#include "data/debugconfig/DebugRecorder.h"

class QSpinBox;

class TimeAlignDialog : public QDialog
{
	Q_OBJECT
public:
	explicit TimeAlignDialog(QWidget *parent = nullptr);
	~TimeAlignDialog();

	/* 保存并应用后回调（dir, cpuId→shiftK） */
	void setOnAlignmentApplied(std::function<void(const QString &, const QMap<int, int> &)> cb)
	{
		m_onApplied = cb;
	}

	/* 加载指定录制目录；<=1 台有效 CPU 时提示并返回 false */
	bool loadRecordDir(const QString &dir);
	QString recordDir() const { return m_recordDir; }

private:
	struct CpuInfo
	{
		QString cpuName;
		int cpuId = -1;
		QString binFile;
		QMap<quint16, QString> slotVarName;		// slot → varName
		QMap<QString, DeployedVarDef> varDefByName;
		QMap<quint16, DeployedVarDef> varDefBySlot;
		int entries = 0;
	};

	void buildUi();
	void chooseDir();
	void autoEstimate();
	void resetAllZero();
	void applyAndSave();
	void onBaselineChanged();
	void updateBaselineRows();
	void setNote(int row, const QString &note, const QString &tooltip = QString());
	void setSpinValue(int row, int value);

	bool decodeSlotGroup(const CpuInfo &cpu, const QMap<quint16, quint32> &slots,
						 quint16 slot, double &out) const;
	bool loadSeries(const CpuInfo &cpu, const QString &varName,
					std::vector<uint16_t> &seqs, std::vector<double> &vals) const;
	void loadExistingAlignment(const QString &dir);

	QLineEdit *mp_dirEdit = nullptr;
	QPushButton *mp_switchDirBtn = nullptr;
	QComboBox *mp_baselineCombo = nullptr;
	QTableWidget *mp_table = nullptr;
	QSpinBox *mp_maxShiftSpin = nullptr;
	QPushButton *mp_autoBtn = nullptr;
	QPushButton *mp_zeroBtn = nullptr;
	QPushButton *mp_applyBtn = nullptr;
	QPushButton *mp_cancelBtn = nullptr;
	QLabel *mp_statusLabel = nullptr;

	QString m_recordDir;
	QList<CpuInfo> m_cpus;
	QList<QSpinBox *> m_kSpins;
	QList<QString> m_rowModes;		// base / auto / manual / none
	bool m_updating = false;

	std::function<void(const QString &, const QMap<int, int> &)> m_onApplied;
};
