#pragma once

#include <QWidget>
#include <Qt>

#include "SITToolTools.h"

class QEvent;
class QGestureEvent;
class QPinchGesture;
class QMouseEvent;
class QMouseEvent;

/*
	支持手势（放大，缩小）的CustomPlot		
*/

class CustomPlotWG : public QCustomPlot
{
public:
	CustomPlotWG(QWidget *parent = nullptr);

	~CustomPlotWG();

	virtual bool event(QEvent *ev);

protected:
	virtual void mouseMoveEvent(QMouseEvent *event);
    virtual void mousePressEvent(QMouseEvent *event);

private:
	
	// 支持的手势类型（Qt::PinchGesture）
	QList<Qt::GestureType> m_gestureList;
	void initGesture();

	bool m_isPinchTriggered = false;
	bool gestureEvent(QGestureEvent *event);
	void pinchTriggered(QPinchGesture* gesture);
};
