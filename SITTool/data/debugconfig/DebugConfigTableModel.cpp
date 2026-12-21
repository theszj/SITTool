#include "DebugConfigTableModel.h"

DebugConfigTableModel::DebugConfigTableModel()
{
}

std::vector<std::string> DebugConfigTableModel::columnsForGroup(int group)
{
	/* 列顺序与 DebugConfig.h 结构体字段序一致（varName 只存 XML、不进字节流，
	   但列位置与 Codec 的 encode/decode 严格一致，改这里必须同步改 DebugConfigCodec） */
	switch (group)
	{
	case 1:	// POINTS
		return {"ppId", "addr(只读)", "enable", "prio", "triggerCycle", "dutyMask"};
	case 2:	// SAMPLES
		return {"varId", "addr", "varName", "type", "width", "cpuId", "ppId", "slot(编译)"};
	case 3:	// WRITES
		return {"addr", "varName", "type", "width", "targetValue", "startCycle", "endCycle", "ppId", "slot(编译)"};
	case 4:	// WAVES
		return {"waveType", "targetType", "targetWidth", "amp", "freq", "freqEnd",
		        "startCycle", "endCycle", "targetAddr", "varName", "injectMode", "ppId", "slot(编译)"};
	default:
		return {};
	}
}

void DebugConfigTableModel::setItems(int group, const std::vector<DcRow> &rows)
{
	if (group < 1 || group > 4) return;
	m_rows[group] = rows;
}

int DebugConfigTableModel::rowCount(int group) const
{
	if (group < 1 || group > 4) return 0;
	return (int)m_rows[group].size();
}

bool DebugConfigTableModel::addRow(int group, const DcRow &row)
{
	if (group < 1 || group > 4) return false;
	m_rows[group].push_back(row);
	return true;
}

bool DebugConfigTableModel::removeRow(int group, int row)
{
	if (group < 1 || group > 4) return false;
	if (row < 0 || row >= (int)m_rows[group].size()) return false;
	m_rows[group].erase(m_rows[group].begin() + row);
	return true;
}

bool DebugConfigTableModel::setCell(int group, int row, int col, const std::string &text)
{
	if (group < 1 || group > 4) return false;
	if (row < 0 || row >= (int)m_rows[group].size()) return false;
	DcRow &r = m_rows[group][row];
	if (col < 0 || col >= (int)r.cells.size()) return false;
	if (isCellReadOnly(group, row, col)) return false;
	r.cells[col] = text;
	return true;
}

std::string DebugConfigTableModel::cell(int group, int row, int col) const
{
	if (group < 1 || group > 4) return "";
	if (row < 0 || row >= (int)m_rows[group].size()) return "";
	const DcRow &r = m_rows[group][row];
	if (col < 0 || col >= (int)r.cells.size()) return "";
	return r.cells[col];
}

void DebugConfigTableModel::setAddrColumnReadOnly(int group, int col)
{
	if (group < 1 || group > 4) return;
	if (col < 0) return;

	/* 同一列重复登记就去重（initTables 与后续逻辑可能都调一次） */
	std::vector<int> &cols = m_readOnlyCols[group];
	for (size_t i = 0; i < cols.size(); i++)
	{
		if (cols[i] == col) return;
	}
	cols.push_back(col);
}

bool DebugConfigTableModel::isCellReadOnly(int group, int row, int col) const
{
	(void)row;
	if (group < 1 || group > 4) return false;
	const std::vector<int> &cols = m_readOnlyCols[group];
	for (size_t i = 0; i < cols.size(); i++)
	{
		if (cols[i] == col) return true;
	}
	return false;
}

void DebugConfigTableModel::clearErrors() { m_errors.clear(); }

void DebugConfigTableModel::addError(const DcCellError &err) { m_errors.push_back(err); }

const std::vector<DcCellError> &DebugConfigTableModel::errors() const { return m_errors; }

bool DebugConfigTableModel::hasError(int group, int row, int col) const
{
	for (size_t i = 0; i < m_errors.size(); i++)
	{
		const DcCellError &e = m_errors[i];
		if (e.group == group && e.row == row && e.col == col)
			return true;
	}
	return false;
}

std::string DebugConfigTableModel::errorMessage(int group, int row, int col) const
{
	std::string out;
	for (size_t i = 0; i < m_errors.size(); i++)
	{
		const DcCellError &e = m_errors[i];
		if (e.group != group || e.row != row || (e.col != col && e.col >= 0))
		{
			continue;
		}
		if (e.message.empty())
		{
			continue;
		}
		if (!out.empty())
		{
			if (out.find(e.message) != std::string::npos)
			{
				continue;
			}
			out += "；";
		}
		out += e.message;
	}
	return out;
}
