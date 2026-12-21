#include "TsFaultPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

TsFaultPanel::Values::Values()
	: dropRate(0)
	, stopTxSec(0)
	, corruptMode(0)
	, bpLimit(5)
	, missMask(0)
	, halfWrite(false)
	, noAckMode(0)
	, wrongSeq(false)
	, ackDelayMs(0)
{
}

TsFaultPanel::TsFaultPanel(QWidget *parent)
	: QWidget(parent)
	, m_cpuCombo(NULL)
	, m_dropSpin(NULL)
	, m_stopTxSpin(NULL)
	, m_corruptCombo(NULL)
	, m_bpSpin(NULL)
	, m_halfCheck(NULL)
	, m_noAckCombo(NULL)
	, m_noAckFragSpin(NULL)
	, m_wrongSeqCheck(NULL)
	, m_delaySpin(NULL)
	, m_applyButton(NULL)
	, m_resetButton(NULL)
	, m_statusLabel(NULL)
	, m_statsLabel(NULL)
	, m_lastSel(0)
{
	for (int i = 0; i < 5; ++i)
	{
		m_miss[i] = NULL;
	}

	buildUi();
	loadValues(0);
}

TsFaultPanel::~TsFaultPanel()
{
}

void TsFaultPanel::buildUi()
{
	QVBoxLayout *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(6);

	QGroupBox *box = new QGroupBox(QString::fromLocal8Bit("故障开关（按 CPU 生效，不持久化）"), this);
	QGridLayout *grid = new QGridLayout(box);
	grid->setHorizontalSpacing(10);
	grid->setVerticalSpacing(6);

	int row = 0;

	m_cpuCombo = new QComboBox(box);
	m_cpuCombo->addItem(QString::fromLocal8Bit("全部 CPU"));
	for (int i = 0; i < 6; ++i)
	{
		m_cpuCombo->addItem(QString::fromLatin1("CPU%1").arg(i));
	}
	m_cpuCombo->setToolTip(QString::fromLocal8Bit(
		"“全部”只是把当前值批量写到 6 台；各台仍各自保存，切换后显示该目标上次应用的值"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("目标"), box), row, 0);
	grid->addWidget(m_cpuCombo, row, 1);
	++row;

	m_dropSpin = new QSpinBox(box);
	m_dropSpin->setRange(0, 100);
	m_dropSpin->setSuffix(QString::fromLatin1(" %"));
	m_dropSpin->setToolTip(QString::fromLocal8Bit("只丢 TxFrame（数据帧），每帧独立随机；状态帧与 CfgAck 不丢"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("丢帧率"), box), row, 0);
	grid->addWidget(m_dropSpin, row, 1);
	++row;

	m_stopTxSpin = new QSpinBox(box);
	m_stopTxSpin->setRange(0, 3600);
	m_stopTxSpin->setSuffix(QString::fromLocal8Bit(" s"));
	m_stopTxSpin->setSpecialValueText(QString::fromLocal8Bit("关"));
	m_stopTxSpin->setToolTip(QString::fromLocal8Bit(
		"从开关值变化后的第一帧起计时；到点停发数据帧（状态帧继续）。改值/改回 0 即重新计时"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("停发数据帧"), box), row, 0);
	grid->addWidget(m_stopTxSpin, row, 1);
	++row;

	m_corruptCombo = new QComboBox(box);
	m_corruptCombo->addItem(QString::fromLocal8Bit("关闭"), 0);
	m_corruptCombo->addItem(QString::fromLocal8Bit("CRC（result=1）"), 1);
	m_corruptCombo->addItem(QString::fromLocal8Bit("版本（result=2）"), 2);
	m_corruptCombo->addItem(QString::fromLocal8Bit("长度（result=1）"), 3);
	m_corruptCombo->setToolTip(QString::fromLocal8Bit(
		"在 commit 校验前破坏内存装配副本；失败不落盘。长度模式协议无专用结果码，回 1"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("配置损坏"), box), row, 0);
	grid->addWidget(m_corruptCombo, row, 1);
	++row;

	m_bpSpin = new QSpinBox(box);
	m_bpSpin->setRange(0, 16);
	m_bpSpin->setValue(5);
	m_bpSpin->setToolTip(QString::fromLocal8Bit(
		"运行中立即重登记程序点（不碰 boot/config seq）；0 = 全部不登记。默认 5（实机 5 通道）"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("断点上限"), box), row, 0);
	grid->addWidget(m_bpSpin, row, 1);
	++row;

	QWidget *missBox = new QWidget(box);
	QHBoxLayout *missLay = new QHBoxLayout(missBox);
	missLay->setContentsMargins(0, 0, 0, 0);
	missLay->setSpacing(6);
	for (int i = 0; i < 5; ++i)
	{
		m_miss[i] = new QCheckBox(QString::fromLatin1("PP%1").arg(i), missBox);
		m_miss[i]->setToolTip(QString::fromLocal8Bit(
			"命中回调直接跳过：不记命中、不喂 MissWatch → 连续 8 拍后降级（单向，不自动恢复）"));
		missLay->addWidget(m_miss[i]);
	}
	missLay->addStretch(1);
	grid->addWidget(new QLabel(QString::fromLocal8Bit("抑制命中"), box), row, 0);
	grid->addWidget(missBox, row, 1);
	++row;

	m_halfCheck = new QCheckBox(QString::fromLocal8Bit("NVM 半写（写一半即失败，active 不动）"), box);
	m_halfCheck->setToolTip(QString::fromLocal8Bit(
		"每次 commit 只写一半就返回 ErrIo；active.txt 不动，重启仍读旧块"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("NVM"), box), row, 0);
	grid->addWidget(m_halfCheck, row, 1);
	++row;

	QWidget *noAckBox = new QWidget(box);
	QHBoxLayout *noAckLay = new QHBoxLayout(noAckBox);
	noAckLay->setContentsMargins(0, 0, 0, 0);
	noAckLay->setSpacing(6);
	m_noAckCombo = new QComboBox(noAckBox);
	m_noAckCombo->addItem(QString::fromLocal8Bit("关闭"));
	m_noAckCombo->addItem(QString::fromLocal8Bit("全部不回"));
	m_noAckCombo->addItem(QString::fromLocal8Bit("仅第 N 片"));
	m_noAckFragSpin = new QSpinBox(noAckBox);
	m_noAckFragSpin->setRange(1, 16);
	m_noAckFragSpin->setValue(2);
	m_noAckFragSpin->setPrefix(QString::fromLocal8Bit("第 "));
	m_noAckFragSpin->setSuffix(QString::fromLocal8Bit(" 片"));
	m_noAckFragSpin->setEnabled(false);
	m_noAckCombo->setToolTip(QString::fromLocal8Bit(
		"“仅第 N 片”只丢一次（丢后目标机自动归 0），用于 TC-TS-04 的分片重传"));
	noAckLay->addWidget(m_noAckCombo);
	noAckLay->addWidget(m_noAckFragSpin);
	noAckLay->addStretch(1);
	grid->addWidget(new QLabel(QString::fromLocal8Bit("不应答 CfgAck"), box), row, 0);
	grid->addWidget(noAckBox, row, 1);
	++row;

	m_wrongSeqCheck = new QCheckBox(QString::fromLocal8Bit("CfgAck 的 seq + 1"), box);
	m_wrongSeqCheck->setToolTip(QString::fromLocal8Bit("错 seq 让上位机判为“仍是旧配置”，用于 TC-TS-06"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("seq 错位"), box), row, 0);
	grid->addWidget(m_wrongSeqCheck, row, 1);
	++row;

	m_delaySpin = new QSpinBox(box);
	m_delaySpin->setRange(0, 5000);
	m_delaySpin->setSuffix(QString::fromLocal8Bit(" ms"));
	m_delaySpin->setToolTip(QString::fromLocal8Bit("所有 CfgAck 延迟发送（允许乱序）"));
	grid->addWidget(new QLabel(QString::fromLocal8Bit("ack 延迟"), box), row, 0);
	grid->addWidget(m_delaySpin, row, 1);
	++row;

	QHBoxLayout *btnLay = new QHBoxLayout();
	btnLay->setSpacing(8);
	m_applyButton = new QPushButton(QString::fromLocal8Bit("应用"), box);
	m_applyButton->setToolTip(QString::fromLocal8Bit("把当前面板值下发到“目标”所选的 CPU（全部 = 6 台）"));
	m_resetButton = new QPushButton(QString::fromLocal8Bit("全部关闭并恢复"), box);
	m_resetButton->setToolTip(QString::fromLocal8Bit("所有 CPU 关闭故障并恢复默认（bpLimit=8）"));
	btnLay->addWidget(m_applyButton);
	btnLay->addWidget(m_resetButton);
	btnLay->addStretch(1);
	grid->addLayout(btnLay, row, 0, 1, 2);
	++row;

	grid->setColumnStretch(1, 1);
	root->addWidget(box);

	m_statusLabel = new QLabel(QString::fromLocal8Bit(
		"就绪：开关默认关闭，bpLimit=8"), this);
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setMinimumHeight(36);
	m_statusLabel->setStyleSheet(QString::fromLatin1(
		"color:#333;background:#F3F3F3;border:1px solid #DDDDDD;padding:4px;"));
	root->addWidget(m_statusLabel);

	m_statsLabel = new QLabel(QString::fromLocal8Bit("故障计数：等待实例启动"), this);
	m_statsLabel->setWordWrap(true);
	m_statsLabel->setStyleSheet(QString::fromLatin1(
		"color:#333;background:#FAFAFA;border:1px solid #E5E5E5;padding:4px;"));
	root->addWidget(m_statsLabel);

	QLabel *hint = new QLabel(QString::fromLocal8Bit(
		"提示：“仅第 N 片”丢一次后目标机自动关闭；故障计数每 500 ms 刷新。\n"
		"开关不持久化，实例重建/进程重启后回默认。"), this);
	hint->setWordWrap(true);
	hint->setStyleSheet(QString::fromLatin1("color:#666666;"));
	root->addWidget(hint);
	root->addStretch(1);

	connect(m_cpuCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
			this, &TsFaultPanel::onCpuChanged);
	connect(m_noAckCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
			this, &TsFaultPanel::onNoAckModeChanged);
	connect(m_applyButton, &QPushButton::clicked, this, &TsFaultPanel::onApplyClicked);
	connect(m_resetButton, &QPushButton::clicked, this, &TsFaultPanel::onResetAllClicked);
}

TsFaultPanel::Values TsFaultPanel::readWidgets() const
{
	Values v;
	v.dropRate = m_dropSpin->value();
	v.stopTxSec = m_stopTxSpin->value();
	v.corruptMode = m_corruptCombo->currentData().toInt();
	v.bpLimit = m_bpSpin->value();
	v.missMask = 0;
	for (int i = 0; i < 5; ++i)
	{
		if (m_miss[i]->isChecked())
		{
			v.missMask |= (1u << i);
		}
	}
	v.halfWrite = m_halfCheck->isChecked();

	const int na = m_noAckCombo->currentIndex();
	v.noAckMode = (na == 0) ? 0 : ((na == 1) ? -1 : m_noAckFragSpin->value());

	v.wrongSeq = m_wrongSeqCheck->isChecked();
	v.ackDelayMs = m_delaySpin->value();
	return v;
}

void TsFaultPanel::writeWidgets(const Values &v)
{
	QSignalBlocker b1(m_dropSpin);
	QSignalBlocker b2(m_stopTxSpin);
	QSignalBlocker b3(m_corruptCombo);
	QSignalBlocker b4(m_bpSpin);
	QSignalBlocker b5(m_halfCheck);
	QSignalBlocker b6(m_noAckCombo);
	QSignalBlocker b7(m_noAckFragSpin);
	QSignalBlocker b8(m_wrongSeqCheck);
	QSignalBlocker b9(m_delaySpin);

	m_dropSpin->setValue(v.dropRate);
	m_stopTxSpin->setValue(v.stopTxSec);
	m_corruptCombo->setCurrentIndex(m_corruptCombo->findData(v.corruptMode));
	m_bpSpin->setValue(v.bpLimit);
	for (int i = 0; i < 5; ++i)
	{
		QSignalBlocker b(m_miss[i]);
		m_miss[i]->setChecked((v.missMask & (1u << i)) != 0);
	}
	m_halfCheck->setChecked(v.halfWrite);
	m_noAckCombo->setCurrentIndex((v.noAckMode == -1) ? 1 : ((v.noAckMode > 0) ? 2 : 0));
	m_noAckFragSpin->setValue((v.noAckMode > 0) ? v.noAckMode : 2);
	m_noAckFragSpin->setEnabled(v.noAckMode > 0);
	m_wrongSeqCheck->setChecked(v.wrongSeq);
	m_delaySpin->setValue(v.ackDelayMs);
}

void TsFaultPanel::loadValues(int sel)
{
	if (sel < 0 || sel >= 7)
	{
		return;
	}
	writeWidgets(m_values[sel]);
}

void TsFaultPanel::storeValues(int sel)
{
	if (sel < 0 || sel >= 7)
	{
		return;
	}
	m_values[sel] = readWidgets();
}

void TsFaultPanel::onCpuChanged(int index)
{
	if (index == m_lastSel)
	{
		return;
	}

	/* 切换只暂存草稿，不下发 */
	storeValues(m_lastSel);
	m_lastSel = index;
	loadValues(index);

	const QString target = (index == 0)
		? QString::fromLocal8Bit("全部 CPU")
		: QString::fromLatin1("CPU%1").arg(index - 1);
	setStatus(QString::fromLocal8Bit(
		"已切换到 %1：显示该目标上次应用的值；点「应用」才下发").arg(target));
	emit cpuSelectionChanged(selectedCpu());
}

void TsFaultPanel::onNoAckModeChanged(int index)
{
	m_noAckFragSpin->setEnabled(index == 2);
}

void TsFaultPanel::onApplyClicked()
{
	const int index = m_cpuCombo->currentIndex();
	storeValues(index);
	const Values v = m_values[index];
	const int sel = selectedCpu();

	emit applyRequested(sel, v.dropRate, v.stopTxSec, v.corruptMode, v.bpLimit,
						v.missMask, v.halfWrite, v.noAckMode, v.wrongSeq, v.ackDelayMs);

	const QString target = (sel < 0)
		? QString::fromLocal8Bit("全部 CPU")
		: QString::fromLatin1("CPU%1").arg(sel);
	setStatus(QString::fromLocal8Bit(
		"已下发到 %1：drop=%2% stopTx=%3s corrupt=%4 bpLimit=%5 noAck=%6 delay=%7ms")
		.arg(target).arg(v.dropRate).arg(v.stopTxSec).arg(v.corruptMode)
		.arg(v.bpLimit)
		.arg(v.noAckMode == -1 ? QString::fromLocal8Bit("全部")
			 : (v.noAckMode == 0 ? QString::fromLocal8Bit("关")
								  : QString::fromLocal8Bit("仅第 %1 片").arg(v.noAckMode)))
		.arg(v.ackDelayMs));
}

void TsFaultPanel::onResetAllClicked()
{
	for (int i = 0; i < 7; ++i)
	{
		m_values[i] = Values();
	}
	writeWidgets(m_values[m_cpuCombo->currentIndex()]);
	emit resetAllRequested();
	setStatus(QString::fromLocal8Bit(
		"已请求全部 CPU 关闭故障：bpLimit 回 5，其余归零"));
}

int TsFaultPanel::selectedCpu() const
{
	return m_cpuCombo->currentIndex() - 1;
}

void TsFaultPanel::setSelectedCpu(int cpuId)
{
	if (m_cpuCombo == NULL)
	{
		return;
	}
	const int targetIndex = (cpuId >= 0 && cpuId < 6) ? (cpuId + 1) : 0;
	if (m_cpuCombo->currentIndex() != targetIndex)
	{
		m_cpuCombo->setCurrentIndex(targetIndex);
	}
}

void TsFaultPanel::setStatsText(const QString &text)
{
	m_statsLabel->setText(text);
}

void TsFaultPanel::resetToDefaults()
{
	for (int i = 0; i < 7; ++i)
	{
		m_values[i] = Values();
	}
	writeWidgets(m_values[m_cpuCombo->currentIndex()]);
	setStatus(QString::fromLocal8Bit(
		"实例已重建：故障开关回默认值（未下发）"));
}

void TsFaultPanel::setStatus(const QString &text)
{
	m_statusLabel->setText(text);
}
