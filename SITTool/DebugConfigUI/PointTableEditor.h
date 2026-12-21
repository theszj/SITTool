#pragma once

/*
	PointTableEditor —— 程序点表编辑器（编辑 PlatformProfile.xml 的 <Points> 段）

	为什么不在「调试配置」的四组表格里直接编辑程序点：
	  程序点是**平台基线**（飞控方给出的地址映射），不属于某台 CPU 的运行配置。
	  运行配置只按 ppId 引用程序点，地址一律来自平台表；所以编辑入口独立成一个对话框。

	字段与 <Point> 属性一一对应：
	  id / role / insnKind / desc / addr / addrSource / prio / enable
	  note 是说明性文字，ProfilePoint 里不存、本对话框也不改，写回时按 id 原样保留
	  （见 DebugConfigUI::savePointsToProfileFile）。

	界面列（5 列可见）：程序点号 / 地址 / 地址来源 / 启用 / 说明。
	  - 用途（role）列已删除：原 role 存在「程序点号」格的 Qt::UserRole 里随行带回，
	    既有行保留原值，新增行写 "observe"；
	  - 优先级（prio）与指令类型（insnKind）两列保留为隐藏列：既有行原值不变，
	    新增行按协议默认写 prio=0、insnKind="nop_anchor"；
	  - 「地址来源」为中文下拉（占位地址/飞控方提供/已核对可用），UserRole 存枚举值。

	注意：本类**故意不带 Q_OBJECT**（只用 QDialog 自己的 accept/reject + lambda 连接），
	所以不需要 moc，工程里只登记 .cpp / .h 两条即可。
*/

#include <QDialog>
#include <vector>

#include "data/debugconfig/PlatformProfile.h"

class QTableWidget;
class QPushButton;

class PointTableEditor : public QDialog
{
public:
	explicit PointTableEditor(const std::vector<ProfilePoint> &points, uint32_t breakpointLimit = 0, QWidget *parent = nullptr);

	/* 用户点"确定"后的结果：ppId 唯一、addr 可解析、addrSource 必为三态之一 */
	std::vector<ProfilePoint> points() const { return m_points; }

	/* 工具栏「最大程序点个数」（1~16）；打开时取 PlatformProfile.breakpoint.limit，0 按 5 显示。
	   确认时由调用方连同 points 一起写回 PlatformProfile.xml 的 <Breakpoint limit="N" .../>。 */
	int maxPointCount() const;

private:
	void initUi();
	void addRow(const ProfilePoint &point);
	void removeSelectedRows();
	bool collectFromTable(QString *errorText);
	void onAccept();

	QTableWidget *mp_table = nullptr;
	QPushButton *mp_btnAdd = nullptr;
	QPushButton *mp_btnDel = nullptr;
	class QSpinBox *mp_spinMaxPoints = nullptr;
	uint32_t m_initialBreakpointLimit = 0;
	std::vector<ProfilePoint> m_points;
};
