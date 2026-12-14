#pragma once

#include <QDialog>
#include <QByteArray>

#include "ui_SolidifyBaseUI.h"
#include "SITToolForward.h"
#include "TestRunControlUI/TestRunConfigInfo.h"
#include "../data/debugconfig/SolidifyFlow.h"	// S12：四段式负载与分片规划

/*
	软件固化界面（S12 改造）

	四段式流程（03 表 8 / 00d S12）：
	  ① 空间查询  发 0x10 地址查询 + 0x11 空间信息
	              目标机回**文本草案 v0**（ADDR:/SPACE:），上位机解析后自动填「固化空间」并给预检提供容量；
	              认不出或超时就退回"手工地址 + 容量未知"，流程照走不误
	  ② 预检      容量 / 片数 / 地址合法性（SolidifyFlow::precheck）
	  ③ 分片写入  0x09，每片 1024 B 上限，负载 = 总字节数+偏移量+数据长度+数据段
	  ④ 校验回执  末片成功后释放写使能并判完整

	写使能 DIF_FLASH_WR_EN：③ 开始前拉高，④ 结束/失败时落回。
	  **非阻塞**（QTimer::singleShot），严禁在 UI 线程 Sleep（内部分析文档 §5.2.2.4）。
*/

class CPURunControlManager;
class DiscreteOutputManager;
class QTimer;
class SolidifyBaseUI : public QDialog
{
	Q_OBJECT

public:
	/* S12：discreteOut 可为 nullptr（无板卡环境）——此时跳过写使能并明确告警，
	   不假装拉过。 */
	SolidifyBaseUI(QString cpuName, QString binDirPath, CPURunControlManager * cpuRunControlManager,
	               DiscreteOutputManager * discreteOut = nullptr, QWidget *parent = 0);
	~SolidifyBaseUI();	
	
	//开始固化
	void startSolidify();

	void setDiscreteOutput(DiscreteOutputManager * discreteOut);

	/* 批量固化（一键固化配置）：
	   applyPreset 把表里一行套到本 Tab；setBatchMode 让失败/校验只改红条+日志、不弹模态框；
	   signalSolidifyFinished 在成功或失败时各发一次，表里据此启动下一台。 */
	void applyPreset(const QString &binPath, const QString &addrText, uint32_t capacityBytes);
	void setBatchMode(bool on) { m_batchMode = on; }
	QString cpuName() const { return m_cpuName; }
	bool isBusy() const { return m_inProgress; }
	QString lastError() const { return m_lastError; }
	bool isCompleted() const { return m_stage == SolidifyFlow::StageDone; }

public slots:
	void slotButtonClicked();
	void slotEditTextChanged();
	void slotRunStateFeedback(const CmdType &cmdType, const QString & cpuName, bool isSuccess);

	/* TS14：0x10/0x11 回复（文本草案 v0）→ 自动填「固化空间」 */
	void slotSolidifyAddrReply(const QString & cpuName, quint32 base);
	void slotSolidifySpaceReply(const QString & cpuName, quint32 base, quint32 capacity);
	/* 发出查询后 1.5 s 内没收到任何回复 → 提示查目标机版本/端口 */
	void slotSpaceQueryTimeout();

signals:
	void signalSolidifyLog(const QString & cpuName, const QString & text, int level);
	/* 一台结束（成功/失败各一次）；批量固化靠它串行推进 */
	void signalSolidifyFinished(const QString & cpuName, bool ok);

private:
	Ui::SolidifyBaseUI ui;

	void initUI();
	void initConnects();

	CPURunControlManager * mp_cpuRunControlManager;	//cpu运行管理类
	DiscreteOutputManager * mp_discreteOut = nullptr;	// S12：写使能（可空）

	QString m_cpuName;
	
	QString m_binDirPath;
	QStringList m_binFileList;

	int m_packSize = SolidifyFlow::kMaxDataPerFrag;	//分包大小（表 8 上限 1024）
	QVector<QByteArray> m_binFileByteArrayVector;	//bit文件内容	
	unsigned int m_currentFrameCount = 0;	//当前发送帧

	/* ---- S12：四段式状态 ---- */
	SolidifyFlow::Stage m_stage = SolidifyFlow::StageIdle;
	QByteArray m_image;					// 完整固化映像
	uint32_t m_totalBytes = 0;
	uint32_t m_fragCount = 0;
	uint32_t m_baseAddress = 0;
	uint32_t m_nextFrag = 0;			// 下一片（0 基），与配置下发 0x12 口径一致
	bool m_inProgress = false;
	uint32_t m_capacityBytes = 0;		// 0 = 容量未知（旧目标机 / 未查询）

	/* 空间查询（TS14） */
	bool m_spaceQueryPending = false;	// 已发 0x10/0x11，等回复
	QTimer *mp_spaceQueryTimer = nullptr;
	uint32_t m_lastAddrBase = 0;		// 最近一次 0x10 给的基址
	bool m_hasAddrReply = false;
	uint32_t m_lastSpaceBase = 0;		// 最近一次 0x11 给的 base/capacity
	uint32_t m_lastSpaceCapacity = 0;
	bool m_hasSpaceReply = false;

	bool m_writeEnHeld = false;
	int  m_writeEnChannel = -1;

	/* 批量固化 */
	bool m_batchMode = false;		// true：不弹模态框（6 台批量时不能弹一堆）
	QString m_lastError;			// 最近一次失败原因（批量结束汇总用）

	void ChangeProgressBar(bool isSuccess);

	/* 阶段推进（统一出口 → 打日志 + 改进度条文案） */
	void enterStage(SolidifyFlow::Stage stage);
	/* 失败收尾：记原因、释放写使能、进度条转红 */
	void failSolidify(const QString & reason);

	/* 发第 idx 片（0 基）。返回 false = 本地就构造失败，不再发 */
	bool sendFragment(uint32_t fragIdx);

	/* 写使能：true=拉高，false=落回。无板卡时返回 false 并只告警一次 */
	bool setWriteEnable(bool on);
	void releaseWriteEnable();

	/* 地址来源：下拉框（S12 起改为**可编辑**，允许手工输入）。
	   0x10/0x11 回复格式未定时，这是唯一可靠路径。 */
	uint32_t resolveBaseAddress() const;

	QString loadError;	// 最近一次失败原因（供日志）
};
