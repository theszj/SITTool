#pragma once

#include <QWidget>
#include <QVector>
#include <QPushButton>
#include <QList>
#include <QMouseEvent>
#include <QHBoxLayout>

#include "../../SITToolTools.h"
#include "data/GraphDataManager.h"

class CustomPlotWG;


class GraphBaseItem
{
public:
	QString m_name;	// 变量名称
	
	// 图形
	QCPGraph *mp_graph;
	
	virtual void setVisible(bool visible);
	virtual void init(const QString &name, QCustomPlot *customPlot, const QColor &color);
	virtual void addData(double x, double y);
	double getYValue(double x) { return mp_graph->data()->findBegin(x)->value; }
};

class GraphTracerItem : public GraphBaseItem
{
public:
	// tracer, line, text
	QCPItemTracer *mp_tracer;
	QCPItemLine *mp_line;
	QCPItemText *mp_text;

	virtual void setVisible(bool visible);
	virtual void init(const QString &varName, QCustomPlot *customPlot, const QColor &color);

	void updateTracerAndText(double x, double y);
};

class GraphRect
{
public:
	// 由两条曲线构成
	QCPGraph *mp_upGraph;
	QCPGraph *mp_downGraph;

	QVector<double> m_xVector;
	QVector<double> m_yUpVector;
	QVector<double> m_yDownVector;

	void setVisible(bool visible);

	void init(QCustomPlot *customPlot, const QColor &color);
	void addData(double x, double yUp, double yDown);

	void setYData(double yUp, double yDown);
};

/*
	画图的Base界面UI: 普通绘图、多变量绘图
*/
class BaseGraphUI : public QWidget
{
	Q_OBJECT

public:
	enum GraphType
	{
		//单变量  多变量      位图		多通道比较图(多一个误差图)
		OneGraph, MultiGraph, BitGraph, MCCGraph
	};

public:
	/*
		varNameList: elf(var name list), icd(signalId list)
	*/
	BaseGraphUI(int id, const QString &graphName, const QList<QString> &varNameList, const GraphType &graphType = OneGraph, QWidget *parent = 0);
	~BaseGraphUI();

	void setPacketName(const QString &packetName) { m_packetName = packetName; }
	QString getPacketName() { return m_packetName; }
	void setMessageIdInt(unsigned int messageIdInt) { m_messageIdInt = messageIdInt; }
	unsigned int getMessageIdInt() { return m_messageIdInt; }
	void setTBIndex(unsigned int tbIndex) { m_tbIndex = tbIndex; }
	unsigned int getTBIndex() { return m_tbIndex; }
	
	void setGraphTitle(const QString &titleText) { mp_graphTitle->setText(titleText); }
	void setGraphVisible(bool visible);
	const QList<QString> getVarNameList() { return m_varNameList; }
	int getId() { return m_id; }
	QString getGraphName() { return m_graphName; }
	GraphType getGraphType() { return m_graphType; }

	CustomPlotWG *getPlot() { return mp_plot; }


	QList<GraphTracerItem> m_graphItemList;

	/* D5：清空本图全部曲线数据并重置时间轴/坐标范围（不删除图控件） */
	void clearGraphData();

public slots:

	void slotAddPoint(const double x, const double y, bool isExcept = false);	// OneGraph
	// MultiGraph, MCCGraph
	void slotAddPoints(const double x, const double y, int itemNum);
	void slotReplot(); // 绘制图像

	void slotButtonClicked();	// 关闭按钮

	void slotAddPointForHistory(const VarData &varData);
	void slotAppPointsForHistory(const QList<VarData> &varDataList);

	void slotMouseDoubleClickedEvent(QMouseEvent *event);
	void slotMousePressEvent(QMouseEvent *event);
	void slotMouseReleaseEvent(QMouseEvent *event);
	void slotMouseMoveEvent(QMouseEvent *event);
	void slotXValueMouseMove(int id, double xValue);

	void slotXAxisRangeChanged(const QCPRange &range);
	void slotXAxisRangeChanged(int id, const QCPRange &range);

	void slotYAxisRangeChanged(const QCPRange &range);
	void slotYAxisRangeChanged(int id, const QCPRange &range);

signals:
	void signalMouseMove(int id, double xValue);
	void signalXAxisRangeChanged(int id, const QCPRange &range);
	void signalYAxisRangeChanged(int id, const QCPRange &range);

	void signalGraphDoubleClicked(int id);

	void signalGraphCloseButtonClicked(int id);

// protected:
// 	void mousePressEvent(QMouseEvent *event) override;
// 	void mouseMoveEvent(QMouseEvent *event) override;

private:

	void initUI();
	void initConnects();
		
	int m_id;
	
	// 针对ICD
	QString m_packetName;	// 包名称
	unsigned int m_messageIdInt = 0;	// 消息Id
	unsigned int m_tbIndex = 0;	// tb 索引

	// 基本信息
	QString m_graphName;
	GraphType m_graphType; // OneGraph, MultiGraph, BitGraph, MCCGraph

	// elf: varname, icd: signalId
	QList<QString> m_varNameList;
	QCPAxis *mp_errorXAxis = nullptr;
	QCPAxis *mp_errorYAxis = nullptr;
	QCPGraph *mp_mccErrorGraph = nullptr; // 多通道变量比较图(误差图)

	// 绘制矩形信息
	QList<GraphRect> m_graphRectList;		
	bool m_hasPrePoint = false;	// 是否有前一个点
	double m_preXValue = 0;		// 前一个点x值
	bool m_preIsExcept = false;	// 前一个点，是否是异常的

	QColor m_rectColor = QColor("#20ed1941");

	// CustomPlotWG(支持缩放的绘图控件)
	CustomPlotWG *mp_plot = nullptr;
	QCPTextElement *mp_graphTitle;
	void initPlot();
	void initGraphs();

	// QHBoxLayout
	QHBoxLayout *mp_mainLayout;
	void initMainLayout();

	// 鼠标左键缩放
	QPoint m_originPos;
	QRubberBand *mp_rubberBand;
	void initRubberBand();

	// value的Text
	QLabel *mp_valueLabel;

	// 随数据设置界限
	QCPRange m_xRange;
	QCPRange m_yRange;
	bool m_isFirst = true;
	void updateRange(double x, double y, bool first);

	//关闭按钮
	QPushButton *mp_closePlotButton = nullptr;
};
