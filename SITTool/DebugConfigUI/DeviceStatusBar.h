#pragma once

/*
	DeviceStatusBar —— 顶部状态条（U17）

	对应 04 号文 U17 / 03 §3.2.4。

	布局：
	  ┌──────────────────────────────────────────┐
	  │ ● 6/6 CPU 在线 │ 配置: 12345 已生效 │ ▲ │
	  │                   时序为拟定值            │
	  └──────────────────────────────────────────┘

	功能：
	  1. CPU 在线/离线计数
	  2. 配置生效状态摘要
	  3. 常驻提示条："时序为拟定值"（PlatformProfile.timing.provisional=true 时显示）
*/

#include <QWidget>
#include <QLabel>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <stdint.h>

class DeviceStatusBar : public QWidget
{
	Q_OBJECT

public:
	explicit DeviceStatusBar(QWidget *parent = nullptr);
	~DeviceStatusBar();

public slots:
	void slotUpdateOnlineCount(int online, int total);
	void slotUpdateConfigStatus(const QString &status);
	/* 00c Step 5：配置状态 + 语义色
	   level: 0=普通 1=待下电重上电（橙） 2=已生效（绿） 3=失败（红） 4=下发中（黄）
	   下发区面板删除后，"待重上电"需要一处常驻提示，不能只靠控制台滚屏日志。 */
	void slotUpdateConfigStatusEx(const QString &status, int level);
	void slotTimingProvisional(bool provisional);

	/* 控制周期显示（C-1）。cycleUs 取自 PlatformProfile 的 <Timing cycleUs>：
	   · cycleUs == 0 → 平台表没给周期，不显示具体数字（避免出现"0 ms"）
	   · provisional = true → "控制周期 10 ms（拟定值）"（橙）
	   · provisional = false → "控制周期 10 ms"（灰）
	   它替代原来那句没有出处的"时序为拟定值" —— 那句话既不说周期是多少，
	   也不会因为飞控方确认了而消失。 */
	void slotTimingInfo(uint32_t cycleUs, bool provisional);

	/* ---- S05：03 §3.6 要求的另外 3 项（原来只有在线数/配置状态/时序提示） ---- */

	/* 断点登记 k/m。三种状态：
	     limit >  0 → "断点：k/m"
	     limit == 0 → "断点：未上报"（还没收到 0x14 状态帧）
	     limit <  0 → "断点：不适用（插桩）"（设备明确报 0xFF = 没有断点数概念） */
	void slotUpdateBreakpoints(int used, int limit);

	/* 丢包率（百分比）。percent < 0 表示还没有回传样本，显示"—"。 */
	void slotUpdateLossRate(double percent);

	/* 回传链路状态。alive=false 显示"回传中断 · 最后 HH:mm:ss"并转红。 */
	void slotUpdateRxState(bool alive, const QString &lastOkText);

private:
	QLabel *mp_onlineLabel = nullptr;
	QLabel *mp_configLabel = nullptr;
	QLabel *mp_bpLabel = nullptr;
	QLabel *mp_lossLabel = nullptr;
	QLabel *mp_rxLabel = nullptr;
	QLabel *mp_provisionalLabel = nullptr;
};
