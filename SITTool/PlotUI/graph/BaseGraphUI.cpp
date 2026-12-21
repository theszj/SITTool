#include <QHBoxLayout>
#include "SITToolTools.h"
#include "CustomPlotWG.h"

#include "BaseGraphUI.h"

BaseGraphUI::BaseGraphUI(int id, const QString &graphName, const QList<QString> &varNameList, const GraphType &graphType /*= OneGraph*/, QWidget *parent /*= 0*/)
	: QWidget(parent), m_id(id), m_graphName(graphName), m_varNameList(varNameList), m_graphType(graphType)
{
	initUI();
	initConnects();
}

BaseGraphUI::~BaseGraphUI()
{
	if (mp_plot)
	{
        mp_plot->deleteLater();
	}
}

void BaseGraphUI::setGraphVisible(bool visible)
{
	for (int i = 0; i < m_graphItemList.size(); ++i)
	{
		m_graphItemList[i].setVisible(visible);
	}
	if (m_graphType == MCCGraph)
	{
		mp_mccErrorGraph->setVisible(visible);
	}
}

void BaseGraphUI::slotAddPoint(const double x, double y, bool isExcept /*= false*/)
{	
	if (m_varNameList.size() != 1)
	{
		return;
	}

	// 添加数据
	int index = 0;
	m_graphItemList[index].addData(x, y);
	QString text = QString("value: %1").arg(y);
	mp_valueLabel->setText(text);

	// 是否有异常
	if (!m_preIsExcept && isExcept)
	{
		GraphRect rect;
		rect.init(mp_plot, m_rectColor);
		m_graphRectList.append(rect);
	}

	if (isExcept)
	{
		GraphRect &graphRect = m_graphRectList.last();
		QCPRange yRange = mp_plot->yAxis->range();
		graphRect.addData(x, yRange.upper, yRange.lower);
	}
	updateRange(x, y, m_isFirst);
	m_isFirst = false;

	m_preIsExcept = isExcept;
	m_preXValue = x;
}

void BaseGraphUI::slotAddPoints(const double x, const double y, int itemNum)
{
	if (m_varNameList.size() < itemNum)
	{
		return;
	}

	// 添加数据
	double yMax = 0;
	m_graphItemList[itemNum].addData(x, y);
	if (yMax < y)
	{
		yMax = y;
	}
	updateRange(x, yMax, m_isFirst);
	m_isFirst = false;
}

void BaseGraphUI::slotReplot()
{
	mp_plot->replot(QCustomPlot::rpQueuedReplot);
}

/* D5：回放前/停止回放时清空曲线数据、异常矩形并重置 x/y 轴范围 */
void BaseGraphUI::clearGraphData()
{
	if (mp_plot != nullptr)
	{
		const int graphCount = mp_plot->graphCount();
		for (int i = 0; i < graphCount; ++i)
		{
			QCPGraph *g = mp_plot->graph(i);
			if (g != nullptr && g->data() != nullptr)
			{
				g->data()->clear();
			}
		}
	}

	for (int i = 0; i < m_graphRectList.size(); ++i)
	{
		GraphRect &rect = m_graphRectList[i];
		rect.m_xVector.clear();
		rect.m_yUpVector.clear();
		rect.m_yDownVector.clear();
		if (rect.mp_upGraph != nullptr && rect.mp_upGraph->data() != nullptr)
		{
			rect.mp_upGraph->data()->clear();
		}
		if (rect.mp_downGraph != nullptr && rect.mp_downGraph->data() != nullptr)
		{
			rect.mp_downGraph->data()->clear();
		}
	}

	if (mp_mccErrorGraph != nullptr && mp_mccErrorGraph->data() != nullptr)
	{
		mp_mccErrorGraph->data()->clear();
	}

	m_hasPrePoint = false;
	m_preXValue = 0;
	m_preIsExcept = false;
	m_isFirst = true;
	m_xRange = QCPRange(0, 100);
	m_yRange = QCPRange(0, 100);

	if (mp_plot != nullptr)
	{
		mp_plot->xAxis->setRange(0, 100);
		mp_plot->yAxis->setRange(0, 100);
		if (mp_errorXAxis != nullptr)
		{
			mp_errorXAxis->setRange(0, 100);
		}
		if (mp_errorYAxis != nullptr)
		{
			mp_errorYAxis->setRange(0, 100);
		}
		if (mp_valueLabel != nullptr)
		{
			mp_valueLabel->setText(QString("value: %1").arg(0));
		}
		mp_plot->replot(QCustomPlot::rpQueuedReplot);
	}
}

void BaseGraphUI::slotButtonClicked()
{
	QPushButton *button = (QPushButton *)sender();
	if (button == mp_closePlotButton)
	{
		emit signalGraphCloseButtonClicked(m_id);
	}
}

void BaseGraphUI::slotAddPointForHistory(const VarData &varData)
{
	const QVector<double> &xList = varData.m_xVector;
	const QVector<double> &yList = varData.m_yVector;
	const QVector<bool> &exceptList = varData.m_isExceptVector;
	
	if (xList.isEmpty())
	{
		return;
	}

	bool preIsExcept = false;
	
	for (int i = 0; i < xList.size(); ++i)
	{
		m_graphItemList[0].addData(xList[i], yList[i]);

		bool isExcept = false;
		if (exceptList[i])
		{
			isExcept = true;
		}

		// 是否有异常
		if (!preIsExcept && isExcept)
		{
			GraphRect rect;
			rect.init(mp_plot, m_rectColor);
			m_graphRectList.append(rect);
		}
		if (isExcept)
		{
			GraphRect &graphRect = m_graphRectList.last();
			QCPRange yRange = mp_plot->yAxis->range();
			graphRect.addData(xList[i], yRange.upper, yRange.lower);
		}
		preIsExcept = isExcept;
	}

	double minX = xList.first();
	double maxX = xList.last();

	double minY = varData.getYMinValue();
	double maxY = varData.getYMaxValue();

	disconnect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	mp_plot->xAxis->setRange(QCPRange(minX, maxX));
	connect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	mp_plot->yAxis->setRange(QCPRange(minY - 1, maxY + 1));
}

void BaseGraphUI::slotAppPointsForHistory(const QList<VarData> &varDataList)
{
	if (m_varNameList.size() != varDataList.size())
	{
		return;
	}

	if (varDataList[0].m_xVector.isEmpty())
	{
		return;
	}
	double minError = 10000000;
	double maxError = 0;

	bool preIsExcept = false;
	for (int i = 0; i < varDataList[0].m_xVector.size(); ++i)
	{
		QList<double> xVarList;
		QList<double> yVarList;
		QList<bool> exceptVarList;
		
		for (int index = 0; index < varDataList.size(); ++index)
		{
			const VarData &varData = varDataList[index];
			const QVector<double> &xList = varData.m_xVector;
			const QVector<double> &yList = varData.m_yVector;
			const QVector<bool> &exceptList = varData.m_isExceptVector;
			xVarList.append(xList[i]);
			yVarList.append(yList[i]);
			exceptVarList.append(exceptList[i]);
		}

		bool isExcept = false;
		for (int index = 0; index < xVarList.size(); ++index)
		{
			m_graphItemList[index].addData(xVarList[index], yVarList[index]);
			if (exceptVarList[index])
			{
				isExcept = true;
			}
		}

		// 是否有异常
		if (!preIsExcept && isExcept)
		{
			GraphRect rect;
			rect.init(mp_plot, m_rectColor);
			m_graphRectList.append(rect);
		}
		if (isExcept)
		{
			GraphRect &graphRect = m_graphRectList.last();
			QCPRange yRange = mp_plot->yAxis->range();
			graphRect.addData(xVarList[0], yRange.upper, yRange.lower);
		}
		preIsExcept = isExcept;
		
		if (m_graphType == MCCGraph)
		{
			double min = yVarList[0];
			double max = yVarList[0];
			for (int index = 1; index < yVarList.size(); ++index)
			{
				min = qMin(min, yVarList[index]);
				max = qMax(max, yVarList[index]);
			}
			mp_mccErrorGraph->addData(xVarList[0], max - min);

			minError = qMin(min, minError);
			maxError = qMax(max, maxError);
		}
	}	

	double minX = varDataList[0].m_xVector.first();
	double maxX = varDataList[0].m_xVector.last();
	disconnect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	mp_plot->xAxis->setRange(QCPRange(minX, maxX));
	connect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));

	double minY = varDataList[0].getYMinValue();
	double maxY = varDataList[0].getYMaxValue();
	for (int i = 1; i < varDataList.size(); ++i)
	{
		minY = qMin(minX, varDataList[i].getYMinValue());
		maxY = qMax(maxY, varDataList[i].getYMaxValue());
	}
	mp_plot->yAxis->setRange(QCPRange(minY - 1, maxY + 1));

	if (m_graphType == MCCGraph)
	{
		disconnect(mp_errorXAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
			mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::setRange));
		mp_errorXAxis->setRange(QCPRange(minX - 1, maxX + 1));
		connect(mp_errorXAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
			mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::setRange));

		mp_errorYAxis->setRange(QCPRange(minError - 1, maxError + 1));
	}
}

void BaseGraphUI::slotMouseDoubleClickedEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
	{
		emit signalGraphDoubleClicked(m_id);
	}
}

void BaseGraphUI::slotMousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::RightButton)
	{
		m_originPos = event->pos();
		mp_rubberBand->setGeometry(QRect(m_originPos, QSize()));
		mp_rubberBand->show();
	}
}

void BaseGraphUI::slotMouseReleaseEvent(QMouseEvent *event)
{
	if (mp_rubberBand->isVisible())
	{
		const QRect zoomRect = mp_rubberBand->geometry();
		int xp1, yp1, xp2, yp2;
		if (zoomRect.width() > 5 && zoomRect.height() > 5)
		{
			//获取坐标
			zoomRect.getCoords(&xp1, &yp1, &xp2, &yp2);
			double x1 = mp_plot->xAxis->pixelToCoord(xp1);
			double x2 = mp_plot->xAxis->pixelToCoord(xp2);
			double y1 = mp_plot->yAxis->pixelToCoord(yp1);
			double y2 = mp_plot->yAxis->pixelToCoord(yp2);
			mp_plot->xAxis->setRange(x1, x2);
			mp_plot->yAxis->setRange(y1, y2);
			mp_rubberBand->hide();
			mp_plot->replot(QCustomPlot::rpQueuedReplot);
		}
	}
}

void BaseGraphUI::slotMouseMoveEvent(QMouseEvent *event)
{
	//获取鼠标坐标，相对父窗体坐标
	int xPos = event->pos().x();
	int yPos = event->pos().y();

	//鼠标坐标转化为CustomPlot内部坐标
	float xVal = mp_plot->xAxis->pixelToCoord(xPos);
	float yVal = mp_plot->yAxis->pixelToCoord(yPos);

	// 更新Tracer
	for (int i = 0; i < m_graphItemList.size(); i++) 
	{
		GraphTracerItem &graphItem = m_graphItemList[i];
		double yVal = graphItem.getYValue(xVal);
		graphItem.updateTracerAndText(xVal, yVal);
	}
	emit signalMouseMove(m_id, xVal);
	mp_plot->replot(QCustomPlot::rpQueuedReplot);

	// 选中部分重新绘图
	if (mp_rubberBand->isVisible())
	{
		mp_rubberBand->setGeometry(QRect(m_originPos, event->pos()).normalized());
	}
}

void BaseGraphUI::slotXValueMouseMove(int id, double xValue)
{
	if (m_id == id)
	{
		return;
	}
	for (int i = 0; i < m_graphItemList.size(); i++)
	{
		GraphTracerItem &graphItem = m_graphItemList[i];
		double yVal = graphItem.getYValue(xValue);
		graphItem.updateTracerAndText(xValue, yVal);
	}
	mp_plot->replot(QCustomPlot::rpQueuedReplot);
}

void BaseGraphUI::slotXAxisRangeChanged(const QCPRange &range)
{
	emit signalXAxisRangeChanged(m_id, range);
	m_xRange = range;
}

void BaseGraphUI::slotXAxisRangeChanged(int id, const QCPRange &range)
{
	if (m_id != id)
	{
		return;
	}
	disconnect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged), 
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	mp_plot->xAxis->setRange(range);
	connect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	mp_plot->replot(QCustomPlot::rpQueuedReplot);
}

void BaseGraphUI::slotYAxisRangeChanged(const QCPRange &range)
{
// 	for (int i = 0; i < m_graphRectList.size(); ++i)
// 	{
// 		GraphRect &graphRect = m_graphRectList[i];
// 		QCPRange yRange = mp_plot->yAxis->range();
// 		graphRect.setYData(yRange.upper, yRange.lower);
// 	}

	emit signalYAxisRangeChanged(m_id, range);
	m_yRange = range;
}

void BaseGraphUI::slotYAxisRangeChanged(int id, const QCPRange &range)
{
	if (m_id != id)
	{
		return;
	}
	disconnect(mp_plot->yAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotYAxisRangeChanged));
	mp_plot->yAxis->setRange(range);
	connect(mp_plot->yAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotYAxisRangeChanged));
	mp_plot->replot(QCustomPlot::rpQueuedReplot);
}

void BaseGraphUI::initUI()
{
	initMainLayout();
	initPlot();
	initGraphs();
	initRubberBand();
}

void BaseGraphUI::initConnects()
{

}

void BaseGraphUI::initPlot()
{
	// new plot
	mp_plot = new CustomPlotWG(this);
	mp_mainLayout->addWidget(mp_plot);
	mp_plot->setAntialiasedElement(QCP::aeAll, false);	//关闭抗锯齿效果
	mp_plot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectAxes | QCP::iMultiSelect
		| QCP::iSelectLegend | QCP::iSelectPlottables);

	// set range
	mp_plot->xAxis->setRange(0, 100);	
	mp_plot->yAxis->setRange(0, 100);
	m_xRange = QCPRange(0, 100);
	m_yRange = QCPRange(0, 100);
	//mp_plot->axisRect()->setupFullAxesBox();

	// add title
	mp_plot->plotLayout()->insertRow(0);
	mp_graphTitle = new QCPTextElement(mp_plot, m_graphName);
	mp_plot->plotLayout()->addElement(0, 0, mp_graphTitle);

	//value text
	mp_valueLabel = new QLabel(this);
	QString text = QString("value: %1").arg(0);
	mp_valueLabel->setText(text);
	mp_valueLabel->setGeometry(20, 15, 200, 15);

	// 设置x，y轴显示内容
	//mp_plot->xAxis->setLabel(QString::fromLocal8Bit("time"));
	//mp_plot->yAxis->setLabel(QString::fromLocal8Bit("value"));
	mp_plot->legend->setVisible(true);
	mp_plot->xAxis2->setVisible(false);
	mp_plot->yAxis2->setVisible(false);

	//// 关闭按钮
	//mp_closePlotButton = new QPushButton(this);
	//mp_closePlotButton->setText("X");
	//mp_closePlotButton->setGeometry(100, 15, 20, 20);
	//connect(mp_closePlotButton, &QPushButton::clicked, this, &BaseGraphUI::slotButtonClicked);
	
	connect(mp_plot, &QCustomPlot::mousePress, this, &BaseGraphUI::slotMousePressEvent);
	connect(mp_plot, &QCustomPlot::mouseRelease, this, &BaseGraphUI::slotMouseReleaseEvent);
	connect(mp_plot, &QCustomPlot::mouseMove, this, &BaseGraphUI::slotMouseMoveEvent);
	connect(mp_plot, &QCustomPlot::mouseDoubleClick, this, &BaseGraphUI::slotMouseDoubleClickedEvent);
	connect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotXAxisRangeChanged));
	connect(mp_plot->yAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
		this, QOverload<const QCPRange &>::of(&BaseGraphUI::slotYAxisRangeChanged));	
}

void BaseGraphUI::initGraphs()
{
	GraphDataManager *graphDataManager = GraphDataManager::getInstance();
	for (int i = 0; i < m_varNameList.size(); ++i)
	{
		QString varName = m_varNameList[i];
		QColor color = graphDataManager->getColor(i);

		GraphTracerItem graphItem;
		graphItem.init(varName, mp_plot, color);
		m_graphItemList.append(graphItem);
	}

	// 多通道比较图
	if (m_graphType == MCCGraph)
	{
		int count = mp_plot->plotLayout()->rowCount();
		mp_plot->plotLayout()->insertRow(count);

		QCPAxisRect *errorAxisRect = new QCPAxisRect(mp_plot);
		mp_plot->plotLayout()->addElement(count, 0, errorAxisRect);
		mp_errorXAxis = errorAxisRect->axis(QCPAxis::atBottom);
		mp_errorYAxis = errorAxisRect->axis(QCPAxis::atLeft);

		mp_errorXAxis->setLayer("axes");
		mp_errorXAxis->setLabel(QString::fromLocal8Bit("x"));
		mp_errorXAxis->setRange(0, 100);

		mp_errorYAxis->grid()->setLayer("grid");
		mp_errorYAxis->setLabel(QString::fromLocal8Bit("error"));

		connect(mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged), 
			mp_errorXAxis, QOverload<const QCPRange &>::of(&QCPAxis::setRange));
		
		connect(mp_errorXAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
			mp_plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::setRange));

		mp_mccErrorGraph = new QCPGraph(mp_errorXAxis, mp_errorYAxis);
	}
}

void BaseGraphUI::initMainLayout()
{
	mp_mainLayout = new QHBoxLayout(this);
	mp_mainLayout->setMargin(0);
	mp_mainLayout->setSpacing(3);
	setLayout(mp_mainLayout);
}

void BaseGraphUI::initRubberBand()
{
	mp_rubberBand = new QRubberBand(QRubberBand::Rectangle, this);
	mp_rubberBand->setBackgroundRole(QPalette::Light);
	mp_rubberBand->setAutoFillBackground(true);
}

void BaseGraphUI::updateRange(double x, double y, bool first)
{
	double xMin, xMax, yMin, yMax;
	xMin = m_xRange.lower;
	xMax = m_xRange.upper;
	yMin = m_yRange.lower;
	yMax = m_yRange.upper;

	QCPRange xRange;
	QCPRange yRange;
	if (first)
	{
		yRange.lower = y;
		yRange.upper = y + m_yRange.size();
		mp_plot->yAxis->setRange(yRange);
	}
	else
	{
		if (x > xMax)
		{
			xRange.upper = x;
			mp_plot->xAxis->setRange(xRange);
		}
		else if (y > yMax)
		{
			yRange.upper = y;
			mp_plot->yAxis->setRange(yRange);
		}
	}
}

void GraphTracerItem::setVisible(bool visible)
{
	GraphBaseItem::setVisible(visible);
	mp_tracer->setVisible(visible);
	mp_line->setVisible(visible);
	mp_text->setVisible(visible);
}

void GraphTracerItem::init(const QString &varName, QCustomPlot *customPlot, const QColor &color)
{
	GraphBaseItem::init(varName, customPlot, color);

	// tracer
	mp_tracer = new QCPItemTracer(customPlot);
	QPen tracerPen;
	tracerPen.setColor(QColor(255, 0, 0, 200));
	tracerPen.setStyle(Qt::DashLine);
	tracerPen.setWidth(1);
	mp_tracer->setPen(tracerPen);
	mp_tracer->setClipToAxisRect(true);
	mp_tracer->setBrush(mp_graph->brush());
	mp_tracer->setStyle(QCPItemTracer::tsCrosshair);

	// set tracer
	mp_tracer->position->setTypeX(QCPItemPosition::ptPlotCoords);
	mp_tracer->position->setTypeY(QCPItemPosition::ptPlotCoords);

	// line(arrow)
	mp_line = new QCPItemLine(customPlot);
	mp_line->setPen(mp_graph->pen());
	mp_line->setLayer("overlay");
	mp_line->setClipToAxisRect(true);
	mp_line->setHead(QCPLineEnding::esSpikeArrow);
	mp_line->end->setParentAnchor(mp_tracer->position);
	mp_line->start->setParentAnchor(mp_line->end);
	mp_line->start->setCoords(10, 0);	//偏移量，用于设置线元素的长度

	// text
	mp_text = new QCPItemText(customPlot);
	mp_text->setLayer("overlay");
	mp_text->setClipToAxisRect(true);
	mp_text->setPadding(QMargins(3, 4, 3, 4));
	//mp_text->setPen(mp_graph->pen());
	mp_text->position->setParentAnchor(mp_tracer->position);
	mp_text->setPositionAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	mp_text->position->setCoords(15, 0);
}

void GraphTracerItem::updateTracerAndText(double x, double y)
{
	if (mp_graph->visible())
	{
		mp_tracer->position->setCoords(x, y);
		int yInt = (int)y;
		int xInt = (int)x;
		QString text = QString("(0x%1, %2, 0x%3)").arg(xInt, 0, 16).arg(y).arg(yInt, 0, 16);
		mp_text->setText(text);
	}
}

void GraphRect::setVisible(bool visible)
{
	mp_upGraph->setVisible(visible);
	mp_downGraph->setVisible(visible);
}

void GraphRect::init(QCustomPlot *customPlot, const QColor &color)
{
	/*
		创建图形
		
	*/
	mp_upGraph = customPlot->addGraph();
	
	// 图层：https://blog.csdn.net/ghostrabbit/article/details/117003534
	mp_upGraph->setLayer("background");
	QPen graphPen(color);
	mp_upGraph->setPen(graphPen);
	mp_upGraph->setBrush(color);

	mp_downGraph = customPlot->addGraph();
	mp_downGraph->setLayer("background");
	mp_downGraph->setPen(graphPen);
	mp_downGraph->setBrush(color);

	m_xVector.reserve(1024);
	m_yUpVector.reserve(1024);
	m_yDownVector.reserve(1024);

	setVisible(false);
}

void GraphRect::addData(double x, double yUp, double yDown)
{
	mp_upGraph->addData(x, yUp);
	mp_downGraph->addData(x, yDown);

	m_xVector.append(x);
	m_yUpVector.append(yUp);
	m_yDownVector.append(yDown);
}

void GraphRect::setYData(double yUp, double yDown)
{
	for (int i = 0; i < m_yUpVector.size(); ++i)
	{
		m_yUpVector[i] = yUp;
	}
	for (int i = 0; i < m_yDownVector.size(); ++i)
	{
		m_yDownVector[i] = yDown;
	}

	mp_upGraph->setData(m_xVector, m_yUpVector);
	mp_downGraph->setData(m_xVector, m_yDownVector);
}

void GraphBaseItem::setVisible(bool visible)
{
	mp_graph->setVisible(visible);
}

void GraphBaseItem::init(const QString &name, QCustomPlot *customPlot, const QColor &color)
{
	m_name = name;

	/*
		创建图形
	*/
	mp_graph = customPlot->addGraph();
	QPen graphPen(color);
	mp_graph->setPen(graphPen);
	mp_graph->setName(m_name);
}

void GraphBaseItem::addData(double x, double y)
{
	mp_graph->addData(x, y);
}
