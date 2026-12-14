#include <QEvent>
#include <QGestureEvent>
#include <QPinchGesture>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QApplication>

#include "CustomPlotWG.h"

CustomPlotWG::CustomPlotWG(QWidget *parent)
	:QCustomPlot(parent)
{
	initGesture();
	for (int i = 0; i < m_gestureList.size(); ++i)
	{
        grabGesture(m_gestureList[i]);
	}
}

CustomPlotWG::~CustomPlotWG()
{

}

void CustomPlotWG::mouseMoveEvent(QMouseEvent *event)
{
	if (m_isPinchTriggered)
	{
		event->accept();
		return;
	}
    QCustomPlot::mouseMoveEvent(event);
}

void CustomPlotWG::mousePressEvent(QMouseEvent *event)
{
    setInteraction(QCP::iRangeDrag, true);
    QCustomPlot::mousePressEvent(event);
}

bool CustomPlotWG::event(QEvent *event)
{
	if (event->type() == QEvent::Gesture)
	{
		return gestureEvent(static_cast<QGestureEvent*>(event));
	}
			
	return QCustomPlot::event(event);
}

void CustomPlotWG::initGesture()
{
	m_gestureList << Qt::PinchGesture;
}

bool CustomPlotWG::gestureEvent(QGestureEvent *event)
{
	if (QGesture *pinch = event->gesture(Qt::PinchGesture))
	{
		pinchTriggered(static_cast<QPinchGesture *>(pinch));
	}
	return true;
}

void CustomPlotWG::pinchTriggered(QPinchGesture* gesture)
{
	QPinchGesture::ChangeFlags changeFlags = gesture->changeFlags();
	if (gesture->state() == Qt::GestureStarted)
	{
		m_isPinchTriggered = true;
        setInteraction(QCP::iRangeDrag, false);
#ifndef QT_NO_CURSOR
        setCursor(Qt::SizeVerCursor);
#endif
	}
	else if (gesture->state() == Qt::GestureUpdated)
	{
        if (changeFlags & QPinchGesture::ScaleFactorChanged)
		{
            QPointF globalPosF = gesture->centerPoint();
            QPointF posF = mapFromGlobal(QPoint(globalPosF.x(), globalPosF.y()));

            int factor = (gesture->scaleFactor() - 1.0) * 1200;

            QWheelEvent wheelEvent(posF, factor, Qt::NoButton, Qt::NoModifier);
			QApplication::sendEvent(this, &wheelEvent);
		}
	}
	else 
	{
		m_isPinchTriggered = false;
        //setInteraction(QCP::iRangeDrag, true);
#ifndef QT_NO_CURSOR
        setCursor(Qt::ArrowCursor);
#endif
	}		
}
