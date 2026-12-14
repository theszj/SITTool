#pragma once
#include <QStyledItemDelegate>
#include <QPainter>
class ItemTextLeftDelegate : public QStyledItemDelegate {
	Q_OBJECT

public:
	ItemTextLeftDelegate(QObject * parent = Q_NULLPTR);
	~ItemTextLeftDelegate();
	void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
	
};
