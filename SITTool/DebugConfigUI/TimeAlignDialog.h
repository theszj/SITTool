#pragma once

/*
	TimeAlignDialog —— 离线对齐对话框（S11）

	对应 00d S11 改动 2："选基准机（默认 FCC1·CPU1）、候选列表（k/相关系数/残差）、
	人工选 k、写入 meta.json"。硬约束：**不自动选平移量**（03 §3.5 注）。

	流程：
	  ① 选录制目录（含 record.json + <cpu>.bin）
	  ② 选基准机（默认 FCC1·CPU1）+ 选对齐变量（两台共有的 slot）
	  ③ 「计算候选」→ 对每台非基准机跑 TimeAligner
	  ④ 表格展示候选，用户手动选 k
	  ⑤ 「写入结果」→ 追加到 record.json 的 "alignment" 字段
*/

#include <QDialog>
#include <QComboBox>
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
#include <QMap>
#include <QStringList>
#include "data/debugconfig/TimeAligner.h"

class TimeAlignDialog : public QDialog
{
	Q_OBJECT
public:
	explicit TimeAlignDialog(QWidget *parent = nullptr);

private slots:
	void onBrowseDir();
	void onCompute();
	void onWrite();
	void onBaselineChanged(int index);
	void onVarChanged(int index);

private:
	/* UI */
	QComboBox *mp_dirCombo;
	QComboBox *mp_baselineCombo;
	QComboBox *mp_varCombo;
	QTableWidget *mp_resultTable;
	QPushButton *mp_computeBtn;
	QPushButton *mp_writeBtn;
	QLabel *mp_statusLabel;

	/* 数据 */
	QString m_recordDir;
	struct CpuInfo
	{
		QString cpuName;
		int cpuId;
		QString binFile;
		QMap<quint16, QString> slotVarName;	// slot → varName（record.json 的 vars 字段）
	};
	QList<CpuInfo> m_cpus;

	/* 对齐结果（用于写入 record.json） */
	struct AlignResult
	{
		QString cpuName;
		int k;
		double correlation;
		double residual;
		int pairCount;
	};
	QList<AlignResult> m_results;

	/* 内部方法 */
	bool loadRecordDir(const QString &dir);
	void updateVarCombo();
	int findCommonSlot(const QString &cpuA, const QString &cpuB, const QString &varName) const;
	bool loadBinSeries(const QString &binPath, quint16 slot,
	                   std::vector<uint16_t> &seqs, std::vector<double> &vals) const;
};
