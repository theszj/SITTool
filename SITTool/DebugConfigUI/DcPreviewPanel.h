#pragma once

/*
	DcPreviewPanel —— 配置预览（只读）

	背景（00 台账 U23/D-09、00c 界面改版清单 Step 1）：
	  配置预览原先只有一份，挂在调试配置页底部，且只显示"当前编辑 CPU"。
	  界面改版后要在两处出现，列型不同：
	    · 调试配置页右栏（原下发区位置）—— 单 CPU，7 列，沿用原内容；
	    · 同步调试页（原同步配置区位置）—— 跨多 CPU 汇总，4 列
	      （CPU 编号 / 程序点号 / 功能位 / 采集·写回·注入）。
	  故抽成本控件，由外部喂数据，两种列型由构造参数决定。

	数据口径（与 DebugConfigUI::refreshPreview 完全同源）：
	  · 行来源 = dcCollectPpUsage(cfg, profile)，**不读 cfg.points**
	    —— 这样即使某台 CPU 的配置还没推导过 points，也能正确显示；
	  · 功能位、三类计数、地址三态全部来自 DcPpUsage；
	  · "有功能的点" = dutyMask != 0 或三类计数之和 > 0。

	本控件不做校验、不改数据、不发配置，只显示。

	为什么没有 Q_OBJECT（与 DcVarPickerDialog 同口径）：
	  本机无 MSVC，无法验证 moc 生成结果；带 Q_OBJECT 就必须在 .vcxproj 里
	  额外登记 CustomBuild（4 个配置 × 6 行），漏一处的报错是链接期的
	  "unresolved external symbol QMetaObject"，很难定位。
	  本控件对外的唯一通知是"用户改了 CPU 勾选"，用回调即可，不需要信号。
*/

#include <QWidget>
#include <QMap>
#include <QSet>
#include <QString>
#include <functional>
#include <vector>

#include "data/debugconfig/DebugConfig.h"
#include "data/debugconfig/PlatformProfile.h"

class QLabel;
class QTableView;
class QStandardItemModel;
class QToolButton;
class QMenu;
class QCheckBox;

class DcPreviewPanel : public QWidget
{
public:
	/* 用户改了 CPU 勾选时的回调（替代信号） */
	typedef std::function<void(const QSet<int> &)> FilterChangedCallback;

	/* 列型 */
	enum ColumnProfile
	{
		PreviewSingle = 0,		// 单 CPU：程序点号/地址/优先级/功能位/采集·写回·注入/心跳/地址状态
		PreviewCross			// 跨 CPU：CPU编号/程序点号/功能位/采集·写回·注入
	};

	explicit DcPreviewPanel(ColumnProfile profile, QWidget *parent = nullptr);
	~DcPreviewPanel() override;

	/* ---- 输入 ---- */

	/* 平台表（地址、优先级、心跳点、断点上限都从这里来）。
	   未加载时预览为空并提示"平台表未加载"。 */
	void setProfile(const PlatformProfile &profile);

	/* cpuId -> 显示名（如 0 -> "FCC1CPU1"）。Cross 模式的 CPU 列与过滤菜单都靠它。 */
	void setCpuNames(const QMap<int, QString> &names);

	/* 每台 CPU 一份配置（DebugConfigUI::configStore() 的内存副本，含未保存改动）。 */
	void setData(const QMap<int, DebugConfig> &store);

	/* 过滤（Cross 模式）。空集合且有 touched 标记时表示"一台都没选"。 */
	void setCpuFilter(const QSet<int> &cpus);
	QSet<int> cpuFilter() const { return m_cpuFilter; }

	/* 高亮哪台（Single 模式必填；Cross 模式仅用于加粗该 CPU 的行）。 */
	void setHighlightCpu(int cpuId);

	/* "仅显示有功能的点"（默认开，见 00c 清单第四节第 1 条）。 */
	void setOnlyFunctional(bool on);
	bool onlyFunctional() const { return m_onlyFunctional; }

	/* ---- 动作 ---- */
	void refresh();

	/* 用户在菜单里改了 CPU 勾选（Cross 模式）。宿主可据此同步其它视图。 */
	void setFilterChangedCallback(const FilterChangedCallback &cb) { m_filterCb = cb; }

private:
	void slotCpuCheckToggled(int cpuId, bool checked);
	void slotSelectAllCpus();
	void slotClearAllCpus();
	void slotOnlyFunctionalToggled(bool on);

private:
	void buildUi();
	void rebuildCpuMenu();
	void updateCpuFilterButtonText();
	void clearModel();
	void appendRow(int columnCount, const QStringList &texts,
				   bool addrBad, const QString &addrTip, bool boldFirstCell);
	QString cpuName(int cpuId) const;
	QString buildSingleSummary(const DebugConfig &cfg, int rowCount) const;
	QString buildCrossSummary(int cpuShown, int rowCount, int functional, int addrBad) const;

private:
	ColumnProfile m_profileKind;

	PlatformProfile m_platform;
	bool m_hasPlatform;

	QMap<int, DebugConfig> m_store;
	QMap<int, QString> m_cpuNames;
	QSet<int> m_cpuFilter;
	bool m_filterTouched;
	bool m_onlyFunctional;
	int m_highlightCpu;

	FilterChangedCallback m_filterCb;

	QLabel *mp_summary;
	QTableView *mp_table;
	QStandardItemModel *mp_model;
	QToolButton *mp_cpuFilterBtn;
	QMenu *mp_cpuMenu;
	QCheckBox *mp_onlyFunctionalBox;
};
