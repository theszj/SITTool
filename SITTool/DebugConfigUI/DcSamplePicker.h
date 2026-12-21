#pragma once

/*
	DcSamplePicker —— 从「已配置的采集参数」里选动态分析变量

	背景（00c 界面改版清单 Step 6 / Q6）：
	  原来「选择变量」弹的是 GVNameTypeSelectUI，从 ELF 全量符号树里随便选；
	  但数据源已经改成"按采集槽位回填"，任选一个没进采集清单的变量永远没有数据。
	  所以改成只列 DebugConfigUI::configStore() 里各台 samples[] 的变量。

	设计取舍：
	  · 跨 6 台全列（每行带 FCC-CPU），不要求先选 CPU——采集本来就是跨机配的；
	  · 只列 samples（采集），不列 writes/waves：这两类不是"看"的对象；
	  · 不留"临时选 ELF 变量"的逃生口：那会造出一批永远空白的曲线；
	  · 空态（一条采集都没配）给"去配置"按钮，直接跳调试配置页。

	v2（2026-12-02，U47）：
	  · 顶部筛选行增 6 个 CPU 复选框（固定 CPU 0~5，默认全选），与文字过滤取 AND；
	    取消勾选某台 → 该台的变量行隐藏（不删行，勾选状态保留）。
	  · 首列表头改为"选择"+ 复选框（三态），承担原来的全选/全不选；
	    默认全不选，只作用于**当前可见行**（筛选后不会误选隐藏行）。
	  · 底部原「全选/全不选」位置改为「绘图配置」：普通/比较绘图、行/列、是否同时绘图。
	    供绘图界面「变量配置」复用时传 showPlotConfig=false，这块整块不建。

	与 DcPreviewPanel 同口径：**不写 Q_OBJECT**（本机无法验证 moc 产物，
	带 Q_OBJECT 就要在 .vcxproj 里额外登记 CustomBuild，漏一处是链接期报错）。
	本对话框不需要自定义信号。
*/

#include <QDialog>
#include <QMap>
#include <QString>
#include <QList>
#include <QSet>

#include "data/debugconfig/DebugConfig.h"

class QLineEdit;
class QLabel;
class QTableWidget;
class QHeaderView;
class QPushButton;
class QCheckBox;
class QRadioButton;
class QSpinBox;

/* 选中的一条采集变量 */
struct DcPickedSample
{
	int cpuId = 0;
	QString cpuFullName;	// FCC1CPU1
	QString varName;		// 如 "g_char_var" / "a[3].f"
	quint32 addr = 0;
	quint8 type = 0;		// sit_var_type_t
	quint8 width = 0;		// 字节宽度
	quint8 ppId = 0;		// 所属程序点
};

/* 类型枚举 → 简短文本（u8/i16/f32/…）。列表与动态分析表共用。 */
QString dcSampleTypeText(quint8 type);

class DcSamplePicker : public QDialog
{
public:
	/* showPlotConfig：false = 绘图界面「变量配置」入口（不建绘图配置区，
	   确定后也不碰动态分析表，由调用方自己决定画什么）。 */
	explicit DcSamplePicker(const QMap<int, DebugConfig> &store,
							const QMap<int, QString> &cpuNames,
							bool showPlotConfig = true,
							QWidget *parent = nullptr);
	~DcSamplePicker() override;

	/* 确定后：被勾选的采集变量 */
	QList<DcPickedSample> selectedSamples() const { return m_selected; }

	/* 空态时用户点了「去配置」 */
	bool gotoConfigRequested() const { return m_gotoConfig; }

	/* ---- 绘图配置（showPlotConfig=false 时下面四个无意义，返回默认值） ---- */
	bool plotCompareMode() const;		// true = 比较绘图
	int  plotRows() const;
	int  plotCols() const;
	bool plotImmediately() const;		// 「同时绘图」勾选状态

	/* 打开前把绘图界面当前的模式/行列喂进来，弹窗默认值与界面对齐（只影响默认值） */
	void setPlotState(bool compareMode, int rows, int cols);

	/* 回放选变量用：自定义标题 / 隐藏空态「去调试配置页」跳转按钮 */
	void setDialogTitle(const QString &title);
	void setHideGotoConfig(bool hide);

	/* 预勾选（绘图界面「变量配置」入口用）：key = preselectKey(cpuFullName, addr)
	   注意：构造时表格已建好，所以这里是"补勾"，不是只存一个待用集合。 */
	static QString preselectKey(const QString &cpuFullName, quint32 addr);
	void setPreselectedKeys(const QSet<QString> &keys);

private:
	void buildUi();
	void buildTable();						// 一次性建全部行（行号 == m_all 下标）
	void applyFilter();						// 只隐藏行，不重建（保住勾选状态）
	void updateSummary();					// 摘要：共 N 条 / 显示 M 条 / 已选 K 条
	void syncHeaderState();					// 按可见行的勾选情况刷新表头三态
	void slotHeaderToggled();				// 表头复选框点击 → 全选/全不选（只作用可见行）
	void slotSelectAll(bool on);
	void slotAccept();
	void slotPlotModeChanged();

private:
	QMap<int, DebugConfig> m_store;
	QMap<int, QString> m_cpuNames;

	QList<DcPickedSample> m_all;		// 全量候选（按 cpuId 升序、配置内顺序）
	QList<DcPickedSample> m_selected;
	QSet<QString> m_preselect;			// 预勾选 key（cpuFullName|addr）
	QSet<int> m_cpuFilter;				// 勾选的 CPU 号（默认 0~5）

	bool m_showPlotConfig = true;
	bool m_gotoConfig = false;
	QString m_titleOverride;
	bool m_hideGotoConfig = false;
	bool m_syncingHeader = false;		// 防止"改行勾选 → 刷表头 → 再改行"回环
	int  m_visibleCount = 0;			// 当前可见行数（摘要/KPI 用）

	QLineEdit *mp_filter = nullptr;
	QLabel *mp_summary = nullptr;
	QTableWidget *mp_table = nullptr;
	/* 首列表头（自绘复选框）。类型定义在 .cpp 里，这里只持基类指针，
	   用 static_cast 还原——表头是本类自己 setHorizontalHeader 的，不会指到别人。 */
	QHeaderView *mp_checkHeader = nullptr;
	QLabel *mp_emptyTip = nullptr;
	QPushButton *mp_btnGotoConfig = nullptr;
	QList<QCheckBox *> m_cpuChecks;		// 下标 = CPU 号（0~5）

	QRadioButton *mp_ggRadio = nullptr;		// 普通绘图
	QRadioButton *mp_mccRadio = nullptr;	// 比较绘图
	QSpinBox *mp_rowSpin = nullptr;
	QSpinBox *mp_colSpin = nullptr;
	QCheckBox *mp_plotNowBox = nullptr;
};
