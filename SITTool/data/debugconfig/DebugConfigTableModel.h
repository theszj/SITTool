#pragma once

/*
	DebugConfigTableModel —— 调试配置表数据绑定层（U16）

	把 DebugConfig 的四组条目映射为"表格行"，供 DebugConfigUI 的 QTableView 消费。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	职责：
	1. 四组条目 → 行数据（每行 = 字符串数组，按列顺序）
	2. 校验错误 → (组别, 行, 列) 红标定位
	3. 地址列只读标记（来源 PlatformProfile）
	4. 增删改行的逻辑（不碰 UI 控件）
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

/* 一行的显示数据 */
struct DcRow
{
	std::vector<std::string> cells;	// 每列文本
	bool readOnly = false;			// 整行只读（如程序点地址列所在行）
};

/* 校验错误的 UI 定位 */
struct DcCellError
{
	int group;		// DcGroup
	int row;
	int col;
	std::string message;
};

class DebugConfigTableModel
{
public:
	DebugConfigTableModel();

	/* 列定义（每组不同，返回列头文本数组） */
	static std::vector<std::string> columnsForGroup(int group);

	/* 设置数据（来自 DebugConfig 的四组条目） */
	void setItems(int group, const std::vector<DcRow> &rows);

	/* 增删改 */
	int rowCount(int group) const;
	bool addRow(int group, const DcRow &row);
	bool removeRow(int group, int row);
	bool setCell(int group, int row, int col, const std::string &text);
	std::string cell(int group, int row, int col) const;

	/* 只读列（可多次调用，按列累积）。
	   典型用法：程序点组的 addr；采集组的 varId（自动编号）与 cpuId（恒等于当前编辑 CPU）；
	   三组的 slot(编译)。 */
	void setAddrColumnReadOnly(int group, int col);
	bool isCellReadOnly(int group, int row, int col) const;

	/* 校验错误红标 */
	void clearErrors();
	void addError(const DcCellError &err);
	const std::vector<DcCellError> &errors() const;
	bool hasError(int group, int row, int col) const;
	std::string errorMessage(int group, int row, int col) const;

private:
	std::vector<DcRow> m_rows[5];	// 5 组（GENERAL 不用，1~4 对应 DcGroup）
	std::vector<int> m_readOnlyCols[5];	// 每组的只读列（可多个；空 = 全可编辑）
	std::vector<DcCellError> m_errors;
};
