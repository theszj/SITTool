#pragma once

/*
	DebugConfigUI —— 调试配置页（U16 / U23）

	三组条目表：变量采集 / 常值写回 / 波形注入
	对应 04 号文 U16 / 03 §3.6。

	「程序点」不再是一张表：points[] 由引用关系 + 心跳点自动推导，
	推导结果与槽位占用在页面底部的「配置预览」（只读）里核对。见 00 台账 D-01。

	布局（.ui 由 Qt Designer 生成，此处只声明类）：
	  ┌─────────────────────────────────────────┐
	  │ [RibbonPage: 调试配置]                    │
	  │  [新增行] [删除行] [选择变量] [校验] [保存]│
	  ├─────────────────────────────────────────┤
	  │ Tab: [变量采集] [常值写回] [波形注入]     │
	  │ ┌─────────────────────────────────────┐ │
	  │ │ QTableView（列头 = 三组字段）       │ │
	  │ │ 槽位列只读（编译期分配）            │ │
	  │ │ 校验错误单元格红底                   │ │
	  │ └─────────────────────────────────────┘ │
	  │ [配置预览（只读）] 点数 3 / 上限 4       │
	  │ ┌─────────────────────────────────────┐ │
	  │ │ ppId 地址 优先级 功能位 引用数 来源  │ │
	  │ └─────────────────────────────────────┘ │
	  │ 状态栏: 校验结果摘要 / 门禁状态          │
	  └─────────────────────────────────────────┘

	硬约束：
	  1. 程序点地址**没有输入口**：唯一来源是 PlatformProfile（推导时带入）
	  2. 每行显示"所属程序点"（ppId 列），候选取自推导结果
	  3. 注入点早于采集点的校验在行内红标
	  4. 非法条目无法保存（点击保存/下发时自动校验，校验不通过则弹窗拦截并红标定位）
	  5. 预览内容与编译产物同源（都读 m_config.points，不另算一份）
*/

#include <QWidget>
#include <QTabWidget>
#include <QTableView>
#include <QPushButton>
#include <QLabel>
#include <QMap>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include "data/debugconfig/DebugConfig.h"
#include "data/debugconfig/DebugConfigValidator.h"
#include "data/debugconfig/DebugConfigTableModel.h"
#include "data/debugconfig/DebugConfigCodec.h"
#include "data/debugconfig/PlatformProfile.h"
#include "data/debugconfig/DcPointDerive.h"
#include "data/debugconfig/DcCpuFanout.h"
#include "data/debugconfig/DebugConfigCompiler.h"	// 00c Step 7: compileForCpu 返回 CompiledConfig

#include "DcVarPickerDialog.h"

class QStandardItemModel;
class QGroupBox;
class QSpinBox;
class QComboBox;
class QStyledItemDelegate;

class DebugConfigUI : public QWidget
{
	Q_OBJECT

public:
	explicit DebugConfigUI(QWidget *parent = nullptr);
	~DebugConfigUI();

	/* 数据绑定（供外部注入 DebugConfig 与 PlatformProfile） */
	void setConfig(const DebugConfig &cfg);
	/* 批量注入（每台 CPU 一份）；cfgMap 为空时自动建 CPU0 的空配置 */
	void setConfigStore(const QMap<int, DebugConfig> &cfgMap, int currentCpu = 0);
	/* 批量取出（先把表格里的编辑内容存回 store） */
	QMap<int, DebugConfig> configStore();
	/* 当前正在编辑的 CPU 号 */
	int currentCpu() const { return m_editingCpu; }
	void setPlatformProfile(const PlatformProfile &profile);
	/* 平台表（PlatformProfile.xml）的文件路径：界面上显示、供"编辑/重新加载"用 */
	void setPlatformProfilePath(const QString &filePath);
	DebugConfig config();	// 从表格读回当前 CPU 的 DebugConfig（points 已推导）

	/* 最近一次推导出的程序点（预览面板 / 外部要"编译前核对"时用）。
	   与编译产物同源：编译就是拿 m_config.points 序列化的。 */
	const std::vector<PpItem> &derivedPoints() const { return m_config.points; }
	/* 最近一次地址门禁结论（不阻断也要能看到，供状态条/日志用） */
	const DcGateResult &lastGateResult() const { return m_lastGate; }

	/* ---- 00c Step 4：预览改由外部摆放，这里只供数据与信号 ---- */

	/* 平台表（外部预览面板算地址门禁要用） */
	const PlatformProfile &platformProfile() const { return m_profile; }
	/* 每台 CPU 的显示名（0 -> "FCC1CPU1"）；主窗口注入，预览面板的 CPU 列/过滤菜单要用 */
	void setCpuNames(const QMap<int, QString> &names);
	const QMap<int, QString> &cpuNames() const { return m_cpuNames; }
	/* 外部设置当前编辑 CPU（同步调试页"去配置"跳转时把选中的 CPU 带过来） */
	void setCurrentCpu(int cpuId);
	/* GO 门控锁成 auto（Q3）：界面不再提供 manual，避免"选了 manual 却没手动放行入口" */
	void setGoModeLockedAuto();

	/* 00c Step 7：按 cpuId 编译成下发字节流。
	   内部会重新推导 points（与保存同口径）并做编译期校验；
	   失败时 errorText 给出前几条原因（可读中文），不产出可下发的 blob。 */
	bool compileForCpu(int cpuId, CompiledConfig &out, QString &errorText);

	/* U3：编译一份 26 B 空配置（0 断点/0 采集/0 写回/0 波形），不修改编辑页 m_configs */
	bool compileEmptyForCpu(int cpuId, CompiledConfig &out, QString &errorText);

	/* R6：查询缓存状态 —— 当前内存中全部 CPU 最近一次 applyValidation() 是否通过且无未同步编辑。
	   R5 起「保存」「配置下发」不再依赖该状态做人工前置门控，改为点击时自动调用 validateAll()。 */
	bool isValidated() const;

	/* R5：自动校验全部 CPU（同步视图 → 推导程序点 → 校验条目与平台门禁 → 刷新摘要/红标）。
	   通过返回 true；不通过时自动切到出错 CPU 并标红单元格，errorSummaryOut 输出中文错误摘要。 */
	bool validateAll(QString *errorSummaryOut = nullptr);

public slots:
	void slotAddRow();
	void slotRemoveRow();
	void slotValidate();
	void slotSave();
	/* 打开程序点表编辑器（写回 PlatformProfile.xml 的 <Points> 段）；Ribbon 按钮也调这个 */
	void slotOpenPointTable();
	/* 重新解析平台表并按新地址回填 addr 列；Ribbon 按钮也调这个 */
	void slotReloadPlatformProfile();
	/* 把当前 CPU 的配置应用到「同 CPU 序号的其余台」（CPU1 组 = FCC1/2/3 的 CPU1） */
	void slotApplyToOtherCpus();

signals:
	void signalConfigSaved(const DebugConfig &cfg);			// 单台（当前 CPU）
	void signalAllConfigsSaved(const QMap<int, DebugConfig> &cfgs);	// 全部 CPU
	void signalValidationFailed(const QString &summary);
	/* 00c Step 4：预览数据变了（校验 / 切 CPU / 扇出 / 保存后发）。
	   外部的 DcPreviewPanel 收到后调 refresh()，从 configStore() 重新取数。 */
	void signalPreviewDataChanged();

private:
	/* 初始化三组表格 */
	void initTables();
	/* 校验并红标；返回是否通过；通过时置 m_allValidated = true（R5 起不再据此禁用保存按钮） */
	bool applyValidation();
	/* R6：界面里是否有尚未同步回 DebugConfigTableModel 的编辑（isValidated() 兜底判定用） */
	bool viewHasUnsavedEdits() const;
	/* 纯逻辑模型 → 视图（按行重建，含只读列与红标底色） */
	void rebuildTable(int group);
	/* 视图 → 纯逻辑模型（用户可能正在单元格里编辑，取值前必须先同步） */
	void syncTableToModel(int group);
	/* 当前选中的组别（1~4），异常返回 0 */
	int currentGroup() const;
	/* 字段名 → 列下标（列头形如 "addr(只读)"，按括号前的前缀匹配）；找不到返回 -1 */
	int colForField(int group, const char *field) const;
	/* 清掉所有红标（不触发 itemChanged） */
	void clearHighlights();
	/* 内容被改过：作废上一次校验结论，禁用保存 */
	void markDirty();
	/* 校验结果 → 多行中文摘要（附精确数值范围，供弹窗与状态栏共用） */
	QString errorSummary() const;
	/* 按当前平台周期计算奈奎斯特上限（Hz），最少为 1 */
	uint32_t waveMaxFreqHz() const;
	/* 把错误码格式化为中文说明，并在需要时带上当前配置的可编辑范围 */
	QString formatErrorText(const DcError &err) const;
	/* 从表格读回 DebugConfig（非 const：解码失败时顺带记录坏行到 m_cellErrors） */
	DebugConfig readConfigFromTables();
	/* 从纯逻辑模型取某组全部行 */
	std::vector<DcRow> rowsFromModel(int group) const;
	/* 解码失败的行 → 整行红标（col = -1 表示"整行"） */
	void appendParseErrors(int group, const std::vector<int> &badRows);
	/* 某单元格是否该标红（具体列错误 或 所在行解析失败） */
	bool cellIsError(int group, int row, int col) const;
	/* 表格 → DebugConfig（纯解码，不碰 m_cellErrors；刷新预览时用，避免把上一步的
	   红标/结论清掉）。points 由 dcApplyDerivedPoints 推导填入。 */
	void decodeTablesInto(DebugConfig &cfg);
	/* 刷新底部「配置预览」：推导出的点表 + 槽位占用 + 地址门禁摘要（只读） */
	void refreshPreview();
	/* 运行参数控件（cpuId / GO 门控）→ m_config，并作废校验结论 */
	void syncRunParamsToConfig();
	/* GO 模式为"自动"时才允许填放行周期 */
	void updateGoCycleEnabled();

	/* ---- 多 CPU 配置：每台一份，切换时存回/加载 ---- */
	/* 表格 → m_configs[m_editingCpu]（未校验也先留住，不丢输入） */
	void saveEditsToStore();
	/* m_configs[cpu] → 表格（含运行参数控件与 addr 回填） */
	void loadCpuToTable(int cpuId);
	/* 切换编辑目标；当前表格有解析失败的行时拒绝切换并把坏行标红 */
	void switchEditingCpu(int cpuId);
	/* 单份配置校验（条目自查 + 平台门禁） */
	bool validateConfig(const DebugConfig &cfg, std::vector<DcError> &errors, std::vector<DcError> &warnings) const;
	/* m_errors / m_cellErrors → 单元格红标 */
	void paintErrors();
	/* 把运行参数里的 cpuId 控件拨回 m_editingCpu（拒绝切换时用） */
	void revertCpuSpin();
	/* 重建「编辑CPU」下拉：CPU2（FCC2CPU1）…；取不到完整名时只显示编号 */
	void refreshCpuCombo();

	/* 当前编辑 CPU 的完整名（FCC1CPU1…）：选变量对话框要按 CPU 定位 ELF。
	   查不到返回 false（DataManager 还没加载完组播配置）。 */
	bool cpuFullNameOfConfig(int cpuId, QString &cpuFullName) const;
	/* 把对话框选中的变量追加到指定组的表格（采集 / 写回 / 波形），全部挂 ppId */
	void appendPickedVars(int group, const QList<DcPickedVar> &picked, uint8_t ppId);
	/* 「手工指定地址」：加一行 addr=0x0 的空行，挂 ppId，用户自己填地址与类型 */
	void appendEmptyRow(int group, uint8_t ppId);
	/* 该 CPU 下第一个已解析的 ELF 名（对话框的初始值）；没有返回 false */
	bool firstElfBaseName(const QString &cpuFullName, QString &elfName) const;
	/* 采集条目的下一个 varId（现有最大值 + 1） */
	uint32_t nextSampleVarId() const;
	/* 采集/写回/波形三组的 ppId 列改用下拉：候选 = 当前配置里已启用的程序点 */
	void refreshPpIdDelegates();
	/* 当前 CPU 所属组的成员（含自己），按 cpuId 升序。
	   分组依据是组播配置里 CPU 完整名的末尾序号（FCC1CPU1 -> 1），
	   不写死 id 列表；取不到名字或序号返回空表。
	   遍历范围 0~5 与 mp_cpuIdSpin 的 range 保持一致（6/7 是 BFCC 预留）。 */
	QList<int> cpuGroupMembers(int cpuId) const;
	/* 重写 <Points>...</Points> 并把 breakpointLimit 写回 <Breakpoint limit="N" .../>
	   （其余字节原样保留；先备份 .bak）；成功返回 true */
	bool savePointsToProfileFile(const std::vector<ProfilePoint> &points, uint32_t breakpointLimit, QString *errorText);

	QTabWidget *mp_tabWidget = nullptr;
	QTableView *mp_tables[5] = {};			// 1~4 有效
	QStandardItemModel *mp_viewModels[5] = {};	// 每个组一个视图模型（列不同，不能共用）
	/* ppId 下拉委托（2~4 组各一个；实际类型是 .cpp 里的 PpIdDelegate，只用基类指针持有） */
	QStyledItemDelegate *mp_ppIdDelegates[5] = {};
	/* 变量类型下拉委托（2~4 组各一个，选中后联动同行的宽度列） */
	QStyledItemDelegate *mp_typeDelegates[5] = {};
	/* 波形类型下拉委托（波形组专用，保留指针以便平台周期刷新时更新奈奎斯特上限） */
	QStyledItemDelegate *mp_waveTypeDelegate = nullptr;
	QPushButton *mp_btnAdd = nullptr;
	QPushButton *mp_btnDel = nullptr;
	QPushButton *mp_btnFanout = nullptr;
	QPushButton *mp_btnValidate = nullptr;
	QPushButton *mp_btnSave = nullptr;

	/* 00c Step 4：配置预览已移到外部（同步调试页 + 调试配置页右栏各一个 DcPreviewPanel），
	   本类只供数据（configStore / platformProfile / cpuNames）与 signalPreviewDataChanged 信号。 */
	QMap<int, QString> m_cpuNames;		// cpuId -> "FCC1CPU1"，主窗口注入

	/* 运行参数（不在四组表格里，但决定下发到哪台 / 何时放行） */
	QGroupBox *mp_runParamGroup = nullptr;
	QComboBox *mp_cpuCombo = nullptr;		/* 编辑目标 CPU：显示"CPU2（FCC2CPU1）"，itemData 存 cpuId */
	QComboBox *mp_goModeCombo = nullptr;
	QSpinBox *mp_autoGoCycleSpin = nullptr;

	/* 平台表（程序点地址的唯一来源）；路径由 SITTool 注入，「编辑/重新加载」入口在 Ribbon 上 */
	QString m_profilePath;

	DebugConfigTableModel m_model;
	QLabel *mp_statusLabel = nullptr;

	DebugConfig m_config;				// 当前表格对应的一份（= m_configs[m_editingCpu]）
	QMap<int, DebugConfig> m_configs;	// 每台 CPU 一份，key = cpuId（0~5）
	QMap<int, uint32_t> m_lastSeqByCpu;	// H-P2-3：本进程各 CPU 已编译的最新 seq，防同秒/回退撞号
	int m_editingCpu = 0;				// 当前正在编辑的 CPU 号
	PlatformProfile m_profile;
	std::vector<DcError> m_errors;		// 最近一次校验的阻断项
	std::vector<DcError> m_warnings;	// 最近一次校验的提示项（不阻断）
	std::vector<DcCellError> m_cellErrors;	// 解析失败的行（col=-1 表示整行）
	std::vector<DcError> m_deriveErrors;	// 程序点推导期的阻断项（如超硬件断点上限）
	DcGateResult m_lastGate;			// 最近一次地址门禁结论（预览摘要/状态条用）
	bool m_parseFailed = false;			// 有行解码失败：即使校验器没报错也不许保存
	bool m_allValidated = false;		// R6：全部 CPU 最近一次 applyValidation() 通过（任何编辑/重载即失效）
	bool m_rebuilding = false;			// 程序改视图时置位，避免 itemChanged 误判为"用户编辑"
};
