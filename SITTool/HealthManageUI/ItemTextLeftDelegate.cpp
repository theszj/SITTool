#include "ItemTextLeftDelegate.h"
#include <QApplication>
#include <QItemDelegate>
#include <QTreeWidgetItem>
ItemTextLeftDelegate::ItemTextLeftDelegate(QObject * parent) : QStyledItemDelegate(parent) {
	
}

ItemTextLeftDelegate::~ItemTextLeftDelegate() {
	
}

void ItemTextLeftDelegate::paint(QPainter * painter, const QStyleOptionViewItem & option, const QModelIndex & index) const 
{
	QStyleOptionViewItem opt = option;
	initStyleOption(&opt, index);
	// 设置文本对齐为居中
	opt.textElideMode = Qt::ElideLeft;
	opt.displayAlignment = Qt::AlignRight | Qt::AlignVCenter;

	// 使用QStyledItemDelegate的默认绘制方法
	QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter);
	
}
