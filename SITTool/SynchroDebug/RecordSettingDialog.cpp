#include "RecordSettingDialog.h"

#include "../SITToolTools.h"
#include "SynchroDebugManagerUI.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

/* ---- 设置持久化：configs/SITTool.ini [Record] ---- */

static QString recordSettingIniPath()
{
	return QString::fromLatin1("%1/SITTool.ini").arg(ApplicationTools::getConfigPath());
}

static QSettings *openRecordSettings()
{
	QSettings *s = new QSettings(recordSettingIniPath(), QSettings::IniFormat);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	s->setIniCodec("UTF-8");
#endif
	return s;
}

QString recordSettingDefaultRootDir()
{
	return QString::fromLatin1("%1/record").arg(ApplicationTools::getConfigPath());
}

QString recordSettingRootDir()
{
	QSettings *s = openRecordSettings();
	const QString value = s->value(QString::fromLatin1("Record/rootDir")).toString().trimmed();
	delete s;
	if (value.isEmpty())
	{
		return recordSettingDefaultRootDir();
	}
	return QDir::fromNativeSeparators(value);
}

void recordSettingSetRootDir(const QString &dir)
{
	const QString normalized = QDir::fromNativeSeparators(dir.trimmed());
	QSettings *s = openRecordSettings();
	if (normalized.isEmpty())
	{
		s->remove(QString::fromLatin1("Record/rootDir"));
	}
	else
	{
		s->setValue(QString::fromLatin1("Record/rootDir"), normalized);
	}
	s->sync();
	delete s;
}

bool recordSettingAutoExportCsv()
{
	QSettings *s = openRecordSettings();
	const bool on = s->value(QString::fromLatin1("Record/autoExportCsv"), false).toBool();
	delete s;
	return on;
}

void recordSettingSetAutoExportCsv(bool on)
{
	QSettings *s = openRecordSettings();
	s->setValue(QString::fromLatin1("Record/autoExportCsv"), on);
	s->sync();
	delete s;
}

bool recordSettingAutoStartAfterDownload()
{
	QSettings *s = openRecordSettings();
	const bool on = s->value(QString::fromLatin1("Record/autoStartAfterDownload"), false).toBool();
	delete s;
	return on;
}

void recordSettingSetAutoStartAfterDownload(bool on)
{
	QSettings *s = openRecordSettings();
	s->setValue(QString::fromLatin1("Record/autoStartAfterDownload"), on);
	s->sync();
	delete s;
}

/* ---- 对话框 ---- */

RecordSettingDialog::RecordSettingDialog(SynchroDebugManagerUI *manager, QWidget *parent)
	: QDialog(parent)
	, mp_manager(manager)
{
	setWindowTitle(QString::fromLocal8Bit("记录设置"));
	resize(880, 600);

	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(10, 10, 10, 10);
	mainLayout->setSpacing(8);

	/* 记录根目录 */
	QGroupBox *rootGroup = new QGroupBox(QString::fromLocal8Bit("记录根目录"), this);
	QHBoxLayout *rootLayout = new QHBoxLayout(rootGroup);
	mp_rootEdit = new QLineEdit(rootGroup);
	mp_rootEdit->setReadOnly(true);
	mp_rootEdit->setText(QDir::toNativeSeparators(recordSettingRootDir()));
	QPushButton *browseBtn = new QPushButton(QString::fromLocal8Bit("浏览…"), rootGroup);
	QPushButton *defaultBtn = new QPushButton(QString::fromLocal8Bit("恢复默认"), rootGroup);
	QPushButton *openRootBtn = new QPushButton(QString::fromLocal8Bit("打开目录"), rootGroup);
	rootLayout->addWidget(mp_rootEdit, 1);
	rootLayout->addWidget(browseBtn);
	rootLayout->addWidget(defaultBtn);
	rootLayout->addWidget(openRootBtn);
	mainLayout->addWidget(rootGroup);

	/* 自动导出 */
	mp_autoExportCheck = new QCheckBox(QString::fromLocal8Bit("停止记录后自动导出 CSV（在当前记录目录生成各台 <CPU>.csv）"), this);
	mp_autoExportCheck->setChecked(recordSettingAutoExportCsv());
	mainLayout->addWidget(mp_autoExportCheck);

	/* R4：下发配置后自动开始记录（时机 4A） */
	{
		QCheckBox *autoStartCheck = new QCheckBox(QString::fromLocal8Bit("下发配置后自动开始记录"), this);
		autoStartCheck->setChecked(recordSettingAutoStartAfterDownload());
		mainLayout->addWidget(autoStartCheck);
		QLabel *autoStartHint = new QLabel(QString::fromLocal8Bit(
			"开启后，配置下发成功且目标机重启配置生效时将自动静默开始记录。"), this);
		autoStartHint->setStyleSheet(QString::fromLatin1("color:#888888;"));
		autoStartHint->setContentsMargins(22, 0, 0, 0);
		mainLayout->addWidget(autoStartHint);
		connect(autoStartCheck, &QCheckBox::toggled, this, [](bool checked) {
			recordSettingSetAutoStartAfterDownload(checked);
		});
	}

	/* 记录范围（只读） */
	QGroupBox *scopeGroup = new QGroupBox(QString::fromLocal8Bit("记录范围（只读）"), this);
	QVBoxLayout *scopeLayout = new QVBoxLayout(scopeGroup);
	mp_scopeLabel = new QLabel(scopeGroup);
	mp_scopeLabel->setWordWrap(true);
	mp_scopeLabel->setText(mp_manager != nullptr
		? mp_manager->recordScopeSummary()
		: QString::fromLocal8Bit("尚未下发配置，暂无可记录的槽位"));
	scopeLayout->addWidget(mp_scopeLabel);
	mainLayout->addWidget(scopeGroup);

	/* 历史记录列表 */
	QGroupBox *historyGroup = new QGroupBox(QString::fromLocal8Bit("历史记录"), this);
	QVBoxLayout *historyLayout = new QVBoxLayout(historyGroup);

	mp_historyTable = new QTableWidget(historyGroup);
	mp_historyTable->setColumnCount(5);
	mp_historyTable->setHorizontalHeaderLabels(QStringList()
		<< QString::fromLocal8Bit("目录名")
		<< QString::fromLocal8Bit("记录时间")
		<< QString::fromLocal8Bit("CPU 台数")
		<< QString::fromLocal8Bit("总条数")
		<< QString::fromLocal8Bit("已生成 CSV"));
	mp_historyTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	mp_historyTable->setSelectionMode(QAbstractItemView::SingleSelection);
	mp_historyTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	mp_historyTable->verticalHeader()->setVisible(false);
	mp_historyTable->horizontalHeader()->setStretchLastSection(true);
	mp_historyTable->setColumnWidth(0, 180);
	mp_historyTable->setColumnWidth(1, 200);
	mp_historyTable->setColumnWidth(2, 80);
	mp_historyTable->setColumnWidth(3, 100);
	historyLayout->addWidget(mp_historyTable);

	QHBoxLayout *buttonLayout = new QHBoxLayout();
	QPushButton *openBtn = new QPushButton(QString::fromLocal8Bit("打开目录"), historyGroup);
	QPushButton *exportBtn = new QPushButton(QString::fromLocal8Bit("导出 CSV…"), historyGroup);
	QPushButton *replayBtn = new QPushButton(QString::fromLocal8Bit("加载回放"), historyGroup);
	QPushButton *refreshBtn = new QPushButton(QString::fromLocal8Bit("刷新"), historyGroup);
	buttonLayout->addWidget(openBtn);
	buttonLayout->addWidget(exportBtn);
	buttonLayout->addWidget(replayBtn);
	buttonLayout->addWidget(refreshBtn);
	buttonLayout->addStretch(1);
	historyLayout->addLayout(buttonLayout);
	mainLayout->addWidget(historyGroup, 1);

	QHBoxLayout *bottomLayout = new QHBoxLayout();
	bottomLayout->addStretch(1);
	QPushButton *closeBtn = new QPushButton(QString::fromLocal8Bit("关闭"), this);
	bottomLayout->addWidget(closeBtn);
	mainLayout->addLayout(bottomLayout);

	connect(browseBtn, &QPushButton::clicked, this, [this]() { chooseRootDir(); });
	connect(defaultBtn, &QPushButton::clicked, this, [this]() { restoreDefaultRootDir(); });
	connect(openRootBtn, &QPushButton::clicked, this, [this]() {
		openDirectory(recordSettingRootDir());
	});
	connect(mp_autoExportCheck, &QCheckBox::toggled, this, [](bool checked) {
		recordSettingSetAutoExportCsv(checked);
	});
	connect(openBtn, &QPushButton::clicked, this, [this]() {
		const QString dir = selectedRecordDir();
		if (dir.isEmpty())
		{
			QMessageBox::information(this, QString::fromLocal8Bit("历史记录"),
				QString::fromLocal8Bit("请先在历史记录列表中选中一条记录。"));
			return;
		}
		openDirectory(dir);
	});
	connect(exportBtn, &QPushButton::clicked, this, [this]() { onExportCsv(); });
	connect(replayBtn, &QPushButton::clicked, this, [this]() { onLoadReplay(); });
	connect(refreshBtn, &QPushButton::clicked, this, [this]() { refreshHistoryList(); });
	connect(closeBtn, &QPushButton::clicked, this, [this]() { accept(); });
	connect(mp_historyTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int /*col*/) {
		QTableWidgetItem *item = mp_historyTable->item(row, 0);
		if (item != nullptr)
		{
			openDirectory(item->data(Qt::UserRole).toString());
		}
	});

	refreshHistoryList();
}

RecordSettingDialog::~RecordSettingDialog()
{
}

void RecordSettingDialog::refreshHistoryList()
{
	if (mp_historyTable == nullptr)
	{
		return;
	}
	mp_historyTable->setRowCount(0);

	const QString root = recordSettingRootDir();
	QDir rootDir(root);
	if (!rootDir.exists())
	{
		return;
	}

	/* 一级子目录；时间戳目录名按字典序即时间序，倒序显示（最新在前） */
	const QFileInfoList subs = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
	for (int i = subs.size() - 1; i >= 0; --i)
	{
		const QFileInfo &fi = subs.at(i);
		const QString dirPath = fi.absoluteFilePath();
		const QString dirName = fi.fileName();

		bool hasJson = false;
		QString timeText;
		int cpuCount = 0;
		int totalEntries = 0;
		int csvCount = 0;
		bool csvApplicable = true;

		QFile jf(QString::fromLatin1("%1/record.json").arg(dirPath));
		if (!jf.exists())
		{
			timeText = QString::fromLocal8Bit("无 record.json");
			cpuCount = -1;
			totalEntries = -1;
			csvApplicable = false;
		}
		else if (!jf.open(QIODevice::ReadOnly))
		{
			timeText = QString::fromLocal8Bit("无 record.json");
			cpuCount = -1;
			totalEntries = -1;
			csvApplicable = false;
		}
		else
		{
			const QByteArray raw = jf.readAll();
			jf.close();
			const QJsonDocument doc = QJsonDocument::fromJson(raw);
			if (!doc.isObject())
			{
				timeText = QString::fromLocal8Bit("record.json 无法解析");
				cpuCount = -1;
				totalEntries = -1;
				csvApplicable = false;
			}
			else
			{
				hasJson = true;
				const QJsonObject rootObj = doc.object();
				timeText = rootObj.value(QString::fromLatin1("recordTime")).toString();
				if (timeText.isEmpty())
				{
					timeText = dirName;
				}
				else
				{
					timeText.replace(QChar('T'), QChar(' '));
				}
				const QJsonArray cpus = rootObj.value(QString::fromLatin1("cpus")).toArray();
				cpuCount = cpus.size();
				totalEntries = rootObj.value(QString::fromLatin1("totalEntries")).toInt(0);
				if (!rootObj.contains(QString::fromLatin1("totalEntries")))
				{
					for (int c = 0; c < cpus.size(); ++c)
					{
						totalEntries += cpus.at(c).toObject().value(QString::fromLatin1("entries")).toInt(0);
					}
				}
				for (int c = 0; c < cpus.size(); ++c)
				{
					const QString cpuName = cpus.at(c).toObject().value(QString::fromLatin1("cpu")).toString();
					if (!cpuName.isEmpty()
						&& QFile::exists(QString::fromLatin1("%1/%2.csv").arg(dirPath, cpuName)))
					{
						++csvCount;
					}
				}
			}
		}

		QString csvText;
		if (hasJson)
		{
			if (cpuCount > 0 && csvCount >= cpuCount)
			{
				csvText = QString::fromLocal8Bit("是");
			}
			else if (csvCount > 0)
			{
				csvText = QString::fromLocal8Bit("部分（%1/%2）").arg(csvCount).arg(cpuCount);
			}
			else
			{
				csvText = QString::fromLocal8Bit("否");
			}
		}
		else if (!csvApplicable)
		{
			/* 无/坏 record.json：按目录内是否已有 .csv 粗略判断 */
			const QStringList csvs = QDir(dirPath).entryList(QStringList() << QString::fromLatin1("*.csv"), QDir::Files);
			csvText = csvs.isEmpty() ? QString::fromLocal8Bit("否") : QString::fromLocal8Bit("是");
		}

		const int row = mp_historyTable->rowCount();
		mp_historyTable->insertRow(row);

		QTableWidgetItem *nameItem = new QTableWidgetItem(dirName);
		nameItem->setData(Qt::UserRole, QDir::cleanPath(dirPath));
		mp_historyTable->setItem(row, 0, nameItem);
		mp_historyTable->setItem(row, 1, new QTableWidgetItem(timeText));
		mp_historyTable->setItem(row, 2, new QTableWidgetItem(
			hasJson ? QString::number(cpuCount) : QString::fromLocal8Bit("—")));
		mp_historyTable->setItem(row, 3, new QTableWidgetItem(
			hasJson ? QString::number(totalEntries) : QString::fromLocal8Bit("—")));
		mp_historyTable->setItem(row, 4, new QTableWidgetItem(csvText));
	}
}

QString RecordSettingDialog::selectedRecordDir() const
{
	if (mp_historyTable == nullptr)
	{
		return QString();
	}
	const int row = mp_historyTable->currentRow();
	if (row < 0)
	{
		return QString();
	}
	QTableWidgetItem *item = mp_historyTable->item(row, 0);
	return item != nullptr ? QDir::fromNativeSeparators(item->data(Qt::UserRole).toString()) : QString();
}

void RecordSettingDialog::openDirectory(const QString &dir)
{
	if (dir.isEmpty())
	{
		return;
	}
	if (!QDir(dir).exists())
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("打开目录"),
			QString::fromLocal8Bit("目录不存在：\n%1").arg(QDir::toNativeSeparators(dir)));
		return;
	}
	QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void RecordSettingDialog::chooseRootDir()
{
	const QString startDir = recordSettingRootDir();
	const QString dir = QFileDialog::getExistingDirectory(this,
		QString::fromLocal8Bit("选择记录根目录"), startDir);
	if (dir.isEmpty())
	{
		return;
	}
	recordSettingSetRootDir(dir);
	mp_rootEdit->setText(QDir::toNativeSeparators(recordSettingRootDir()));
	refreshHistoryList();
}

void RecordSettingDialog::restoreDefaultRootDir()
{
	const QString def = recordSettingDefaultRootDir();
	recordSettingSetRootDir(def);
	mp_rootEdit->setText(QDir::toNativeSeparators(def));
	refreshHistoryList();
}

void RecordSettingDialog::onExportCsv()
{
	const QString dir = selectedRecordDir();
	if (dir.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("历史记录"),
			QString::fromLocal8Bit("请先在历史记录列表中选中一条记录。"));
		return;
	}
	if (mp_manager != nullptr)
	{
		mp_manager->exportHistoryRecordingCsv(dir);
	}
	refreshHistoryList();
}

void RecordSettingDialog::onLoadReplay()
{
	const QString dir = selectedRecordDir();
	if (dir.isEmpty())
	{
		QMessageBox::information(this, QString::fromLocal8Bit("历史记录"),
			QString::fromLocal8Bit("请先在历史记录列表中选中一条记录。"));
		return;
	}
	if (mp_manager == nullptr)
	{
		return;
	}
	accept();
	mp_manager->loadReplayFromRecordDir(dir);
}
