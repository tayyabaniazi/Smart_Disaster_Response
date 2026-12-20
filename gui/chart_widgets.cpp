#include "chart_widgets.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace {
QColor colorForPriority(Priority p) {
    switch (p) {
        case CRITICAL: return QColor("#EF4444");
        case HIGH: return QColor("#F59E0B");
        case MEDIUM: return QColor("#38BDB0");
        case LOW: return QColor("#3B82F6");
        default: return QColor("#64748B");
    }
}
}  // namespace

ScheduleGanttWidget::ScheduleGanttWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(185);
}

void ScheduleGanttWidget::setScheduleResult(const ScheduleExecutionResult& result) {
    result_ = result;
    update();
}

void ScheduleGanttWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor("#131D31"));
    p.setPen(QPen(QColor("#263752"), 1));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 10, 10);

    if (result_.steps.empty()) {
        p.setPen(QColor("#94A3B8"));
        p.drawText(rect(), Qt::AlignCenter, "Run a scheduling algorithm above to render execution timeline.");
        return;
    }

    const int leftMargin = 20;
    const int rightMargin = 20;
    const int topMargin = 38;
    const int barHeight = 46;
    const int widthAvail = std::max(100, width() - leftMargin - rightMargin);
    const int totalDur = std::max(1, result_.totalDuration);

    p.setPen(QColor("#E2E8F0"));
    QFont titleFont = p.font();
    titleFont.setBold(true);
    titleFont.setPointSize(10);
    p.setFont(titleFont);
    p.drawText(leftMargin, 24, QString::fromStdString(result_.algorithmName + " — Execution Timeline"));

    QFont normalFont = p.font();
    normalFont.setBold(false);
    normalFont.setPointSize(9);
    p.setFont(normalFont);

    for (size_t i = 0; i < result_.steps.size(); i++) {
        const auto& s = result_.steps[i];
        int x1 = leftMargin + static_cast<int>((static_cast<double>(s.startTime) / totalDur) * widthAvail);
        int x2 = leftMargin + static_cast<int>((static_cast<double>(s.completionTime) / totalDur) * widthAvail);
        int w = std::max(14, x2 - x1);

        QRect barRect(x1, topMargin, w - 2, barHeight);
        QColor fill = colorForPriority(s.priority);
        p.setBrush(fill);
        p.setPen(QPen(fill.lighter(125), 1));
        p.drawRoundedRect(barRect, 5, 5);

        p.setPen(Qt::white);
        QString label = "#" + QString::number(s.incidentId);
        if (w >= 46) {
            label += "\n" + QString::number(s.burstTime) + "s";
        }
        p.drawText(barRect, Qt::AlignCenter, label);

        // Time ticks
        if (i == 0 || i == result_.steps.size() - 1 || w >= 34) {
            p.setPen(QColor("#94A3B8"));
            p.drawText(x1 - 6, topMargin + barHeight + 18, QString::number(s.startTime));
        }
    }

    p.setPen(QColor("#94A3B8"));
    p.drawText(leftMargin + widthAvail - 18, topMargin + barHeight + 18, QString::number(totalDur) + "s");

    // Legend
    int lx = leftMargin;
    int ly = topMargin + barHeight + 42;
    struct LegItem { const char* name; QColor col; };
    LegItem leg[] = {
        {"Critical", QColor("#EF4444")},
        {"High", QColor("#F59E0B")},
        {"Medium", QColor("#38BDB0")},
        {"Low", QColor("#3B82F6")}
    };
    for (const auto& item : leg) {
        p.setBrush(item.col);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(lx, ly - 10, 12, 12, 3, 3);
        p.setPen(QColor("#CBD5E1"));
        p.drawText(lx + 18, ly, item.name);
        lx += 90;
    }
}

ExperimentComparisonChartWidget::ExperimentComparisonChartWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(290);
}

void ExperimentComparisonChartWidget::setExperimentReport(const ExperimentReport& report) {
    report_ = report;
    update();
}

void ExperimentComparisonChartWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor("#131D31"));
    p.setPen(QPen(QColor("#263752"), 1));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 10, 10);

    if (report_.points.empty()) {
        p.setPen(QColor("#94A3B8"));
        p.drawText(rect(), Qt::AlignCenter,
                   "Click 'Run X-vs-Y Performance Experiment' to benchmark FCFS, Priority, Round Robin, and SJF.");
        return;
    }

    const int left = 72;
    const int right = 28;
    const int top = 44;
    const int bottom = 58;
    const int plotW = std::max(120, width() - left - right);
    const int plotH = std::max(100, height() - top - bottom);

    // Title
    QFont titleF = p.font();
    titleF.setBold(true);
    titleF.setPointSize(10);
    p.setFont(titleF);
    p.setPen(QColor("#F1F5F9"));
    p.drawText(left, 26, "Performance Analysis: X = Incident Count vs Y = Average Waiting Time (s)");

    QFont axisF = p.font();
    axisF.setBold(false);
    axisF.setPointSize(9);
    p.setFont(axisF);

    double maxY = 1.0;
    int minX = report_.points.front().incidentCount;
    int maxX = report_.points.back().incidentCount;
    for (const auto& pt : report_.points) {
        maxY = std::max({maxY, pt.fcfsAvgWait, pt.priorityAvgWait, pt.rrAvgWait, pt.sjfAvgWait});
        minX = std::min(minX, pt.incidentCount);
        maxX = std::max(maxX, pt.incidentCount);
    }
    maxY = std::ceil(maxY * 1.15);
    if (maxX == minX) maxX = minX + 1;

    // Grid lines
    const int yTicks = 5;
    for (int i = 0; i <= yTicks; i++) {
        double val = (maxY * i) / yTicks;
        int y = top + plotH - static_cast<int>((static_cast<double>(i) / yTicks) * plotH);
        p.setPen(QPen(QColor("#22324D"), 1, Qt::DashLine));
        p.drawLine(left, y, left + plotW, y);
        p.setPen(QColor("#94A3B8"));
        p.drawText(8, y + 4, QString::number(val, 'f', 1));
    }

    // Axes
    p.setPen(QPen(QColor("#475569"), 1.5));
    p.drawLine(left, top, left, top + plotH);
    p.drawLine(left, top + plotH, left + plotW, top + plotH);

    auto mapX = [&](int xVal) -> double {
        return left + ((static_cast<double>(xVal - minX) / (maxX - minX)) * plotW);
    };
    auto mapY = [&](double yVal) -> double {
        return top + plotH - ((yVal / maxY) * plotH);
    };

    // X ticks
    for (const auto& pt : report_.points) {
        int x = static_cast<int>(mapX(pt.incidentCount));
        p.setPen(QColor("#94A3B8"));
        p.drawText(x - 10, top + plotH + 20, QString::number(pt.incidentCount));
    }
    p.setPen(QColor("#CBD5E1"));
    p.drawText(left + plotW / 2 - 60, height() - 12, "Number of Incidents (X)");

    struct SeriesSpec {
        QString name;
        QColor color;
        std::vector<double> values;
    };

    std::vector<SeriesSpec> series(4);
    series[0].name = "FCFS";
    series[0].color = QColor("#38BDF8");
    series[1].name = "Priority";
    series[1].color = QColor("#F59E0B");
    series[2].name = "Round Robin";
    series[2].color = QColor("#A855F7");
    series[3].name = "SJF";
    series[3].color = QColor("#10B981");

    for (const auto& pt : report_.points) {
        series[0].values.push_back(pt.fcfsAvgWait);
        series[1].values.push_back(pt.priorityAvgWait);
        series[2].values.push_back(pt.rrAvgWait);
        series[3].values.push_back(pt.sjfAvgWait);
    }

    for (const auto& s : series) {
        QPainterPath path;
        for (size_t i = 0; i < report_.points.size(); i++) {
            QPointF qpt(mapX(report_.points[i].incidentCount), mapY(s.values[i]));
            if (i == 0) path.moveTo(qpt);
            else path.lineTo(qpt);
        }
        p.setPen(QPen(s.color, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);

        p.setBrush(s.color);
        for (size_t i = 0; i < report_.points.size(); i++) {
            QPointF qpt(mapX(report_.points[i].incidentCount), mapY(s.values[i]));
            p.drawEllipse(qpt, 4.0, 4.0);
        }
    }

    // Legend top-right
    int lx = width() - 360;
    int ly = 24;
    for (const auto& s : series) {
        p.setBrush(s.color);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(lx, ly - 9, 12, 12, 3, 3);
        p.setPen(QColor("#E2E8F0"));
        p.drawText(lx + 16, ly, s.name);
        lx += 86;
    }
}
