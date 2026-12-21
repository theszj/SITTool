#pragma once

/*
	DcVarPickerDialog —— 调试配置页的「选程序点 + 选变量」组合对话框

	为什么合成一个对话框（原先只有右侧变量部分）：
	  程序点是"这一行挂在哪执行"的第一个决策，变量是第二个。分成两个对话框串行弹，
	  用户在第二个框里就看不见刚才选的是哪个点（地址/描述都看不到），很容易选错。
	  左右并排，一眼能看到"挂在 0x1200 · 采集 · 控制律读取俯仰指令变量之后"。

	为什么不用旧的 GVNameTypeSelectUI / SynchroSettingAndGVSelectUI（后者已于 C-4 删除）：
	  那两个是"同步调试"语境的组件，都允许在对话框里切换 CPU / FCC。
	  调试配置页的条目是**逐 CPU 一份**的，一旦在对话框里切到别的 CPU，
	  选出来的地址就属于另一台机器，会形成"静默错配"——正是这次要消掉的问题。
	  所以 cpuFullName 作为构造参数锁死，界面只显示不给改。
	  **但 ELF 可以切**：同一台 CPU 下可能有多个编译产物，切换不会跨机器，
	  而且用户确实需要"在几个 ELF 之间挑变量"。

	为什么不用 Q_OBJECT：
	  只用到按钮的 clicked，lambda 足够，免去 moc 登记（与 PointTableEditor 同款做法）。

	数据来源：
	  ElfDataManager::m_elfFileDataProcMap[cpuFullName][elfBaseName] → ElfDataProc
	  ElfDataProc::mp_varNameTreeModel 是"结构体已展开、数组显示为 a[N]"的树，直接 setModel。
	  地址不在这里查——避免每选一个变量就触发一次 gdb；统一在「确定」时批量查（见 .cpp）。
*/

#include <QDialog>
#include <QList>
#include <QString>

#include <vector>

#include "data/debugconfig/DcVarMapper.h"
#include "data/debugconfig/PlatformProfile.h"

class QLineEdit;
class QTreeView;
class QTableWidget;
class QComboBox;
class QLabel;
class QStandardItem;
class ElfDataProc;

/* 选中的一个变量（已带齐映射所需元信息） */
struct DcPickedVar
{
	QString varName;			// "a.b.c" / "a[]" / "a[3].f"
	QString typeName;			// 原始类型名（显示用）
	int elfTypeInt = -1;
	int reportedSize = 0;		// 上位机 ABI 报的字节数（仅提示）
	bool isArray = false;		// 是否是"整块数组"（名字里含 []），单元素 a[3] 为 false
	bool isStruct = false;
	bool isPointer = false;
	bool isBitField = false;
	quint64 arrayCount = 1;		// 整块数组的元素总数（各维相乘）
	quint32 addr = 0;
	bool addrResolved = false;
};

/* 树节点 → 变量路径。
   树的显示是 "a[700]" / "a[2][3]" / "s.f"，所以路径里用 [] 占位，
   arraySizes 给出每个 [] 对应的维度尺寸，供后面让用户填下标。 */
struct DcVarPath
{
	QString templateName;		// "a[]" / "a[][].f" / "x"
	QList<int> arraySizes;		// 与 templateName 里的 [] 一一对应
	bool hasPointer = false;	// 路径上有 *（指针），映射层会拒绝
};

class DcVarPickerDialog : public QDialog
{
public:
	/* profilePoints：平台表里的程序点（左栏候选）。空表会让左栏空着，
	   用户就"没有执行位置"可选，确定按钮会拦住。
	   targetGroup：当前编辑的组（2=变量采集 / 3=常值写回 / 4=波形注入）。
	   常值写回与波形注入的单变量宽度上限是 4 字节（协议目标值只有 4 字节，不支持 f64），
	   所以"下发宽度"是否可用的判定必须带上目标组。 */
	DcVarPickerDialog(const QString &cpuFullName, const QString &elfBaseName,
					  const std::vector<ProfilePoint> &profilePoints,
					  int targetGroup = 2, QWidget *parent = nullptr);

	QList<DcPickedVar> pickedVars() const { return m_picked; }
	/* 左栏选中的程序点（确定时一定有值：没选就拦住） */
	uint8_t selectedPpId() const { return m_selectedPpId; }
	bool hasSelectedPoint() const { return m_hasSelectedPoint; }
	/* true = 用户点了「手工指定地址」，调用方应建一行空地址让用户自己填，
	   而不是用 pickedVars() 建行 */
	bool manualAddr() const { return m_manualAddr; }
	/* 用户最终用的 ELF（可能切换过），调用方可用于日志 */
	QString elfBaseName() const { return m_elfBaseName; }

	/* 打不开树 / 查不到地址等整体性问题，回到调用方在状态栏显示 */
	QString lastError() const { return m_lastError; }

private:
	void initUi();
	/* 填充 ELF 下拉并从 m_elfBaseName 加载变量树 */
	void initElfCombo();
	void initTree();
	/* 左栏：按 profilePoints 填程序点表 */
	void initPointTable();
	/* 左栏下方的"当前程序点"显示框（默认第一个；选择变化时更新） */
	void updatePointInfo();
	void addSelectedToList();
	void removeSelectedFromList();
	void refreshListTable();
	void resolveAddresses();
	void onAccept();

	/* 按目标组判定"下发宽度"是否可用。
	   true = 可用（mapped 有效）；false = 不可用（mapped 清零）：
	     shortReason = 列内短标签（如 "不支持8B整型"），
	     fullTip     = 完整中文原因（"变量名：原因"，tooltip / 信息栏用）。 */
	bool evaluateVarWidth(const DcPickedVar &picked, DcVarMapped *mapped,
						  QString *shortReason, QString *fullTip) const;

	/* 树节点 → 变量路径：a[3] → a[]，a.b[2].c → a.b[].c（与同步调试的拼法一致），
	   同时把每一维的尺寸记进 arraySizes。 */
	bool itemToVarPath(QStandardItem *item, DcVarPath &path) const;

	/* 就数组下标问用户（支持多维，逗号分隔）。返回 false = 用户放弃这一项。
	   注意不能是 const：要把 this 作为对话框父窗口传出去。 */
	bool askArrayIndex(const DcVarPath &path, QString &varName);

	/* 从 ELF 符号表直接取地址。只对"顶层变量"有效（名字里不能有 '.' 和 '['）：
	   符号表只有符号基址，struct 成员/数组元素要算偏移，那部分交给 gdb。
	   返回 false 表示该变量不在符号表里或需要偏移，调用方再走缓存/gdb。 */
	bool symbolAddressOf(const QString &varName, quint32 &addr) const;

	void setInfo(const QString &text);

	QString m_cpuFullName;
	QString m_elfBaseName;
	ElfDataProc *mp_proc = nullptr;

	std::vector<ProfilePoint> m_profilePoints;	// 左栏候选
	uint8_t m_selectedPpId = 0;
	bool m_hasSelectedPoint = false;
	bool m_manualAddr = false;

	int m_targetGroup = 2;			// 2=采集 / 3=常值写回 / 4=波形注入（决定 4 字节宽度上限）

	QComboBox *mp_elfCombo = nullptr;
	QTableWidget *mp_pointTable = nullptr;
	QLabel *mp_pointInfo = nullptr;		/* "当前程序点：1    地址 0x…" + 描述 */
	QLineEdit *mp_filter = nullptr;
	QTreeView *mp_tree = nullptr;
	QTableWidget *mp_list = nullptr;
	QLabel *mp_info = nullptr;

	QList<DcPickedVar> m_picked;
	bool m_addressResolved = false;	// 是否已跑过地址解析（决定地址列显示"待解析"还是"未解析"）
	QString m_lastError;
};
