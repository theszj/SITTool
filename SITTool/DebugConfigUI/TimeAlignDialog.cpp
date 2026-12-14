#include "TimeAlignDialog.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QHeaderView>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QSpinBox>
#include <QFile>
#include "../data/debugconfig/DebugRecorder.h"

TimeAlignDialog::TimeAlignDialog(QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle(QString::fromLocal8Bit("离线对齐"));
	setMinimumSize(800, 500);

	QVBoxLayout *mainLayout = new QVBoxLayout(this);

	// ---- 选择区 ----
	QGroupBox *selGroup = new QGroupBox(QString::fromLocal8Bit("数据选择"));
	QFormLayout *form = new QFormLayout(selGroup);

	QHBoxLayout *dirLayout = new QHBoxLayout;
	mp_dirCombo = new QComboBox;
	mp_dirCombo->setEditable(false);
	mp_dirCombo->setMinimumWidth(300);
	QPushButton *browseBtn = new QPushButton(QString::fromLocal8Bit("浏览..."));
	dirLayout->addWidget(mp_dirCombo, 1);
	dirLayout->addWidget(browseBtn);
	form->addRow(QString::fromLocal8Bit("录制目录："), dirLayout);

	mp_baselineCombo = new QComboBox;
	form->addRow(QString::fromLocal8Bit("基准机："), mp_baselineCombo);

	mp_varCombo = new QComboBox;
	form->addRow(QString::fromLocal8Bit("对齐变量："), mp_varCombo);

	mainLayout->addWidget(selGroup);

	// ---- 结果表 ----
	mp_resultTable = new QTableWidget;
	mp_resultTable->setColumnCount(6);
	QStringList headers;
	headers << QString::fromLocal8Bit("CPU") << QString::fromLocal8Bit("平移量 k")
	        << QString::fromLocal8Bit("相关系数") << QString::fromLocal8Bit("RMS 残差")
	        << QString::fromLocal8Bit("配对数") << QString::fromLocal8Bit("选用 k");
	mp_resultTable->setHorizontalHeaderLabels(headers);
	mp_resultTable->horizontalHeader()->setStretchLastSection(true);
	mp_resultTable->setSelectionMode(QAbstractItemView::NoSelection);
	mainLayout->addWidget(mp_resultTable, 1);

	// ---- 按钮区 ----
	QHBoxLayout *btnLayout = new QHBoxLayout;
	mp_computeBtn = new QPushButton(QString::fromLocal8Bit("计算候选"));
	mp_computeBtn->setEnabled(false);
	mp_writeBtn = new QPushButton(QString::fromLocal8Bit("写入结果"));
	mp_writeBtn->setEnabled(false);
	QPushButton *closeBtn = new QPushButton(QString::fromLocal8Bit("关闭"));
	btnLayout->addWidget(mp_computeBtn);
	btnLayout->addWidget(mp_writeBtn);
	btnLayout->addStretch();
	btnLayout->addWidget(closeBtn);
	mainLayout->addLayout(btnLayout);

	mp_statusLabel = new QLabel(QString::fromLocal8Bit("请选择录制目录"));
	mainLayout->addWidget(mp_statusLabel);

	// ---- 连接 ----
	connect(browseBtn, &QPushButton::clicked, this, &TimeAlignDialog::onBrowseDir);
	connect(mp_computeBtn, &QPushButton::clicked, this, &TimeAlignDialog::onCompute);
	connect(mp_writeBtn, &QPushButton::clicked, this, &TimeAlignDialog::onWrite);
	connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
	connect(mp_baselineCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
	        this, &TimeAlignDialog::onBaselineChanged);
	connect(mp_varCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
	        this, &TimeAlignDialog::onVarChanged);
}

/* ---- 浏览目录 ---- */

void TimeAlignDialog::onBrowseDir()
{
	const QString dir = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择录制目录"),
		QString::fromLocal8Bit("configs/record"));
	if (dir.isEmpty()) return;

	if (loadRecordDir(dir))
	{
		m_recordDir = dir;
		mp_dirCombo->addItem(dir);
		mp_dirCombo->setCurrentIndex(mp_dirCombo->count() - 1);
		mp_computeBtn->setEnabled(true);
		mp_statusLabel->setText(QString::fromLocal8Bit("已加载 %1，共 %2 台 CPU")
			.arg(dir).arg(m_cpus.size()));
	}
	else
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("加载失败：目录下没有 record.json 或 .bin 文件"));
	}
}

/* ---- 加载录制目录 ---- */

bool TimeAlignDialog::loadRecordDir(const QString &dir)
{
	m_cpus.clear();
	mp_baselineCombo->clear();
	mp_varCombo->clear();
	mp_resultTable->setRowCount(0);
	m_results.clear();
	mp_writeBtn->setEnabled(false);

	// 读 record.json
	const QString jsonPath = QString::fromLatin1("%1/record.json").arg(dir);
	QFile jsonFile(jsonPath);
	if (!jsonFile.open(QIODevice::ReadOnly))
		return false;
	const QJsonDocument doc = QJsonDocument::fromJson(jsonFile.readAll());
	jsonFile.close();

	if (!doc.isObject()) return false;
	const QJsonObject root = doc.object();
	const QJsonArray cpuArray = root.value(QString::fromLatin1("cpus")).toArray();

	for (int i = 0; i < cpuArray.size(); i++)
	{
		const QJsonObject c = cpuArray.at(i).toObject();
		CpuInfo info;
		info.cpuName = c.value(QString::fromLatin1("cpu")).toString();
		info.cpuId = c.value(QString::fromLatin1("cpuId")).toInt();
		info.binFile = c.value(QString::fromLatin1("bin")).toString();

		const QJsonObject vars = c.value(QString::fromLatin1("vars")).toObject();
		for (QJsonObject::const_iterator it = vars.constBegin(); it != vars.constEnd(); ++it)
		{
			const quint16 slot = it.key().toUShort();
			info.slotVarName.insert(slot, it.value().toString());
		}

		// 检查 .bin 文件存在
		const QString binPath = QString::fromLatin1("%1/%2").arg(dir, info.binFile);
		if (!QFile::exists(binPath))
			continue;	// .bin 缺失则跳过该 CPU

		m_cpus.append(info);
	}

	if (m_cpus.isEmpty()) return false;

	// 填充基准机下拉（默认 FCC1·CPU1）
	for (int i = 0; i < m_cpus.size(); i++)
	{
		mp_baselineCombo->addItem(m_cpus.at(i).cpuName);
	}
	int defaultIdx = 0;
	for (int i = 0; i < m_cpus.size(); i++)
	{
		if (m_cpus.at(i).cpuName.contains(QString::fromLatin1("FCC1")) &&
		    m_cpus.at(i).cpuName.contains(QString::fromLatin1("CPU1")))
		{
			defaultIdx = i;
			break;
		}
	}
	mp_baselineCombo->setCurrentIndex(defaultIdx);

	updateVarCombo();
	return true;
}

/* ---- 更新变量下拉（两台共有的变量） ---- */

void TimeAlignDialog::updateVarCombo()
{
	mp_varCombo->clear();
	if (m_cpus.size() < 2) return;

	const int baseIdx = mp_baselineCombo->currentIndex();
	if (baseIdx < 0 || baseIdx >= m_cpus.size()) return;

	const CpuInfo &base = m_cpus.at(baseIdx);

	// 找所有 CPU 共有的变量名
	QMap<QString, int> varCount;
	for (int i = 0; i < m_cpus.size(); i++)
	{
		QSet<QString> names;
		for (QMap<quint16, QString>::const_iterator it = m_cpus.at(i).slotVarName.constBegin();
			 it != m_cpus.at(i).slotVarName.constEnd(); ++it)
		{
			names.insert(it.value());
		}
		for (QSet<QString>::const_iterator it = names.constBegin(); it != names.constEnd(); ++it)
		{
			varCount[*it]++;
		}
	}

	for (QMap<QString, int>::const_iterator it = varCount.constBegin(); it != varCount.constEnd(); ++it)
	{
		if (it.value() == m_cpus.size())	// 所有 CPU 都有
		{
			mp_varCombo->addItem(it.key());
		}
	}

	if (mp_varCombo->count() == 0)
	{
		mp_statusLabel->setText(QString::fromLocal8Bit("没有所有 CPU 共有的变量，无法对齐"));
	}
}

/* ---- 找两台共有的 slot 号（同名变量在两台的 slot 可能不同） ---- */

int TimeAlignDialog::findCommonSlot(const QString &cpuA, const QString &cpuB, const QString &varName) const
{
	/* 返回 cpuA 的 slot 号；cpuB 的 slot 通过 slotVarName 反查。
	   注意：不同 CPU 的 slot 号可能不同（配置编译独立分配），所以要分别找。 */
	Q_UNUSED(cpuA);
	Q_UNUSED(cpuB);
	Q_UNUSED(varName);
	return -1;	// 不再用这个函数，直接在 loadBinSeries 里按 slot 过滤
}

/* ---- 从 .bin 加载某个 slot 的时间序列 ---- */

bool TimeAlignDialog::loadBinSeries(const QString &binPath, quint16 slot,
	                                std::vector<uint16_t> &seqs, std::vector<double> &vals) const
{
	QFile f(binPath);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QByteArray raw = f.readAll();
	f.close();

	/* 解析 .bin（DebugRecorder 格式：10 B 头 + n×8 B 条目） */
	if (raw.size() < 10) return false;
	const uint8_t *data = reinterpret_cast<const uint8_t *>(raw.constData());
	if (data[0] != 'D' || data[1] != 'R' || data[2] != 'B' || data[3] != '1') return false;

	const uint32_t n = DebugRecorder::readBE32(&data[6]);
	if (raw.size() != 10 + int(n) * 8) return false;

	seqs.clear();
	vals.clear();
	for (uint32_t i = 0; i < n; i++)
	{
		const uint8_t *p = &data[10 + i * 8];
		const uint16_t pktSeq = DebugRecorder::readBE16(p);
		const uint16_t s = DebugRecorder::readBE16(p + 2);
		const uint32_t value = DebugRecorder::readBE32(p + 4);
		if (s == slot)
		{
			seqs.push_back(pktSeq);
			/* 位模式转 double（f32 的位模式用 memcpy 转；整型直接转）。
			   对齐只看趋势，不解释类型 —— 用原始位模式的 double 表示即可。 */
			double dv;
			const float fv = *reinterpret_cast<const float *>(&value);
			dv = double(fv);
			vals.push_back(dv);
		}
	}
	return !seqs.empty();
}

/* ---- 计算候选 ---- */

void TimeAlignDialog::onCompute()
{
	if (m_cpus.size() < 2)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("至少需要 2 台 CPU 的数据"));
		return;
	}

	const int baseIdx = mp_baselineCombo->currentIndex();
	const QString varName = mp_varCombo->currentText();
	if (baseIdx < 0 || varName.isEmpty()) return;

	const CpuInfo &base = m_cpus.at(baseIdx);

	// 找基准机的 slot
	quint16 baseSlot = 0;
	bool found = false;
	for (QMap<quint16, QString>::const_iterator it = base.slotVarName.constBegin();
		 it != base.slotVarName.constEnd(); ++it)
	{
		if (it.value() == varName)
		{
			baseSlot = it.key();
			found = true;
			break;
		}
	}
	if (!found)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("基准机上找不到变量 %1").arg(varName));
		return;
	}

	// 加载基准机序列
	const QString basePath = QString::fromLatin1("%1/%2").arg(m_recordDir, base.binFile);
	std::vector<uint16_t> baseSeqs;
	std::vector<double> baseVals;
	if (!loadBinSeries(basePath, baseSlot, baseSeqs, baseVals))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("加载基准机数据失败（slot %1 无数据）").arg(baseSlot));
		return;
	}

	// 对每台非基准机计算
	m_results.clear();
	mp_resultTable->setRowCount(0);

	for (int i = 0; i < m_cpus.size(); i++)
	{
		if (i == baseIdx) continue;
		const CpuInfo &cpu = m_cpus.at(i);

		// 找该 CPU 的 slot（同名变量，slot 可能不同）
		quint16 cpuSlot = 0;
		bool cpuFound = false;
		for (QMap<quint16, QString>::const_iterator it = cpu.slotVarName.constBegin();
			 it != cpu.slotVarName.constEnd(); ++it)
		{
			if (it.value() == varName)
			{
				cpuSlot = it.key();
				cpuFound = true;
				break;
			}
		}
		if (!cpuFound) continue;

		// 加载该 CPU 序列
		const QString cpuPath = QString::fromLatin1("%1/%2").arg(m_recordDir, cpu.binFile);
		std::vector<uint16_t> cpuSeqs;
		std::vector<double> cpuVals;
		if (!loadBinSeries(cpuPath, cpuSlot, cpuSeqs, cpuVals)) continue;

		// 跑 TimeAligner
		std::vector<TimeAligner::Candidate> candidates =
			TimeAligner::compute(baseSeqs, baseVals, cpuSeqs, cpuVals, 50);
		if (candidates.empty()) continue;

		// 取最优候选做默认值（但用户必须手动确认）
		const TimeAligner::Candidate &best = candidates[0];

		AlignResult r;
		r.cpuName = cpu.cpuName;
		r.k = best.k;
		r.correlation = best.correlation;
		r.residual = best.residual;
		r.pairCount = best.pairCount;
		m_results.append(r);
	}

	// 填表格
	mp_resultTable->setRowCount(m_results.size());
	for (int row = 0; row < m_results.size(); row++)
	{
		const AlignResult &r = m_results.at(row);
		mp_resultTable->setItem(row, 0, new QTableWidgetItem(r.cpuName));
		mp_resultTable->setItem(row, 1, new QTableWidgetItem(QString::number(r.k)));
		mp_resultTable->setItem(row, 2, new QTableWidgetItem(QString::number(r.correlation, 'f', 6)));
		mp_resultTable->setItem(row, 3, new QTableWidgetItem(QString::number(r.residual, 'f', 6)));
		mp_resultTable->setItem(row, 4, new QTableWidgetItem(QString::number(r.pairCount)));

		// 选用 k：spin box（用户手动选，不自动）
		QSpinBox *kSpin = new QSpinBox;
		kSpin->setRange(-200, 200);
		kSpin->setValue(r.k);
		kSpin->setToolTip(QString::fromLocal8Bit("手动选择平移量（不自动选，03 §3.5）"));
		mp_resultTable->setCellWidget(row, 5, kSpin);
	}

	mp_writeBtn->setEnabled(!m_results.isEmpty());
	mp_statusLabel->setText(QString::fromLocal8Bit("计算完成：%1 台非基准机，变量 %2")
		.arg(m_results.size()).arg(varName));
}

/* ---- 写入结果 ---- */

void TimeAlignDialog::onWrite()
{
	if (m_recordDir.isEmpty() || m_results.isEmpty()) return;

	// 读 record.json
	const QString jsonPath = QString::fromLatin1("%1/record.json").arg(m_recordDir);
	QFile jsonFile(jsonPath);
	if (!jsonFile.open(QIODevice::ReadOnly))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("无法读取 record.json"));
		return;
	}
	QJsonDocument doc = QJsonDocument::fromJson(jsonFile.readAll());
	jsonFile.close();

	if (!doc.isObject()) return;
	QJsonObject root = doc.object();

	// 构造 alignment 对象
	QJsonObject align;
	align.insert(QString::fromLatin1("baselineCpu"), mp_baselineCombo->currentText());
	align.insert(QString::fromLatin1("varName"), mp_varCombo->currentText());

	QJsonArray alignArray;
	for (int row = 0; row < m_results.size(); row++)
	{
		const AlignResult &r = m_results.at(row);
		int selectedK = r.k;	// 默认用最优候选
		QSpinBox *spin = qobject_cast<QSpinBox *>(mp_resultTable->cellWidget(row, 5));
		if (spin != nullptr)
		{
			selectedK = spin->value();	// 用户手动选的
		}

		QJsonObject entry;
		entry.insert(QString::fromLatin1("cpu"), r.cpuName);
		entry.insert(QString::fromLatin1("shiftK"), selectedK);
		entry.insert(QString::fromLatin1("bestK"), r.k);
		entry.insert(QString::fromLatin1("correlation"), r.correlation);
		entry.insert(QString::fromLatin1("residual"), r.residual);
		entry.insert(QString::fromLatin1("pairCount"), r.pairCount);
		alignArray.append(entry);
	}
	align.insert(QString::fromLatin1("alignments"), alignArray);
	root.insert(QString::fromLatin1("alignment"), align);

	// 写回
	if (!jsonFile.open(QIODevice::WriteOnly))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("无法写入 record.json"));
		return;
	}
	jsonFile.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	jsonFile.close();

	mp_statusLabel->setText(QString::fromLocal8Bit("已写入 %1").arg(jsonPath));
	QMessageBox::information(this, QString::fromLocal8Bit("离线对齐"),
		QString::fromLocal8Bit("对齐结果已写入 record.json"));
}

/* ---- 下拉变化 ---- */

void TimeAlignDialog::onBaselineChanged(int)
{
	updateVarCombo();
}

void TimeAlignDialog::onVarChanged(int)
{
	// 变量变化后需要重新计算
	m_results.clear();
	mp_resultTable->setRowCount(0);
	mp_writeBtn->setEnabled(false);
}
