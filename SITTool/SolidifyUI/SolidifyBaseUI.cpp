#include <QFileDialog>
#include <QFileInfo>
#include <QVBoxLayout>
#include <QEventLoop>
#include <QEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QMessageBox>
#include <QRegularExpression>

#include "SolidifyBaseUI.h"
#include "../data/DataManager.h"
#include "../SITTool.h"
#include "../SynchroDebug/CPURunControlManager.h"
#include "../CardControlUI/DiscreteMap.h"
#include "../CardControlUI/DiscreteOutputManager.h"

/* S12：FCC 名（"FCC1"…"BFCC"）→ 离散量设备序号。
   与 SynchroDebugManagerUI.cpp 的同名静态函数保持一致；此处独立一份，
   避免为一个 5 行的映射去动那个已跑通的文件。 */
static int solidFccNameToDiscIndex(const QString &fccName)
{
	if (fccName == QString::fromLatin1("FCC1")) return DISC_FCC1;
	if (fccName == QString::fromLatin1("FCC2")) return DISC_FCC2;
	if (fccName == QString::fromLatin1("FCC3")) return DISC_FCC3;
	if (fccName == QString::fromLatin1("BFCC")) return DISC_BFCC;
	return -1;
}

/* 地址文本：统一 "0x" + 8 位大写（与 0x10/0x11 草案 v0 的写法一致） */
static QString solidHexAddr(quint32 v)
{
	return QString::fromLatin1("0x") + QString::number(v, 16).rightJustified(8, QLatin1Char('0')).toUpper();
}

SolidifyBaseUI::SolidifyBaseUI(QString cpuName, QString binDirPath, CPURunControlManager * cpuRunControlManager,
                               DiscreteOutputManager * discreteOut, QWidget *parent)
	: QDialog(parent)
	, m_cpuName(cpuName)
	, m_binDirPath(binDirPath)
	, mp_cpuRunControlManager(cpuRunControlManager)
	, mp_discreteOut(discreteOut)
{
	ui.setupUi(this);

	
	initUI();
	initConnects();
	ui.binPathEdit->setText(m_binDirPath);
}

SolidifyBaseUI::~SolidifyBaseUI()
{
	/* 析构时写使能必须落回 —— 半途关窗把 FLASH 写使能留在高电平，
	   目标机下次上电就处在可写状态，这是安全隐患。 */
	releaseWriteEnable();
}

void SolidifyBaseUI::setDiscreteOutput(DiscreteOutputManager * discreteOut)
{
	mp_discreteOut = discreteOut;
}

void SolidifyBaseUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();

	if (button == ui.browseButton)
	{
		m_binDirPath = QFileDialog::getOpenFileName(this, QString::fromLocal8Bit("选择目标BIN文件"), ui.binPathEdit->text().isEmpty() ? nullptr : ui.binPathEdit->text(),QString::fromLocal8Bit("*.bin"));

		if (m_binDirPath.isEmpty())
		{
			return;
		}
		
		ui.binPathEdit->clear();
		ui.binPathEdit->setText(m_binDirPath);
	}
	else if (button == ui.solidifyButton)
	{
		startSolidify();
	}
	else if (button == ui.stopButton)
	{
		/* S12：停止 = 中止固化并**落回写使能**。
		   不发停止命令：固化过程中目标机正在写 Flash，中断命令未必受理，
		   真正要保证的是"退出时不留写使能"。 */
		if (m_inProgress)
		{
			m_inProgress = false;
			releaseWriteEnable();
			failSolidify(QString::fromLocal8Bit("人工中止（已落回写使能，目标机可能处于半写状态）"));
		}
	}
	else if (button == ui.spaceInfoButton)
	{
		/* ① 空间查询：发 0x10/0x11。回复到了由 slotSolidifyAddrReply / slotSolidifySpaceReply
		   解析并回填「固化空间」；1.5 s 没任何回复才提示（不再弹"字段待飞控方确认"）。 */
		enterStage(SolidifyFlow::StageSpaceQuery);

		if (mp_cpuRunControlManager != nullptr)
		{
			m_hasAddrReply = false;
			m_hasSpaceReply = false;
			m_spaceQueryPending = true;

			if (mp_spaceQueryTimer == nullptr)
			{
				mp_spaceQueryTimer = new QTimer(this);
				mp_spaceQueryTimer->setSingleShot(true);
				connect(mp_spaceQueryTimer, &QTimer::timeout,
						this, &SolidifyBaseUI::slotSpaceQueryTimeout);
			}
			mp_spaceQueryTimer->start(1500);

			mp_cpuRunControlManager->sendSystemCmd(CmdAddrQuery, 0, 0, 0, QString());
			mp_cpuRunControlManager->sendSystemCmd(CmdSpaceInfo, 0, 0, 0, QString());
		}

		ui.progressBar->setFormat(QString::fromLocal8Bit("① 空间查询：已发 0x10/0x11，等待回复…"));
		Log::info(QString::fromLocal8Bit("[固化] %1 ① 空间查询：已发 0x10/0x11，等待目标机回复")
			.arg(m_cpuName));
	}
}

void SolidifyBaseUI::slotEditTextChanged()
{

}

void SolidifyBaseUI::slotRunStateFeedback(const CmdType &cmdType, const QString & cpuName, bool isSuccess)
{
	if (cmdType != CmdSolidify)
	{
		return;
	}
	if (!m_inProgress)
	{
		return;	// setWriteEnable / 空间查询等旁路不应推进固化状态
	}

	ChangeProgressBar(isSuccess);

	if (!isSuccess)
	{
		failSolidify(QString::fromLocal8Bit("第 %1/%2 片回执失败")
			.arg(m_nextFrag + 1).arg(m_fragCount));
		return;
	}

	/* 当前片成功 → 发下一片；末片成功 → ④ 校验回执 */
	const uint32_t sentIdx = m_nextFrag;
	if (sentIdx + 1 < m_fragCount)
	{
		sendFragment(sentIdx + 1);
	}
	else
	{
		enterStage(SolidifyFlow::StageVerify);

		m_inProgress = false;
		releaseWriteEnable();

		ui.progressBar->setValue(100);
		ui.progressBar->setFormat(QString::fromLocal8Bit("④ 校验回执：完成 %1/%1 片")
			.arg(m_fragCount));

		gp_dataManager->m_binDirMap[m_cpuName] = ui.binPathEdit->text().trimmed();
		BinInfoXMLManager::saveBinMapToXML(gp_dataManager->m_binDirMap);

		Log::info(QString::fromLocal8Bit("[固化] %1 ④ 校验回执：%2 片全部成功，写使能已落回")
			.arg(m_cpuName).arg(m_fragCount));
		emit signalSolidifyLog(m_cpuName,
			QString::fromLocal8Bit("[固化] 完成：%1 字节 / %2 片").arg(m_totalBytes).arg(m_fragCount), 0);

		enterStage(SolidifyFlow::StageDone);

		/* 批量固化：通知配置表启动下一台（单台使用时没人接这个信号） */
		emit signalSolidifyFinished(m_cpuName, true);
	}
}

/* ---- TS14：0x10/0x11 回复（文本草案 v0） ---- */

void SolidifyBaseUI::slotSolidifyAddrReply(const QString & cpuName, quint32 base)
{
	if (cpuName != m_cpuName || base == 0)
	{
		return;
	}

	m_lastAddrBase = base;
	m_hasAddrReply = true;

	if (m_spaceQueryPending)
	{
		m_spaceQueryPending = false;
		if (mp_spaceQueryTimer != nullptr)
		{
			mp_spaceQueryTimer->stop();
		}
	}

	/* 只在用户还没填地址时自动填：手工输入的地址优先，不被覆盖 */
	if (ui.spatialInfoComboBox->currentText().trimmed().isEmpty())
	{
		ui.spatialInfoComboBox->setCurrentText(solidHexAddr(base));
	}

	Log::info(QString::fromLocal8Bit("[固化] %1 ① 0x10 地址查询：%2")
		.arg(m_cpuName).arg(solidHexAddr(base)));
}

void SolidifyBaseUI::slotSolidifySpaceReply(const QString & cpuName, quint32 base, quint32 capacity)
{
	if (cpuName != m_cpuName || capacity == 0)
	{
		return;
	}

	m_lastSpaceBase = base;
	m_lastSpaceCapacity = capacity;
	m_hasSpaceReply = true;

	/* 0x11 的 base 更权威（与容量同源），直接覆盖地址框 */
	ui.spatialInfoComboBox->setCurrentText(solidHexAddr(base));
	m_capacityBytes = capacity;

	if (m_spaceQueryPending)
	{
		m_spaceQueryPending = false;
		if (mp_spaceQueryTimer != nullptr)
		{
			mp_spaceQueryTimer->stop();
		}
	}

	const QString text = QString::fromLocal8Bit(
		"0x10 地址查询：%1\n"
		"0x11 空间信息：base=%2，capacity=%3（%4 KB）\n\n"
		"已填入「固化空间」，可直接点「固化」。")
		.arg(m_hasAddrReply ? solidHexAddr(m_lastAddrBase)
							: QString::fromLocal8Bit("（未收到）"))
		.arg(solidHexAddr(base))
		.arg(solidHexAddr(capacity))
		.arg(capacity / 1024u);

	Log::info(QString::fromLocal8Bit("[固化] %1 ① 0x11 空间信息：base=%2，capacity=%3（%4 KB）")
		.arg(m_cpuName).arg(solidHexAddr(base)).arg(solidHexAddr(capacity)).arg(capacity / 1024u));

	ui.progressBar->setFormat(QString::fromLocal8Bit("① 空间查询：base=%1，可用 %2 KB")
		.arg(solidHexAddr(base)).arg(capacity / 1024u));

	/* 固化进行中不弹模态框：那会在停等循环的嵌套事件循环里再开一层，容易把流程搅乱；
	   批量查询时更不能一次弹 6 个 */
	if (!m_inProgress && !m_batchMode)
	{
		QMessageBox::information(this, QString::fromLocal8Bit("空间信息"), text);
	}
}

void SolidifyBaseUI::slotSpaceQueryTimeout()
{
	if (!m_spaceQueryPending)
	{
		return;
	}
	m_spaceQueryPending = false;

	if (m_hasAddrReply || m_hasSpaceReply)
	{
		return;		/* 只回了一个也算有回复，不告警 */
	}

	ui.progressBar->setFormat(QString::fromLocal8Bit("① 空间查询：无回复，可手工填地址"));
	Log::warn(QString::fromLocal8Bit("[固化] %1 ① 空间查询：1.5 s 内无 0x10/0x11 回复")
		.arg(m_cpuName));

	if (!m_batchMode)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("空间信息"),
			QString::fromLocal8Bit(
				"1.5 秒内没有收到 0x10/0x11 的回复。\n\n"
				"请确认：\n"
				"· 目标机已启动且是本版本程序（启动日志应有「固化镜像：…」一行）；\n"
				"· CPU 号 / 组播端口匹配。\n\n"
				"也可以直接在「固化空间」里手工输入十六进制地址。"));
	}
}

/* 批量：把配置表一行套到本 Tab（不触发查询、不弹框） */
void SolidifyBaseUI::applyPreset(const QString &binPath, const QString &addrText, uint32_t capacityBytes)
{
	m_binDirPath = binPath;
	ui.binPathEdit->setText(binPath);
	ui.spatialInfoComboBox->setCurrentText(addrText.trimmed());
	m_capacityBytes = capacityBytes;
}

void SolidifyBaseUI::startSolidify()
{
	if (mp_cpuRunControlManager == nullptr)
	{
		if (!m_batchMode)
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("错误"),
				QString::fromLocal8Bit("通信管理对象为空，无法下发。"));
		}
		m_lastError = QString::fromLocal8Bit("通信管理对象为空");
		emit signalSolidifyFinished(m_cpuName, false);
		return;
	}

	if (m_inProgress || mp_cpuRunControlManager->getCurrentCPURunStatus() == CPUSolidifying)
	{
		if (!m_batchMode)
		{
			QMessageBox::warning(this, QString::fromLocal8Bit("错误"),
				QString::fromLocal8Bit("固化中，请勿重复点击"));
		}
		m_lastError = QString::fromLocal8Bit("该台正在固化");
		emit signalSolidifyFinished(m_cpuName, false);
		return;
	}

	m_lastError.clear();

	/* ---- 读映像 ---- */
	const QString binFilePath = ui.binPathEdit->text().trimmed();
	QFile binFile(binFilePath);
	if (!binFile.open(QIODevice::ReadOnly))
	{
		failSolidify(QString::fromLocal8Bit("打开 %1 失败").arg(binFilePath));
		return;
	}
	m_image = binFile.readAll();
	binFile.close();

	if (m_image.isEmpty())
	{
		failSolidify(QString::fromLocal8Bit("映像文件为空：%1").arg(binFilePath));
		return;
	}

	m_totalBytes = uint32_t(m_image.size());
	m_fragCount = SolidifyFlow::fragmentCount(m_totalBytes);

	/* 分片表（进度条与旧逻辑共用） */
	m_binFileByteArrayVector.clear();
	for (uint32_t i = 0; i < m_fragCount; i++)
	{
		m_binFileByteArrayVector.append(
			m_image.mid(int(SolidifyFlow::fragmentOffset(i)), int(SolidifyFlow::fragmentDataLen(i, m_totalBytes))));
	}

	/* ---- ① 空间查询 ---- */
	enterStage(SolidifyFlow::StageSpaceQuery);

	/* 0x10/0x11 回复格式待飞控方确认：不主动发（避免对端不识别时产生未知行为），
	   地址取界面输入。用户点「空间信息」可手动触发一次请求并记录原始回复。 */
	m_baseAddress = resolveBaseAddress();
	if (m_baseAddress == 0)
	{
		failSolidify(QString::fromLocal8Bit(
			"未选定固化起始地址。\n点「空间信息」可自动获取（需目标机支持 0x10/0x11）；"
			"也可在「固化空间」里手工输入十六进制地址。"));
		return;
	}

	/* ---- ② 预检 ---- */
	enterStage(SolidifyFlow::StagePrecheck);

	const SolidifyFlow::PrecheckResult pc =
		SolidifyFlow::precheck(m_totalBytes, m_capacityBytes, m_baseAddress);
	if (!pc.ok)
	{
		failSolidify(QString::fromLocal8Bit("预检未通过：%1").arg(QString::fromLocal8Bit(pc.reason.c_str())));
		return;
	}

	/* ---- ③ 分片写入 ---- */
	enterStage(SolidifyFlow::StageWriting);

	m_inProgress = true;
	m_nextFrag = 0;
	ui.progressBar->setValue(0);

	/* 写使能：拉高后**延时 50 ms** 再发第一片（非阻塞，QTimer::singleShot）。
	   目标机侧 Flash 控制器需要建立时间；立即下发第一片有概率被丢掉。 */
	setWriteEnable(true);

	QTimer::singleShot(50, this, [this]() {
		if (!m_inProgress)
		{
			return;
		}
		sendFragment(0);
	});
}

/* ---- 阶段推进 ---- */

void SolidifyBaseUI::enterStage(SolidifyFlow::Stage stage)
{
	m_stage = stage;

	// stageName 返回源码里的中文字面量 = 执行字符集 GBK，必须 fromLocal8Bit
	const QString name = QString::fromLocal8Bit(SolidifyFlow::stageName(stage));
	const int ord = SolidifyFlow::stageOrdinal(stage);

	if (ord > 0)
	{
		ui.progressBar->setFormat(QString::fromLocal8Bit("%1 | %2").arg(name).arg(m_cpuName));
		Log::info(QString::fromLocal8Bit("[固化] %1 %2 进入").arg(m_cpuName).arg(name));
		emit signalSolidifyLog(m_cpuName, QString::fromLocal8Bit("[固化] 进入 %1").arg(name), 0);
	}
	else if (stage == SolidifyFlow::StageDone)
	{
		ui.progressBar->setFormat(QString::fromLocal8Bit("完成"));
	}
}

void SolidifyBaseUI::failSolidify(const QString & reason)
{
	m_inProgress = false;
	m_stage = SolidifyFlow::StageFailed;

	releaseWriteEnable();

	ui.progressBar->setFormat(QString::fromLocal8Bit("失败"));
	ChangeProgressBar(false);

	const QString msg = QString::fromLocal8Bit("[固化] %1 失败：%2").arg(m_cpuName).arg(reason);
	Log::error(msg);
	emit signalSolidifyLog(m_cpuName, msg, 2);

	/* 批量时不弹框：由配置表汇总"哪台、为什么" */
	if (!m_batchMode)
	{
		QMessageBox::warning(this, QString::fromLocal8Bit("固化失败"), reason);
	}

	m_lastError = reason;
	emit signalSolidifyFinished(m_cpuName, false);
}

/* ---- 发一片 ---- */

bool SolidifyBaseUI::sendFragment(uint32_t fragIdx)
{
	if (fragIdx >= m_fragCount)
	{
		return false;
	}

	const uint32_t off = SolidifyFlow::fragmentOffset(fragIdx);
	const uint32_t len = SolidifyFlow::fragmentDataLen(fragIdx, m_totalBytes);

	const std::vector<uint8_t> payload = SolidifyFlow::buildPayload(
		m_totalBytes, off,
		reinterpret_cast<const uint8_t *>(m_image.constData()) + off,
		len);

	if (payload.empty())
	{
		failSolidify(QString::fromLocal8Bit("第 %1 片负载构造失败（偏移 %2 / 长度 %3）")
			.arg(fragIdx + 1).arg(off).arg(len));
		return false;
	}

	m_nextFrag = fragIdx;

	const QByteArray blob(reinterpret_cast<const char *>(payload.data()), int(payload.size()));

	/* 片号 0 基、总片数 N —— 与配置下发 0x12 同口径（MulticastThreadWork::txSendFragmentBridge） */
	mp_cpuRunControlManager->sendSolidifyCmd(fragIdx, m_fragCount, m_baseAddress, blob);
	return true;
}

/* ---- 写使能 ---- */

bool SolidifyBaseUI::setWriteEnable(bool on)
{
	if (mp_discreteOut == nullptr || !mp_discreteOut->isInitialized())
	{
		/* 无板卡：只告警一次，不阻断流程（无实机环境仍可走完协议） */
		Log::warn(QString::fromLocal8Bit(
			"[固化] %1 写使能 DIF_FLASH_WR_EN 未能%s：离散量板卡未初始化")
			.arg(m_cpuName).arg(on ? QString::fromLocal8Bit("拉高") : QString::fromLocal8Bit("落回")));
		return false;
	}

	MulticastPortInfo portInfo;
	if (!gp_dataManager->getCpuInfo(m_cpuName, portInfo))
	{
		Log::warn(QString::fromLocal8Bit("[固化] %1 未知 FCC 归属，无法定位写使能通道").arg(m_cpuName));
		return false;
	}

	const int devIdx = solidFccNameToDiscIndex(portInfo.m_fccName);
	if (devIdx < 0)
	{
		Log::warn(QString::fromLocal8Bit("[固化] %1 的 FCC 名 %2 无法映射到离散量设备")
			.arg(m_cpuName).arg(portInfo.m_fccName));
		return false;
	}

	m_writeEnChannel = DISC_CH(devIdx, SIG_FLASH_WR_EN);

	if (!mp_discreteOut->setChannel(m_writeEnChannel, on))
	{
		Log::error(QString::fromLocal8Bit("[固化] %1 写使能%s失败（驱动错误 %2）")
			.arg(m_cpuName)
			.arg(on ? QString::fromLocal8Bit("拉高") : QString::fromLocal8Bit("落回"))
			.arg(mp_discreteOut->lastError()));
		return false;
	}

	m_writeEnHeld = on;
	Log::info(QString::fromLocal8Bit("[固化] %1 DIF_FLASH_WR_EN %2（%3·ch %4）")
		.arg(m_cpuName)
		.arg(on ? QString::fromLocal8Bit("拉高") : QString::fromLocal8Bit("落回"))
		.arg(portInfo.m_fccName)
		.arg(m_writeEnChannel));
	return true;
}

void SolidifyBaseUI::releaseWriteEnable()
{
	if (!m_writeEnHeld)
	{
		return;	// 没拉过就不落，避免把别人拉高的线踩掉
	}
	setWriteEnable(false);
	m_writeEnHeld = false;
}

/* ---- 地址解析 ---- */

uint32_t SolidifyBaseUI::resolveBaseAddress() const
{
	QString text = ui.spatialInfoComboBox->currentText().trimmed();
	if (text.isEmpty())
	{
		return 0;
	}

	text.remove(QString::fromLocal8Bit("0x"), Qt::CaseInsensitive);
	text.remove(QString::fromLatin1(" "));

	bool ok = false;
	const uint32_t addr = text.toUInt(&ok, 16);
	return ok ? addr : 0;
}

void SolidifyBaseUI::initUI()
{
	/* 地址下拉可编辑：点「空间信息」会用 0x10/0x11 的回复自动填入；
	   目标机没回或回复认不出时，手工输入仍是兜底路径。 */
	ui.spatialInfoComboBox->setEditable(true);
	ui.spatialInfoComboBox->setInsertPolicy(QComboBox::NoInsert);
	ui.spatialInfoComboBox->setToolTip(QString::fromLocal8Bit(
		"固化起始地址（十六进制，可带 0x 前缀）。\n"
		"点「空间信息」自动填入；也可手工输入。"));

	ui.progressBar->setFormat(QString::fromLocal8Bit("未开始"));
}

void SolidifyBaseUI::initConnects()
{
	connect(ui.browseButton, &QPushButton::clicked, this, &SolidifyBaseUI::slotButtonClicked);
	connect(ui.solidifyButton, &QPushButton::clicked, this, &SolidifyBaseUI::slotButtonClicked);
	connect(ui.stopButton, &QPushButton::clicked, this, &SolidifyBaseUI::slotButtonClicked);
	connect(ui.spaceInfoButton, &QPushButton::clicked, this, &SolidifyBaseUI::slotButtonClicked);

	connect(ui.binPathEdit, &QLineEdit::textChanged, this, &SolidifyBaseUI::slotEditTextChanged);
	connect(mp_cpuRunControlManager, &CPURunControlManager::siganlRunStateFeedback, this, &SolidifyBaseUI::slotRunStateFeedback);

	/* TS14：0x10/0x11 回复（文本草案 v0）→ 自动填「固化空间」 */
	if (mp_cpuRunControlManager != nullptr)
	{
		connect(mp_cpuRunControlManager, &CPURunControlManager::signalSolidifyAddrReply,
				this, &SolidifyBaseUI::slotSolidifyAddrReply);
		connect(mp_cpuRunControlManager, &CPURunControlManager::signalSolidifySpaceReply,
				this, &SolidifyBaseUI::slotSolidifySpaceReply);
	}
}

void SolidifyBaseUI::ChangeProgressBar(bool isSuccess)
{
	QString styleSheetStr; 

	if (isSuccess)
	{
		styleSheetStr = QString("QProgressBar {	border: 2px solid grey;	border-radius: 5px;background-color: #FFFFFF;}	QProgressBar::chunk	{background-color: #6dff2e;width: 20px;}");

		if (m_fragCount > 0)
		{
			/* 进度按"已成功片数"算：m_nextFrag 是刚回执成功的那一片（0 基） */
			const int done = int(m_nextFrag) + 1;
			ui.progressBar->setValue(int(double(done) / double(m_fragCount) * 100.0));
			ui.progressBar->setFormat(QString::fromLocal8Bit("③ 分片写入 %1/%2")
				.arg(done).arg(m_fragCount));
		}
	}
	else
	{
		styleSheetStr = QString("QProgressBar {	border: 2px solid grey;	border-radius: 5px;background-color: #bb1d0c;color: #FFFFFF;}	QProgressBar::chunk	{background-color: #bb1d0c;width: 20px;}");
		ui.progressBar->setFormat(QString::fromLocal8Bit("固化失败"));
	}
	
	ui.progressBar->setStyleSheet(styleSheetStr);
}
