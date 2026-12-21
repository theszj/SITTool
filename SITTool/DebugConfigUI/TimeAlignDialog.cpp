#include "TimeAlignDialog.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QFile>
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
#include <QtGlobal>

#include "data/debugconfig/TimeAligner.h"
#include "../data/debugconfig/DebugConfigXmlIO.h"
#include "../data/debugconfig/DebugConfigCodec.h"
#include "../data/debugconfig/DebugConfig.h"
#include "../SynchroDebug/RecordSettingDialog.h"	// 记录根目录设置

static const int kMaxShift = 500;
static const int kSpinRange = 2000;

TimeAlignDialog::TimeAlignDialog(QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle(QString::fromLocal8Bit("离线对齐"));
	setMinimumSize(780, 480);
	buildUi();
}

TimeAlignDialog::~TimeAlignDialog()
{
}

void TimeAlignDialog::buildUi()
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(10, 10, 10, 10);
	mainLayout->setSpacing(8);

	/* 顶部：录制目录 + 基准 CPU */
	QGroupBox *topGroup = new QGroupBox(QString::fromLocal8Bit("对齐设置"), this);
	QFormLayout *form = new QFormLayout(topGroup);

	QHBoxLayout *dirLayout = new QHBoxLayout();
	mp_dirEdit = new QLineEdit(topGroup);
	mp_dirEdit->setReadOnly(true);
	mp_dirEdit->setPlaceholderText(QString::fromLocal8Bit("请选择录制目录"));
	mp_switchDirBtn = new QPushButton(QString::fromLocal8Bit("切换目录…"), topGroup);
	dirLayout->addWidget(mp_dirEdit, 1);
	dirLayout->addWidget(mp_switchDirBtn);
	form->addRow(QString::fromLocal8Bit("录制目录："), dirLayout);

	QHBoxLayout *baseLayout = new QHBoxLayout();
	mp_baselineCombo = new QComboBox(topGroup);
	mp_baselineCombo->setMinimumWidth(180);
	mp_autoBtn = new QPushButton(QString::fromLocal8Bit("一键自动估算"), topGroup);
	mp_zeroBtn = new QPushButton(QString::fromLocal8Bit("全部归零"), topGroup);
	mp_maxShiftSpin = new QSpinBox(topGroup);
	mp_maxShiftSpin->setRange(10, 5000);
	mp_maxShiftSpin->setValue(kMaxShift);
	mp_maxShiftSpin->setPrefix(QString::fromLocal8Bit("最大估算范围 ±"));
	mp_maxShiftSpin->setSuffix(QString::fromLocal8Bit(" 拍"));
	mp_maxShiftSpin->setToolTip(QString::fromLocal8Bit("自动估算时搜索的最大偏移拍数"));
	baseLayout->addWidget(mp_baselineCombo);
	baseLayout->addWidget(mp_maxShiftSpin);
	baseLayout->addWidget(mp_autoBtn);
	baseLayout->addWidget(mp_zeroBtn);
	baseLayout->addStretch(1);
	form->addRow(QString::fromLocal8Bit("基准 CPU："), baseLayout);

	mainLayout->addWidget(topGroup);

	/* 中间 3 列表格 */
	mp_table = new QTableWidget(this);
	mp_table->setColumnCount(3);
	QStringList headers;
	headers << QString::fromLocal8Bit("CPU")
			<< QString::fromLocal8Bit("偏移拍数（±拍）")
			<< QString::fromLocal8Bit("说明");
	mp_table->setHorizontalHeaderLabels(headers);
	mp_table->verticalHeader()->setVisible(false);
	mp_table->setSelectionMode(QAbstractItemView::NoSelection);
	mp_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	mp_table->setColumnWidth(0, 160);
	mp_table->setColumnWidth(1, 150);
	mp_table->horizontalHeader()->setStretchLastSection(true);
	mainLayout->addWidget(mp_table, 1);

	/* 通俗说明 */
	QLabel *hint = new QLabel(QString::fromLocal8Bit(
		"正值表示该 CPU 波形相对基准机整体左移提前（跳过开头 k 拍），负值表示右移延迟（单位：控制周期拍数）。"), this);
	hint->setWordWrap(true);
	hint->setStyleSheet(QString::fromLatin1("color:#666666;"));
	mainLayout->addWidget(hint);

	/* 状态 + 按钮 */
	mp_statusLabel = new QLabel(QString::fromLocal8Bit("请选择录制目录"), this);
	mp_statusLabel->setWordWrap(true);
	mainLayout->addWidget(mp_statusLabel);

	QHBoxLayout *btnLayout = new QHBoxLayout();
	mp_applyBtn = new QPushButton(QString::fromLocal8Bit("应用到回放并保存"), this);
	mp_cancelBtn = new QPushButton(QString::fromLocal8Bit("取消"), this);
	mp_applyBtn->setEnabled(false);
	btnLayout->addStretch(1);
	btnLayout->addWidget(mp_applyBtn);
	btnLayout->addWidget(mp_cancelBtn);
	mainLayout->addLayout(btnLayout);

	connect(mp_switchDirBtn, &QPushButton::clicked, this, [this]() { chooseDir(); });
	connect(mp_autoBtn, &QPushButton::clicked, this, [this]() { autoEstimate(); });
	connect(mp_zeroBtn, &QPushButton::clicked, this, [this]() { resetAllZero(); });
	connect(mp_applyBtn, &QPushButton::clicked, this, [this]() { applyAndSave(); });
	connect(mp_cancelBtn, &QPushButton::clicked, this, [this]() { reject(); });
	connect(mp_baselineCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int) { onBaselineChanged(); });
}

void TimeAlignDialog::chooseDir()
{
	const QString start = m_recordDir.isEmpty() ? recordSettingRootDir() : m_recordDir;
	const QString dir = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择录制目录"), start);
	if (dir.isEmpty())
	{
		return;
	}
	loadRecordDir(dir);
}

void TimeAlignDialog::setNote(int row, const QString &note, const QString &tooltip)
{
	if (row < 0 || row >= mp_table->rowCount())
	{
		return;
	}
	QTableWidgetItem *item = mp_table->item(row, 2);
	if (item == nullptr)
	{
		item = new QTableWidgetItem();
		mp_table->setItem(row, 2, item);
	}
	item->setText(note);
	item->setToolTip(tooltip.isEmpty() ? note : tooltip);
}

void TimeAlignDialog::setSpinValue(int row, int value)
{
	if (row < 0 || row >= m_kSpins.size() || m_kSpins.at(row) == nullptr)
	{
		return;
	}
	m_updating = true;
	m_kSpins.at(row)->setValue(value);
	m_updating = false;
}

bool TimeAlignDialog::loadRecordDir(const QString &dirIn)
{
	const QString dir = QDir::fromNativeSeparators(dirIn);
	const QString jsonPath = QString::fromLatin1("%1/record.json").arg(dir);
	QFile jf(jsonPath);
	if (!jf.open(QIODevice::ReadOnly))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("无法读取 record.json：\n%1").arg(QDir::toNativeSeparators(jsonPath)));
		return false;
	}
	const QByteArray raw = jf.readAll();
	jf.close();
	const QJsonDocument doc = QJsonDocument::fromJson(raw);
	if (!doc.isObject())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("record.json 格式不正确：\n%1").arg(QDir::toNativeSeparators(jsonPath)));
		return false;
	}
	const QJsonObject root = doc.object();
	const QJsonArray cpuArray = root.value(QString::fromLatin1("cpus")).toArray();

	QList<CpuInfo> cpus;
	for (int i = 0; i < cpuArray.size(); ++i)
	{
		const QJsonObject c = cpuArray.at(i).toObject();
		CpuInfo info;
		info.cpuName = c.value(QString::fromLatin1("cpu")).toString();
		info.cpuId = c.contains(QString::fromLatin1("cpuId")) ? c.value(QString::fromLatin1("cpuId")).toInt(-1) : -1;
		info.binFile = c.value(QString::fromLatin1("bin")).toString();
		if (info.binFile.isEmpty() && !info.cpuName.isEmpty())
		{
			info.binFile = QString::fromLatin1("%1.bin").arg(info.cpuName);
		}

		const QJsonObject vars = c.value(QString::fromLatin1("vars")).toObject();
		for (QJsonObject::const_iterator it = vars.constBegin(); it != vars.constEnd(); ++it)
		{
			bool ok = false;
			const uint slot = it.key().toUInt(&ok);
			if (ok && slot <= 0xFFFFu)
			{
				info.slotVarName.insert(quint16(slot), it.value().toString());
			}
		}

		/* varDefs（record.json v2 优先） */
		const QJsonArray defs = c.value(QString::fromLatin1("varDefs")).toArray();
		for (int d = 0; d < defs.size(); ++d)
		{
			const QJsonObject o = defs.at(d).toObject();
			DeployedVarDef vd;
			vd.slot = quint16(o.value(QString::fromLatin1("slot")).toInt(0));
			vd.varName = o.value(QString::fromLatin1("varName")).toString().toStdString();
			vd.type = quint8(o.value(QString::fromLatin1("type")).toInt(0));
			vd.width = quint8(o.value(QString::fromLatin1("width")).toInt(4));
			const QJsonValue av = o.value(QString::fromLatin1("addr"));
			if (av.isString())
			{
				vd.addr = av.toString().toUInt(nullptr, 16);
			}
			else
			{
				vd.addr = quint32(av.toDouble(0));
			}
			vd.ppId = quint8(o.value(QString::fromLatin1("ppId")).toInt(0));
			const QString name = QString::fromStdString(vd.varName);
			info.varDefByName.insert(name, vd);
			info.varDefBySlot.insert(vd.slot, vd);
			if (!info.slotVarName.contains(vd.slot) || info.slotVarName.value(vd.slot).isEmpty())
			{
				info.slotVarName.insert(vd.slot, name);
			}
		}

		/* 无 varDefs：从 config_snapshot XML 或 vars 兜底补定义 */
		if (info.varDefByName.isEmpty())
		{
			DebugConfig snapCfg;
			bool hasSnap = false;
			QString cfgFile = c.value(QString::fromLatin1("configFile")).toString();
			if (cfgFile.isEmpty() && info.cpuId >= 0)
			{
				cfgFile = QString::fromLatin1("config_snapshot/DebugConfig-%1.xml").arg(info.cpuId);
			}
			QFile cf(QDir(dir).filePath(cfgFile));
			if (cf.open(QIODevice::ReadOnly))
			{
				DebugConfigDocument sdoc;
				std::vector<DcError> errs;
				if (debugConfigFromXml(QString::fromUtf8(cf.readAll()).toStdString(), sdoc, errs))
				{
					snapCfg = sdoc.cfg;
					hasSnap = true;
				}
				cf.close();
			}
			for (QMap<quint16, QString>::const_iterator it = info.slotVarName.constBegin();
				 it != info.slotVarName.constEnd(); ++it)
			{
				DeployedVarDef vd;
				vd.slot = it.key();
				vd.varName = it.value().toStdString();
				vd.type = (quint8)SIT_TYPE_U32;
				vd.width = 4;
				vd.addr = quint32(it.key());
				vd.ppId = 0;
				if (hasSnap)
				{
					for (size_t k = 0; k < snapCfg.samples.size(); ++k)
					{
						const SampleItem &s = snapCfg.samples[k];
						if (QString::fromUtf8(s.varName.c_str()) == it.value())
						{
							vd.type = s.type;
							vd.width = s.width;
							vd.addr = s.addr;
							vd.ppId = s.ppId;
							break;
						}
					}
				}
				info.varDefByName.insert(it.value(), vd);
				info.varDefBySlot.insert(vd.slot, vd);
			}
		}

		/* 检查 .bin 存在且非 0 条 */
		const QString binPath = QDir(dir).filePath(info.binFile);
		QFile bf(binPath);
		if (!bf.open(QIODevice::ReadOnly))
		{
			continue;
		}
		const QByteArray bra = bf.readAll();
		bf.close();
		if (bra.size() < 10 || bra.left(4) != QByteArray("DRB1"))
		{
			continue;
		}
		info.entries = int(DebugRecorder::readBE32(reinterpret_cast<const uint8_t *>(bra.constData() + 6)));
		if (info.entries <= 0)
		{
			continue;
		}
		cpus.append(info);
	}

	if (cpus.size() <= 1)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("当前录制仅包含 %1 台 CPU，无需多机时间对齐").arg(cpus.size()));
		return false;
	}

	m_cpus = cpus;
	m_recordDir = dir;
	mp_dirEdit->setText(QDir::toNativeSeparators(dir));
	mp_statusLabel->setText(QString::fromLocal8Bit("已加载 %1 台 CPU").arg(m_cpus.size()));

	/* 重建基准下拉与表格 */
	mp_baselineCombo->blockSignals(true);
	mp_baselineCombo->clear();
	for (int i = 0; i < m_cpus.size(); ++i)
	{
		mp_baselineCombo->addItem(m_cpus.at(i).cpuName);
	}
	int defaultIdx = 0;
	const QJsonValue alignVal = root.value(QString::fromLatin1("alignment"));
	if (alignVal.isObject())
	{
		const QString baseCpu = alignVal.toObject().value(QString::fromLatin1("baseCpu")).toString();
		for (int i = 0; i < m_cpus.size(); ++i)
		{
			if (!baseCpu.isEmpty() && m_cpus.at(i).cpuName == baseCpu)
			{
				defaultIdx = i;
				break;
			}
		}
	}
	if (defaultIdx == 0)
	{
		for (int i = 0; i < m_cpus.size(); ++i)
		{
			if (m_cpus.at(i).cpuName.contains(QString::fromLatin1("FCC1")) &&
				m_cpus.at(i).cpuName.contains(QString::fromLatin1("CPU1")))
			{
				defaultIdx = i;
				break;
			}
		}
	}
	mp_baselineCombo->setCurrentIndex(defaultIdx);
	mp_baselineCombo->blockSignals(false);

	mp_table->setRowCount(m_cpus.size());
	m_kSpins.clear();
	m_rowModes.clear();
	for (int row = 0; row < m_cpus.size(); ++row)
	{
		const CpuInfo &cpu = m_cpus.at(row);
		QTableWidgetItem *nameItem = new QTableWidgetItem(cpu.cpuName);
		mp_table->setItem(row, 0, nameItem);
		QSpinBox *spin = new QSpinBox(mp_table);
		spin->setRange(-kSpinRange, kSpinRange);
		spin->setValue(0);
		mp_table->setCellWidget(row, 1, spin);
		m_kSpins.append(spin);
		m_rowModes.append(QString::fromLatin1("none"));
		setNote(row, QString::fromLocal8Bit("未对齐"));
		connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, row](int) {
			if (m_updating || row < 0 || row >= m_rowModes.size())
			{
				return;
			}
			if (row == mp_baselineCombo->currentIndex())
			{
				return;
			}
			m_rowModes[row] = QString::fromLatin1("manual");
			setNote(row, QString::fromLocal8Bit("已手动调整"));
		});
	}

	mp_baselineCombo->blockSignals(true);
	mp_baselineCombo->setCurrentIndex(defaultIdx);
	mp_baselineCombo->blockSignals(false);
	loadExistingAlignment(dir);
	updateBaselineRows();
	mp_applyBtn->setEnabled(true);
	return true;
}

void TimeAlignDialog::loadExistingAlignment(const QString &dir)
{
	QFile jf(QString::fromLatin1("%1/record.json").arg(dir));
	if (!jf.open(QIODevice::ReadOnly))
	{
		return;
	}
	const QJsonDocument doc = QJsonDocument::fromJson(jf.readAll());
	jf.close();
	if (!doc.isObject())
	{
		return;
	}
	const QJsonObject root = doc.object();
	const QJsonObject align = root.value(QString::fromLatin1("alignment")).toObject();
	if (align.isEmpty())
	{
		return;
	}
	auto applyShift = [this](const QString &cpu, int cpuId, int shiftK) {
		for (int i = 0; i < m_cpus.size(); ++i)
		{
			if ((!cpu.isEmpty() && m_cpus.at(i).cpuName == cpu)
				|| (cpu.isEmpty() && cpuId >= 0 && m_cpus.at(i).cpuId == cpuId))
			{
				if (i < m_kSpins.size() && m_kSpins.at(i) != nullptr)
				{
					setSpinValue(i, shiftK);
					if (i != mp_baselineCombo->currentIndex())
					{
						m_rowModes[i] = QString::fromLatin1("manual");
						setNote(i, shiftK == 0 ? QString::fromLocal8Bit("未对齐")
											   : QString::fromLocal8Bit("已保存偏移 %1 拍").arg(shiftK));
					}
				}
				break;
			}
		}
	};
	const QJsonArray offsets = align.value(QString::fromLatin1("offsets")).toArray();
	for (int i = 0; i < offsets.size(); ++i)
	{
		const QJsonObject o = offsets.at(i).toObject();
		applyShift(o.value(QString::fromLatin1("cpu")).toString(),
			o.contains(QString::fromLatin1("cpuId")) ? o.value(QString::fromLatin1("cpuId")).toInt(-1) : -1,
			o.value(QString::fromLatin1("shiftK")).toInt(0));
	}
	/* 兼容旧版 alignments 字段 */
	const QJsonArray oldArr = align.value(QString::fromLatin1("alignments")).toArray();
	for (int i = 0; i < oldArr.size(); ++i)
	{
		const QJsonObject o = oldArr.at(i).toObject();
		applyShift(o.value(QString::fromLatin1("cpu")).toString(), -1,
			o.value(QString::fromLatin1("shiftK")).toInt(0));
	}
}

void TimeAlignDialog::updateBaselineRows()
{
	const int baseIdx = mp_baselineCombo->currentIndex();
	for (int row = 0; row < m_kSpins.size(); ++row)
	{
		QSpinBox *spin = m_kSpins.at(row);
		if (spin == nullptr)
		{
			continue;
		}
		if (row == baseIdx)
		{
			setSpinValue(row, 0);
			spin->setEnabled(false);
			m_rowModes[row] = QString::fromLatin1("base");
			setNote(row, QString::fromLocal8Bit("基准机"));
		}
		else
		{
			spin->setEnabled(true);
			if (m_rowModes.value(row) == QString::fromLatin1("base"))
			{
				if (spin->value() == 0)
				{
					m_rowModes[row] = QString::fromLatin1("none");
					setNote(row, QString::fromLocal8Bit("未对齐"));
				}
				else
				{
					m_rowModes[row] = QString::fromLatin1("manual");
					setNote(row, QString::fromLocal8Bit("已手动调整"));
				}
			}
		}
	}
}

void TimeAlignDialog::onBaselineChanged()
{
	updateBaselineRows();
	const int baseIdx = mp_baselineCombo->currentIndex();
	for (int row = 0; row < m_rowModes.size(); ++row)
	{
		if (row == baseIdx)
		{
			continue;
		}
		if (m_rowModes.at(row) == QString::fromLatin1("auto"))
		{
			m_rowModes[row] = QString::fromLatin1("none");
			setNote(row, QString::fromLocal8Bit("未对齐（基准已变，请重新估算）"));
		}
	}
}

bool TimeAlignDialog::decodeSlotGroup(const CpuInfo &cpu, const QMap<quint16, quint32> &slotMap,
									  quint16 slot, double &out) const
{
	const QMap<quint16, DeployedVarDef>::const_iterator it = cpu.varDefBySlot.constFind(slot);
	DeployedVarDef def;
	if (it != cpu.varDefBySlot.constEnd())
	{
		def = it.value();
	}
	else
	{
		def.slot = slot;
		def.type = (uint8_t)SIT_TYPE_U32;
		def.width = 4;
	}

	int need = (def.width > 0) ? int((def.width + 3) / 4) : 1;
	if (need < 1)
	{
		need = 1;
	}
	if (need > 2)
	{
		return false;	// 数组/结构体等暂不支持对齐
	}
	const QMap<quint16, quint32>::const_iterator it0 = slotMap.constFind(slot);
	if (it0 == slotMap.constEnd())
	{
		return false;
	}
	uint32_t words[2] = { it0.value(), 0 };
	if (need == 2)
	{
		const QMap<quint16, quint32>::const_iterator it1 = slotMap.constFind(quint16(slot + 1));
		if (it1 == slotMap.constEnd())
		{
			return false;
		}
		words[1] = it1.value();
	}
	return DebugConfigCodec::multiSlotValueToDouble(words, need, def.type, out);
}

bool TimeAlignDialog::loadSeries(const CpuInfo &cpu, const QString &varName,
								 std::vector<uint16_t> &seqs, std::vector<double> &vals) const
{
	seqs.clear();
	vals.clear();

	const QMap<QString, DeployedVarDef>::const_iterator dit = cpu.varDefByName.constFind(varName);
	if (dit == cpu.varDefByName.constEnd())
	{
		return false;
	}
	const DeployedVarDef &def = dit.value();

	QFile f(QDir(m_recordDir).filePath(cpu.binFile));
	if (!f.open(QIODevice::ReadOnly))
	{
		return false;
	}
	const QByteArray raw = f.readAll();
	f.close();
	if (raw.size() < 10)
	{
		return false;
	}
	const uint8_t *data = reinterpret_cast<const uint8_t *>(raw.constData());
	if (data[0] != 'D' || data[1] != 'R' || data[2] != 'B' || data[3] != '1')
	{
		return false;
	}
	const uint32_t n = DebugRecorder::readBE32(&data[6]);
	if (raw.size() != 10 + qint64(n) * 8)
	{
		return false;
	}

	/* 顺序按相邻 pktSeq 变化成帧，使用 0 基帧下标（frameIdx）作为对齐坐标系，
	   与回放引擎 localStep = step + shiftK 严格 1:1 一致，且不受各机起始 pktSeq 差异与 16 位回绕影响。
	   超过 65535 帧截断前 65535 帧进行偏移估算（按 10 ms 周期已超过 10 分钟）。 */
	uint32_t i = 0;
	uint32_t frameIdx = 0;
	while (i < n && frameIdx <= 0xFFFFu)
	{
		const uint16_t pktSeq = DebugRecorder::readBE16(&data[10 + i * 8]);
		QMap<quint16, quint32> slotMap;
		while (i < n)
		{
			const uint8_t *p = &data[10 + i * 8];
			const uint16_t seq = DebugRecorder::readBE16(p);
			if (seq != pktSeq)
			{
				break;
			}
			const uint16_t s = DebugRecorder::readBE16(p + 2);
			slotMap.insert(s, DebugRecorder::readBE32(p + 4));
			++i;
		}
		if (slotMap.contains(def.slot))
		{
			double value = 0.0;
			if (decodeSlotGroup(cpu, slotMap, def.slot, value))
			{
				seqs.push_back(uint16_t(frameIdx));
				vals.push_back(value);
			}
		}
		++frameIdx;
	}
	return !seqs.empty();
}

void TimeAlignDialog::autoEstimate()
{
	if (m_cpus.size() < 2)
	{
		return;
	}
	const int baseIdx = mp_baselineCombo->currentIndex();
	if (baseIdx < 0 || baseIdx >= m_cpus.size())
	{
		return;
	}
	const CpuInfo &base = m_cpus.at(baseIdx);
	const int maxShift = mp_maxShiftSpin != nullptr ? mp_maxShiftSpin->value() : kMaxShift;

	for (int i = 0; i < m_cpus.size(); ++i)
	{
		if (i == baseIdx)
		{
			continue;
		}
		const CpuInfo &cpu = m_cpus.at(i);

		/* 该 CPU 与基准机的公共变量名集合 */
		QStringList common;
		for (QMap<QString, DeployedVarDef>::const_iterator it = cpu.varDefByName.constBegin();
			 it != cpu.varDefByName.constEnd(); ++it)
		{
			if (base.varDefByName.contains(it.key()))
			{
				common << it.key();
			}
		}
		common.sort();

		if (common.isEmpty())
		{
			m_rowModes[i] = QString::fromLatin1("none");
			setNote(i, QString::fromLocal8Bit("无公共变量，请手调"),
				QString::fromLocal8Bit("与基准机 %1 没有同名变量，请手动填写偏移拍数").arg(base.cpuName));
			continue;
		}

		bool estimated = false;
		QString lastReason;
		for (int ci = 0; ci < common.size(); ++ci)
		{
			const QString &varName = common.at(ci);
			std::vector<uint16_t> baseSeqs, cpuSeqs;
			std::vector<double> baseVals, cpuVals;
			if (!loadSeries(base, varName, baseSeqs, baseVals)
				|| !loadSeries(cpu, varName, cpuSeqs, cpuVals))
			{
				lastReason = QString::fromLocal8Bit("变量 %1 无有效数据").arg(varName);
				continue;
			}
			/* 优先挑有变化的变量（常值序列相关无定义） */
			double minB = baseVals.empty() ? 0.0 : baseVals[0];
			double maxB = minB;
			double minC = cpuVals.empty() ? 0.0 : cpuVals[0];
			double maxC = minC;
			for (size_t k = 1; k < baseVals.size(); ++k)
			{
				minB = qMin(minB, baseVals[k]);
				maxB = qMax(maxB, baseVals[k]);
			}
			for (size_t k = 1; k < cpuVals.size(); ++k)
			{
				minC = qMin(minC, cpuVals[k]);
				maxC = qMax(maxC, cpuVals[k]);
			}
			if (qAbs(maxB - minB) < 1e-12 && qAbs(maxC - minC) < 1e-12)
			{
				lastReason = QString::fromLocal8Bit("变量 %1 为常值").arg(varName);
				continue;
			}

			const std::vector<TimeAligner::Candidate> cands =
				TimeAligner::compute(baseSeqs, baseVals, cpuSeqs, cpuVals, maxShift);
			if (cands.empty())
			{
				lastReason = QString::fromLocal8Bit("变量 %1 无法估算").arg(varName);
				continue;
			}
			const TimeAligner::Candidate &best = cands.front();
			/* TimeAligner 的 k 满足 seqA = seqB + k；回放步进口径 localStep = step + shiftK，
			   要把目标机对齐到基准机需 shiftK = -k（正值=跳过开头 k 拍提前/左移）。 */
			int k = -best.k;
			if (k < -kSpinRange)
			{
				k = -kSpinRange;
			}
			else if (k > kSpinRange)
			{
				k = kSpinRange;
			}
			setSpinValue(i, k);
			m_rowModes[i] = QString::fromLatin1("auto");
			const QString tip = QString::fromLocal8Bit(
				"变量 %1：候选 k=%2，相关系数=%3，RMS 残差=%4，配对数=%5")
				.arg(varName).arg(best.k)
				.arg(QString::number(best.correlation, 'f', 6))
				.arg(QString::number(best.residual, 'f', 6))
				.arg(best.pairCount);
			const QString kText = (k > 0) ? QString::fromLatin1("+%1").arg(k) : QString::number(k);
			setNote(i, QString::fromLocal8Bit("已自动估算（依据变量 %1，%2 拍）").arg(varName).arg(kText), tip);
			estimated = true;
			break;
		}
		if (!estimated)
		{
			m_rowModes[i] = QString::fromLatin1("none");
			setNote(i, QString::fromLocal8Bit("无法自动估算，请手调"),
				lastReason.isEmpty() ? QString::fromLocal8Bit("请手动填写偏移拍数") : lastReason);
		}
	}
	mp_statusLabel->setText(QString::fromLocal8Bit("一键自动估算完成（基准：%1）").arg(base.cpuName));
}

void TimeAlignDialog::resetAllZero()
{
	const int baseIdx = mp_baselineCombo->currentIndex();
	for (int i = 0; i < m_kSpins.size(); ++i)
	{
		if (i == baseIdx)
		{
			continue;
		}
		setSpinValue(i, 0);
		m_rowModes[i] = QString::fromLatin1("manual");
		setNote(i, QString::fromLocal8Bit("已手动调整（归零）"));
	}
	mp_statusLabel->setText(QString::fromLocal8Bit("已全部归零"));
}

void TimeAlignDialog::applyAndSave()
{
	if (m_recordDir.isEmpty() || m_cpus.isEmpty())
	{
		return;
	}
	const int baseIdx = mp_baselineCombo->currentIndex();
	if (baseIdx < 0 || baseIdx >= m_cpus.size())
	{
		return;
	}
	const QString jsonPath = QString::fromLatin1("%1/record.json").arg(m_recordDir);
	QFile jf(jsonPath);
	if (!jf.open(QIODevice::ReadOnly))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("无法读取 record.json：\n%1").arg(QDir::toNativeSeparators(jsonPath)));
		return;
	}
	QJsonDocument doc = QJsonDocument::fromJson(jf.readAll());
	jf.close();
	if (!doc.isObject())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("record.json 格式不正确"));
		return;
	}
	QJsonObject root = doc.object();

	QMap<int, int> shifts;
	QJsonArray offsets;
	int maxAbs = 0;
	for (int i = 0; i < m_cpus.size(); ++i)
	{
		const CpuInfo &cpu = m_cpus.at(i);
		int shiftK = (i == baseIdx || m_kSpins.value(i) == nullptr) ? 0 : m_kSpins.at(i)->value();
		shifts.insert(cpu.cpuId, shiftK);
		maxAbs = qMax(maxAbs, qAbs(shiftK));

		QJsonObject o;
		o.insert(QString::fromLatin1("cpu"), cpu.cpuName);
		o.insert(QString::fromLatin1("cpuId"), cpu.cpuId);
		o.insert(QString::fromLatin1("shiftK"), shiftK);
		QString mode = QString::fromLatin1("manual");
		if (i == baseIdx)
		{
			mode = QString::fromLatin1("base");
		}
		else if (m_rowModes.value(i) == QString::fromLatin1("auto"))
		{
			mode = QString::fromLatin1("auto");
		}
		o.insert(QString::fromLatin1("mode"), mode);
		offsets.append(o);
	}

	QJsonObject align;
	align.insert(QString::fromLatin1("baseCpu"), m_cpus.at(baseIdx).cpuName);
	align.insert(QString::fromLatin1("baseCpuId"), m_cpus.at(baseIdx).cpuId);
	align.insert(QString::fromLatin1("maxShift"), mp_maxShiftSpin != nullptr ? mp_maxShiftSpin->value() : kMaxShift);
	align.insert(QString::fromLatin1("offsets"), offsets);
	root.insert(QString::fromLatin1("alignment"), align);

	if (!jf.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("离线对齐"),
			QString::fromLocal8Bit("无法写入 record.json：\n%1").arg(QDir::toNativeSeparators(jsonPath)));
		return;
	}
	jf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	jf.close();

	if (m_onApplied)
	{
		m_onApplied(m_recordDir, shifts);
	}
	mp_statusLabel->setText(QString::fromLocal8Bit("已写入 record.json 并应用（最大 |偏移| %1 拍）").arg(maxAbs));
	accept();
}
