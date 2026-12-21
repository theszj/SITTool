#include <QFileDialog>
#include <QFileInfo>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QEventLoop>
#include <QEvent>
#include <QMouseEvent>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QTableWidget>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDirIterator>
#include <QMessageBox>
#include <QColor>
#include <QBrush>
#include <QFont>

#include "ElfFileChoiceUI.h"
#include "SITToolForward.h"
#include "../SITToolTools.h"
#include "../data/DataManager.h"
#include "../SITTool.h"
#include "ElfData/ElfInfoTool.h"
#include "ElfData/ElfTool.h"
#include "ElfData/ElfFileInfo.h"
#include "ElfData/ElfDataManager.h"
#include "ElfData/ElfParseTool.h"

namespace
{
	/* 列 0 = 文件名，列 1 = 状态 */
	const int kColName = 0;
	const int kColState = 1;
}

ElfFileChoiceUI::ElfFileChoiceUI(QWidget *parent)
	: QDialog(parent)
{
	ui.setupUi(this);

	buildStatusRow();
	initUI();
	initConnects();

	m_lastElfBrowseDir = QString::fromLocal8Bit("%1/%2/%3").arg(ApplicationTools::getCurrentAppDir()).arg("configs").arg("ElfFile");
	updateOkButtonState();

	/* 打开就先算一遍状态：用户不用点任何按钮就知道"哪几份要重建、哪几份已经是好的" */
	refreshAllStatus();
}

ElfFileChoiceUI::~ElfFileChoiceUI()
{

}

/* ------------------------------------------------------------------
 * 底部状态条
 * ------------------------------------------------------------------ */
void ElfFileChoiceUI::buildStatusRow()
{
	mp_statusLabel = new QLabel(this);
	mp_statusLabel->setWordWrap(true);
	mp_statusLabel->setText(QString::fromLocal8Bit("就绪。"));

	mp_progressBar = new QProgressBar(this);
	mp_progressBar->setMaximumWidth(240);
	mp_progressBar->setVisible(false);
	mp_progressBar->setTextVisible(true);
	mp_progressBar->setFormat(QString::fromLocal8Bit("%v/%m"));

	QHBoxLayout *statusRow = new QHBoxLayout();
	statusRow->addWidget(mp_statusLabel, 1);
	statusRow->addWidget(mp_progressBar, 0);

	/* .ui 里的布局是 [tabWidget, 按钮行]，把状态条插在两者之间（索引 1） */
	ui.verticalLayout->insertLayout(1, statusRow);
}

void ElfFileChoiceUI::setGlobalStatus(const QString &text, int done, int total)
{
	if (mp_statusLabel != nullptr)
	{
		mp_statusLabel->setText(text);
	}

	if (mp_progressBar != nullptr)
	{
		if (total > 0)
		{
			mp_progressBar->setRange(0, total);
			mp_progressBar->setValue(done < 0 ? 0 : done);
			mp_progressBar->setVisible(true);
		}
		else
		{
			mp_progressBar->setVisible(false);
		}
	}
}

/* 只刷界面、不处理鼠标键盘 —— 防止"解析途中再点一次确认/取消"重入。
   但绘制事件照常处理，所以状态文字与进度条能立刻看见。 */
void ElfFileChoiceUI::pumpUi()
{
	QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

int ElfFileChoiceUI::tabIndexOf(const QString &cpuName) const
{
	for (int i = 0; i < ui.tabWidget->count(); ++i)
	{
		if (ui.tabWidget->tabText(i) == cpuName)
		{
			return i;
		}
	}
	return -1;
}

QString ElfFileChoiceUI::elfPathAt(const QString &cpuName, int row) const
{
	const QStringList list = m_elfMap.value(cpuName);
	if (row < 0 || row >= list.size())
	{
		return QString();
	}
	return list.at(row);
}

/* ------------------------------------------------------------------
 * 状态判定（纯看磁盘，不信内存里的旧状态）
 * ------------------------------------------------------------------ */
ElfFileChoiceUI::ElfRowState ElfFileChoiceUI::computeRowState(const QString &cpuName, int row, QString *detail) const
{
	if (detail != nullptr)
	{
		detail->clear();
	}

	const QString elfFilePath = elfPathAt(cpuName, row);
	if (elfFilePath.isEmpty())
	{
		return ERSNotParsed;
	}

	QFileInfo fileInfo(elfFilePath);

	/* 产物路径必须带 CPU 子目录（ParseXML/<CPU>/<elf>.xml）。
	   旧代码用的是平铺路径，永远指向不存在的文件 —— 于是"是否已解析"恒为否，
	   每次点确认都会全量重解析。 */
	const QString xmlPath = getElfFileInfoXmlPath(cpuName, fileInfo.baseName());
	if (!QFile::exists(xmlPath))
	{
		return ERSNotParsed;
	}

	const ElfXmlHeadInfo head = readElfXmlHead(xmlPath);
	if (!head.ok)
	{
		if (detail != nullptr)
		{
			*detail = QString::fromLocal8Bit("解析产物损坏或无法读取：%1").arg(xmlPath);
		}
		return ERSNotParsed;		// 坏的当没有，点确认会重建
	}

	const QString elfModified = fileInfo.lastModified().toString("yyyy-MM-dd hh:mm:ss");
	if (head.modifiedTime != elfModified || head.filePath != fileInfo.absoluteFilePath())
	{
		if (detail != nullptr)
		{
			*detail = QString::fromLocal8Bit("ELF 文件已变化（解析时：%1，现在：%2）")
				.arg(head.modifiedTime).arg(elfModified);
		}
		return ERSStale;
	}

	if (head.parserVersion != CurrentElfParseVersion)
	{
		if (detail != nullptr)
		{
			*detail = QString::fromLocal8Bit("解析规则已升级（版本 %1 → %2），需要重建")
				.arg(head.parserVersion).arg(CurrentElfParseVersion);
		}
		return ERSStale;
	}

	return ERSParsed;
}

void ElfFileChoiceUI::refreshAllStatus()
{
	int parsed = 0;
	int stale = 0;
	int notParsed = 0;

	const QStringList cpuNames = m_elfTableMap.keys();
	for (int i = 0; i < cpuNames.size(); ++i)
	{
		const QString &cpuName = cpuNames.at(i);
		QTableWidget *table = m_elfTableMap.value(cpuName, nullptr);
		if (table == nullptr)
		{
			continue;
		}

		for (int row = 0; row < table->rowCount(); ++row)
		{
			QString detail;
			const ElfRowState state = computeRowState(cpuName, row, &detail);
			setRowStatus(cpuName, row, state, detail);

			if (state == ERSParsed)
			{
				++parsed;
			}
			else if (state == ERSStale)
			{
				++stale;
			}
			else if (state == ERSNotParsed)
			{
				++notParsed;
			}
		}
	}

	const int total = parsed + stale + notParsed;
	if (total == 0)
	{
		setGlobalStatus(QString::fromLocal8Bit("没有找到 ELF 文件：请检查各 CPU 的 ELF 路径。"));
		return;
	}

	setGlobalStatus(QString::fromLocal8Bit(
		"共 %1 份 ELF：已解析 %2，待重建 %3（ELF 变过或解析规则升级），未解析 %4。点「确认」开始解析。")
		.arg(total).arg(parsed).arg(stale).arg(notParsed));
}

void ElfFileChoiceUI::setRowStatus(const QString &cpuName, int row, ElfRowState state, const QString &detail)
{
	QTableWidget *table = m_elfTableMap.value(cpuName, nullptr);
	if (table == nullptr || row < 0 || row >= table->rowCount())
	{
		return;
	}

	QString text;
	QColor color(90, 90, 90);
	QString tip = detail;

	switch (state)
	{
	case ERSParsed:
		text = QString::fromLocal8Bit("已解析");
		color = QColor(26, 127, 55);
		if (tip.isEmpty())
		{
			tip = QString::fromLocal8Bit("解析产物已是最新（规则版本 %1）").arg(CurrentElfParseVersion);
		}
		break;

	case ERSStale:
		text = QString::fromLocal8Bit("待重建");
		color = QColor(180, 83, 9);
		if (tip.isEmpty())
		{
			tip = QString::fromLocal8Bit("解析产物过期，点「确认」重建");
		}
		break;

	case ERSNotParsed:
		text = QString::fromLocal8Bit("未解析");
		color = QColor(110, 110, 110);
		if (tip.isEmpty())
		{
			tip = QString::fromLocal8Bit("还没有解析结果，点「确认」开始解析");
		}
		break;

	case ERSParsing:
		text = QString::fromLocal8Bit("正在解析…");
		color = QColor(20, 90, 180);
		break;

	case ERSFailed:
		text = QString::fromLocal8Bit("解析失败");
		color = QColor(190, 40, 40);
		if (tip.isEmpty())
		{
			tip = QString::fromLocal8Bit("解析失败，详见控制台日志");
		}
		break;

	case ERSInterrupted:
		text = QString::fromLocal8Bit("已中止");
		color = QColor(180, 83, 9);
		if (tip.isEmpty())
		{
			tip = QString::fromLocal8Bit("本次解析被中止，结果未写入缓存（下次可重新解析）");
		}
		break;

	default:
		text = QString::fromLocal8Bit("未知");
		break;
	}

	QTableWidgetItem *stateItem = table->item(row, kColState);
	if (stateItem == nullptr)
	{
		stateItem = new QTableWidgetItem();
		table->setItem(row, kColState, stateItem);
	}
	stateItem->setText(text);
	stateItem->setForeground(QBrush(color));
	stateItem->setToolTip(tip);

	QFont font = stateItem->font();
	font.setBold(state == ERSParsing);
	stateItem->setFont(font);

	/* 行底色：正在解析淡蓝、失败淡红，其余透明 */
	QColor background = Qt::transparent;
	if (state == ERSParsing)
	{
		background = QColor(219, 234, 254);
	}
	else if (state == ERSFailed)
	{
		background = QColor(254, 226, 226);
	}
	for (int c = 0; c < table->columnCount(); ++c)
	{
		if (QTableWidgetItem *item = table->item(row, c))
		{
			item->setBackground(background);
		}
	}

	if (state == ERSParsing)
	{
		table->scrollToItem(stateItem);
	}
}

/* ------------------------------------------------------------------
 * 按钮
 * ------------------------------------------------------------------ */
void ElfFileChoiceUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton*)sender();

	if (button == ui.ok)
	{
		if (m_parsing)
		{
			return;		// 解析中重复点确认：忽略
		}
		startParseAll();
	}
	else if (button == ui.cancel)
	{
		/* 解析途中「取消」= 中止（窗口不关，让你看见"已中止"）；
		   不在解析时就是关闭。注意**不清 m_isOk**：这一轮如果已经成功解析过，
		   缓存与配置早就写盘了，"取消"收不回来，调用方仍应刷新列表。 */
		if (m_parsing)
		{
			requestAbort();
			return;
		}

		this->close();
	}
}

void ElfFileChoiceUI::requestAbort()
{
	if (!m_parsing)
	{
		return;
	}

	m_abortRequested = true;
	setGlobalStatus(QString::fromLocal8Bit("正在中止，请稍候…"));

	if (mp_currentParseTool != nullptr)
	{
		mp_currentParseTool->cancel();		// kill 子进程 + 退出等待循环
	}
}

void ElfFileChoiceUI::closeEvent(QCloseEvent *event)
{
	if (m_parsing)
	{
		/* 解析途中点 X：先中止，等这一轮循环退出后再真正关闭（见 startParseAll 末尾）。
		   直接关会让栈上的 ElfParseTool 与仍在跑的 QProcess 脱节。 */
		m_closeAfterAbort = true;
		requestAbort();
		event->ignore();
		return;
	}

	QDialog::closeEvent(event);
}

void ElfFileChoiceUI::reject()
{
	if (m_parsing)
	{
		m_closeAfterAbort = true;
		requestAbort();
		return;
	}

	QDialog::reject();
}

/* ------------------------------------------------------------------
 * 解析主流程（边解析边刷状态）
 * ------------------------------------------------------------------ */
void ElfFileChoiceUI::startParseAll()
{
	struct ParseJob
	{
		QString cpuName;
		int row = 0;
	};

	/* 先把任务排好队：顺序 = tab 顺序 = 表行顺序，进度条的 i/N 才对得上；
	   从既有 m_elfDirMap 拷贝初始化，避免保存时把隐藏掉的 BFCC 路径丢掉。 */
	QList<ParseJob> jobs;
	QMap<QString, QString> elfPathMap = gp_dataManager->m_elfDirMap;

	for (int i = 0; i < ui.tabWidget->count(); ++i)
	{
		const QString cpuName = ui.tabWidget->tabText(i);
		QLineEdit *edit = m_cpuLineEditMap.value(cpuName, nullptr);
		if (edit != nullptr)
		{
			elfPathMap.insert(cpuName, edit->text());
		}

		QTableWidget *table = m_elfTableMap.value(cpuName, nullptr);
		if (table == nullptr)
		{
			continue;
		}

		for (int row = 0; row < table->rowCount(); ++row)
		{
			ParseJob job;
			job.cpuName = cpuName;
			job.row = row;
			jobs.append(job);
		}
	}

	if (jobs.isEmpty())
	{
		setGlobalStatus(QString::fromLocal8Bit("没有可解析的 ELF：请先在对应 CPU 页选好 ELF 路径。"));
		return;
	}

	m_parsing = true;
	m_abortRequested = false;
	m_closeAfterAbort = false;
	ui.ok->setEnabled(false);
	ui.cancel->setText(QString::fromLocal8Bit("中止"));

	/* 解析期间锁住路径输入与"浏览"：中途改路径会让 m_elfMap 与表格行号错位，
	   主循环里 job.row 就会指到别的文件上。 */
	for (auto it = m_cpuLineEditMap.begin(); it != m_cpuLineEditMap.end(); ++it)
	{
		if (it.value() != nullptr)
		{
			it.value()->setEnabled(false);
		}
	}
	for (int i = 0; i < m_browseButtonList.size(); ++i)
	{
		if (m_browseButtonList.at(i) != nullptr)
		{
			m_browseButtonList.at(i)->setEnabled(false);
		}
	}

	int parsedCount = 0;		// 本次真正解析成功的
	int skippedCount = 0;		// 本来就已经是最新的
	int failedCount = 0;		// 失败
	int abortedCount = 0;		// 中止时剩下的
	bool fatalToolMissing = false;
	QString fatalText;

	for (int i = 0; i < jobs.size(); ++i)
	{
		if (m_abortRequested)
		{
			/* 剩下的全部标"已中止"，让用户知道哪些没做 */
			for (int k = i; k < jobs.size(); ++k)
			{
				setRowStatus(jobs.at(k).cpuName, jobs.at(k).row, ERSInterrupted);
				++abortedCount;
			}
			break;
		}

		const ParseJob &job = jobs.at(i);
		const QString elfFilePath = elfPathAt(job.cpuName, job.row);
		if (elfFilePath.isEmpty())
		{
			continue;
		}

		/* 把当前 CPU 的页切到前面，用户能直接看到"这一份"在解析 */
		const int tabIndex = tabIndexOf(job.cpuName);
		if (tabIndex >= 0 && ui.tabWidget->currentIndex() != tabIndex)
		{
			ui.tabWidget->setCurrentIndex(tabIndex);
		}

		QString stateDetail;
		const ElfRowState stateBefore = computeRowState(job.cpuName, job.row, &stateDetail);
		if (stateBefore == ERSParsed)
		{
			setRowStatus(job.cpuName, job.row, ERSParsed);
			++skippedCount;
			setGlobalStatus(QString::fromLocal8Bit("已是最新，跳过：%1（%2/%3）")
				.arg(QFileInfo(elfFilePath).fileName()).arg(i + 1).arg(jobs.size()), i + 1, jobs.size());
			pumpUi();
			continue;
		}

		setRowStatus(job.cpuName, job.row, ERSParsing);
		setGlobalStatus(QString::fromLocal8Bit("正在解析 %1/%2：%3 / %4（大文件逐个变量取类型，请稍候）")
			.arg(i + 1).arg(jobs.size())
			.arg(job.cpuName)
			.arg(QFileInfo(elfFilePath).fileName()), i, jobs.size());
		pumpUi();

		QFileInfo fileInfo(elfFilePath);
		const QString elfBaseName = fileInfo.baseName();
		ElfDataManager *elfDataManager = ElfDataManager::getInstance();

		/* 需要重建时，先把这一份从内存里"摘"出来（不删），好让解析成功后能换新的；
		   但**不删磁盘上的旧 XML** —— 万一片刻后用户中止/失败，旧缓存还得留着用。
		   换成原子写之后也不需要"先删再写"了。 */
		ElfDataProc *detachedProc = nullptr;
		if (stateBefore == ERSStale)
		{
			detachedProc = elfDataManager->m_elfFileDataProcMap[job.cpuName].take(elfBaseName);
		}

		ElfParseTool elfParseTool;
		mp_currentParseTool = &elfParseTool;
		const bool parseOk = elfParseTool.parseElfInfo(elfFilePath);
		mp_currentParseTool = nullptr;

		if (elfParseTool.isCancelled() || m_abortRequested)
		{
			/* 中止：这一份不落盘，把摘出来的旧解析结果放回去（磁盘上的旧 XML 也还在） */
			if (detachedProc != nullptr)
			{
				elfDataManager->m_elfFileDataProcMap[job.cpuName].insert(elfBaseName, detachedProc);
				detachedProc = nullptr;
			}

			setRowStatus(job.cpuName, job.row, ERSInterrupted);
			++abortedCount;
			for (int k = i + 1; k < jobs.size(); ++k)
			{
				setRowStatus(jobs.at(k).cpuName, jobs.at(k).row, ERSInterrupted);
				++abortedCount;
			}
			break;
		}

		if (!parseOk)
		{
			if (detachedProc != nullptr)
			{
				elfDataManager->m_elfFileDataProcMap[job.cpuName].insert(elfBaseName, detachedProc);
				detachedProc = nullptr;
			}

			setRowStatus(job.cpuName, job.row, ERSFailed, elfParseTool.lastErrorText());
			++failedCount;

			const ElfParseTool::ElfParseErrorCode code = elfParseTool.lastErrorCode();
			if (code == ElfParseTool::EPE_ReadelfMissing || code == ElfParseTool::EPE_GdbMissing)
			{
				/* 工具链缺失：后面每一份都会同样失败，别再一个个弹框了 */
				fatalToolMissing = true;
				fatalText = elfParseTool.lastErrorText();
				for (int k = i + 1; k < jobs.size(); ++k)
				{
					setRowStatus(jobs.at(k).cpuName, jobs.at(k).row, ERSNotParsed);
				}
				break;
			}

			setGlobalStatus(QString::fromLocal8Bit("解析失败：%1 —— %2")
				.arg(fileInfo.fileName()).arg(elfParseTool.lastErrorText()), i + 1, jobs.size());
			pumpUi();
			continue;
		}

		/* 成功：写盘（原子写）+ 注册到内存 */
		ElfFileInfo elfFileInfo = elfParseTool.getElfFileInfo();
		elfFileInfo.m_cpu = job.cpuName;

		/* 路径只有一处来源（带 CPU 子目录），别再各拼一次 */
		const QString saveXml = getElfFileInfoXmlPath(job.cpuName, elfBaseName);
		QDir().mkpath(QFileInfo(saveXml).absolutePath());
		if (!ElfFileInfoXMLManager::saveToXML(elfFileInfo, saveXml))
		{
			/* 写盘失败：把摘出来的旧解析结果放回去，别让这条 CPU 的变量表凭空消失 */
			if (detachedProc != nullptr)
			{
				elfDataManager->m_elfFileDataProcMap[job.cpuName].insert(elfBaseName, detachedProc);
				detachedProc = nullptr;
			}

			setRowStatus(job.cpuName, job.row, ERSFailed,
				QString::fromLocal8Bit("解析成功但写盘失败：%1").arg(saveXml));
			++failedCount;
			continue;
		}

		/* 新的解析结果要进 map：addElfFileInfo 遇到同名 key 不会覆盖，
		   所以必须先把旧的摘掉（上面已经 take 出来了），这里再把旧的销毁。 */
		if (detachedProc != nullptr)
		{
			detachedProc->deleteLater();
			detachedProc = nullptr;
		}

		elfDataManager->addElfFileInfo(elfFileInfo);
		setRowStatus(job.cpuName, job.row, ERSParsed);
		++parsedCount;

		setGlobalStatus(QString::fromLocal8Bit("已完成 %1/%2：%3（候选变量 %4 个）")
			.arg(i + 1).arg(jobs.size())
			.arg(fileInfo.fileName())
			.arg(elfFileInfo.m_gvInfo.m_gvNameInfoList.size()), i + 1, jobs.size());
		pumpUi();
	}

	/* 路径表：没被中止才写回配置（中止等同于"这次没动过"） */
	if (!m_abortRequested)
	{
		ElfInfoXMLManager::saveElfMapToXML(elfPathMap);
		gp_dataManager->m_elfDirMap.clear();
		gp_dataManager->m_elfDirMap = elfPathMap;
	}

	/* 有"解析成功"或"本来就最新"的，就算这一轮有效（调用方据此刷新列表） */
	m_isOk = ((parsedCount + skippedCount) > 0);

	m_parsing = false;
	ui.ok->setEnabled(true);

	/* 解锁路径输入 */
	for (auto it = m_cpuLineEditMap.begin(); it != m_cpuLineEditMap.end(); ++it)
	{
		if (it.value() != nullptr)
		{
			it.value()->setEnabled(true);
		}
	}
	for (int i = 0; i < m_browseButtonList.size(); ++i)
	{
		if (m_browseButtonList.at(i) != nullptr)
		{
			m_browseButtonList.at(i)->setEnabled(true);
		}
	}

	/* 解析过之后，"取消"其实无事可取消（缓存已落盘），改叫"关闭"免得误会 */
	ui.cancel->setText(m_isOk ? QString::fromLocal8Bit("关闭") : QString::fromLocal8Bit("取消"));

	/* 汇总：解析完不自动关窗，状态留在界面上 */
	QString summary = QString::fromLocal8Bit("完成：解析 %1，已是最新 %2，失败 %3")
		.arg(parsedCount).arg(skippedCount).arg(failedCount);
	if (abortedCount > 0)
	{
		summary += QString::fromLocal8Bit("，中止 %1").arg(abortedCount);
	}
	setGlobalStatus(summary);

	if (failedCount > 0 || abortedCount > 0)
	{
		Log::warn(QString::fromLocal8Bit("[ELF] %1").arg(summary));
	}
	else
	{
		Log::info(QString::fromLocal8Bit("[ELF] %1").arg(summary));
	}

	if (fatalToolMissing)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("解析工具缺失"),
			QString::fromLocal8Bit("%1\n\n请确认 configs/Setting 下有 readelf.exe 与 gdb.exe。").arg(fatalText));
	}

	if (m_closeAfterAbort)
	{
		m_closeAfterAbort = false;
		this->close();
	}
}

/* ------------------------------------------------------------------
 * 界面搭建
 * ------------------------------------------------------------------ */
void ElfFileChoiceUI::initUI()
{	
	const bool showBfcc = isBfccVisible();
	for (int i = 0; i < gp_dataManager->m_cpuNameList.size(); i++)
	{
		QString cpuName = gp_dataManager->m_cpuNameList.at(i);
		if (!showBfcc && isBfccName(cpuName))
		{
			continue;
		}

		// 创建新 Tab 页
		QWidget *widget = new QWidget();
		QVBoxLayout *vboxLayout = new QVBoxLayout(widget);

		QGroupBox *elfGroupBox = new QGroupBox(QString::fromLocal8Bit(""), widget);
		QHBoxLayout *elfLayout = new QHBoxLayout(elfGroupBox);

		//elf信息
		QTableWidget *elfTableWidget = new QTableWidget(widget);
		elfTableWidget->setColumnCount(2);
		QStringList verticalHeaderLabels = { QString::fromLocal8Bit("文件名"), QString::fromLocal8Bit("状态") };
		elfTableWidget->setHorizontalHeaderLabels(verticalHeaderLabels);
		elfTableWidget->horizontalHeader()->setSectionResizeMode(kColName, QHeaderView::Stretch);
		elfTableWidget->horizontalHeader()->setSectionResizeMode(kColState, QHeaderView::Fixed);
		elfTableWidget->setColumnWidth(kColState, 120);
		elfTableWidget->verticalHeader()->setVisible(false);
		elfTableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
		elfTableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);

		// elf路径
		QLabel *elfLabel = new QLabel(QString::fromLocal8Bit("ELF文件路径："), widget);
		QFont readFont = elfLabel->font(); // 获取当前字体（保留其他属性）
		readFont.setPointSize(12);          // 设置字体大小
		readFont.setBold(true);             // 设置加粗
		elfLabel->setFont(readFont);       // 应用字体
		elfLayout->addWidget(elfLabel);

		QLineEdit *elfEdit = new QLineEdit(widget);
		connect(elfEdit, &QLineEdit::textChanged, [=](const QString &text) {
			// 使用 QDirIterator 递归遍历文件夹
			QStringList elfFiles;
			QDirIterator it(text, QStringList() << "*.elf", QDir::Files);
			while (it.hasNext())
			{
				QString filePath = it.next();
				elfFiles.append(filePath);
			}

			elfTableWidget->setRowCount(elfFiles.size());
			if (!elfFiles.isEmpty())
			{
				for (int i = 0; i < elfFiles.size(); ++i)
				{
					QString filePath = elfFiles.at(i);
					QFileInfo fileInfo(filePath);

					// 列 0：文件名
					QTableWidgetItem *nameItem = new QTableWidgetItem(fileInfo.fileName());
					nameItem->setToolTip(filePath);
					elfTableWidget->setItem(i, kColName, nameItem);

					// 列 1：状态（先给个占位，refreshAllStatus 会填真值）
					elfTableWidget->setItem(i, kColState, new QTableWidgetItem(QString::fromLocal8Bit("…")));
				}
			}

			m_elfMap.insert(cpuName, elfFiles);

			/* 路径一改，这份表的状态就作废了，重算一遍（解析中不要动，避免和主流程抢状态） */
			if (!m_parsing)
			{
				refreshAllStatus();
			}
		});
		m_cpuLineEditMap.insert(cpuName,elfEdit);
		m_elfTableMap.insert(cpuName, elfTableWidget);

		if (gp_dataManager->m_elfDirMap.contains(cpuName))
		{
			elfEdit->setText(gp_dataManager->m_elfDirMap[cpuName]);
		}

		elfLayout->addWidget(elfEdit);
		
		QPushButton *elfButton = new QPushButton(QString::fromLocal8Bit("浏览"), widget);
		connect(elfButton, &QPushButton::clicked, [=]() {
			QString folderPath = QFileDialog::getExistingDirectory(this,QString::fromLocal8Bit("选择文件夹"), elfEdit->text().isEmpty() ? m_lastElfBrowseDir : elfEdit->text());
			elfEdit->setText(folderPath);
		});
		elfLayout->addWidget(elfButton);
		m_browseButtonList.append(elfButton);

		//添加
		vboxLayout->addWidget(elfGroupBox);
		vboxLayout->addWidget(elfTableWidget);
		widget->setLayout(vboxLayout);

		ui.tabWidget->addTab(widget, cpuName);
	}
}

void ElfFileChoiceUI::initConnects()
{
	connect(ui.ok, &QPushButton::clicked, this, &ElfFileChoiceUI::slotButtonClicked);
	connect(ui.cancel, &QPushButton::clicked, this, &ElfFileChoiceUI::slotButtonClicked);
}

void ElfFileChoiceUI::updateOkButtonState()
{
	bool enable = true;

	/*if (ui.taskName->text().isEmpty())
	{
		enable = false;
	}*/
	//if (ui.elfFilePath->text().isEmpty())
	//{
	//	enable = false;
	//}

	ui.ok->setEnabled(enable);
}
