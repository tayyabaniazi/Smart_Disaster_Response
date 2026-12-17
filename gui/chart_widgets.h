#ifndef CHART_WIDGETS_H
#define CHART_WIDGETS_H

#include "../incident/scheduler.h"
#include <QWidget>
#include <vector>

class ScheduleGanttWidget : public QWidget {
public:
    explicit ScheduleGanttWidget(QWidget* parent = nullptr);
    void setScheduleResult(const ScheduleExecutionResult& result);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ScheduleExecutionResult result_;
};

class ExperimentComparisonChartWidget : public QWidget {
public:
    explicit ExperimentComparisonChartWidget(QWidget* parent = nullptr);
    void setExperimentReport(const ExperimentReport& report);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ExperimentReport report_;
};

#endif
