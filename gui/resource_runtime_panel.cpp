#include "resource_runtime_panel.h"
#include "../common/communication/fifo_protocol.h"
#include "../notifications/notification_center.h"
#include <QtWidgets>
#include <cmath>

namespace {
const char *kCsv = "data/resource_experiment.csv";

QTableWidget *makeTable(QStringList columns) {
    auto t = new QTableWidget(0, columns.size());
    t->setHorizontalHeaderLabels(columns);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setAlternatingRowColors(true);
    return t;
}

void appendRow(QTableWidget *t, QStringList cells, bool top = false) {
    int r = top ? 0 : t->rowCount();
    t->insertRow(r);
    for (int c = 0; c < cells.size(); ++c) t->setItem(r, c, new QTableWidgetItem(cells[c]));
}

QString programPath(const char *name) {
    return QCoreApplication::applicationDirPath() + "/" + name;
}

// Database categories -> the runtime's resource names, which are also the
// names Fleet uses in its estimates (water, food, medical).
QString runtimeName(const relief::Stock &s) {
    QString key = (s.category.trimmed().isEmpty() ? s.name : s.category).trimmed().toLower();
    if (key.contains("water")) return "water";
    if (key.contains("food") || key.contains("ration")) return "food";
    if (key.contains("medic") || key.contains("first aid")) return "medical";
    key.replace(QRegularExpression("\\s+"), "_");
    return key;
}
} // namespace

// ============================================================ runtime panel

ResourceRuntimePanel::ResourceRuntimePanel(QWidget *parent) : QWidget(parent) {
    auto root = new QVBoxLayout(this);
    banner_ = new QLabel;
    banner_->setAlignment(Qt::AlignCenter);
    root->addWidget(banner_);
    state_ = new QLabel;
    state_->setWordWrap(true);
    state_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    state_->setStyleSheet("color:#b9ccdf; padding:6px;");
    root->addWidget(state_);

    auto bar = new QHBoxLayout;
    startBtn_ = new QPushButton("Start Resource Manager");
    stopBtn_ = new QPushButton("Stop");
    statusBtn_ = new QPushButton("Refresh status");
    emergencyBtn_ = new QPushButton("Activate Coordinated Emergency Mode");
    emergencyBtn_->setStyleSheet("background:#b91c1c; color:white; font-weight:600; padding:6px 12px;");
    normalBtn_ = new QPushButton("End emergency");
    for (auto b : {startBtn_, stopBtn_, statusBtn_, emergencyBtn_, normalBtn_}) bar->addWidget(b);
    bar->addStretch();
    root->addLayout(bar);

    auto split = new QSplitter(Qt::Vertical);
    auto top = new QSplitter(Qt::Horizontal);
    threads_ = makeTable({"Thread", "Scheduling (from the kernel)", "Created with"});
    stock_ = makeTable({"Resource", "Free", "Minimum", "Reserved for Critical"});
    top->addWidget(threads_);
    top->addWidget(stock_);
    split->addWidget(top);
    events_ = makeTable({"Time", "Event", "Details"});
    split->addWidget(events_);
    split->setStretchFactor(1, 2);
    root->addWidget(split, 1);
    root->addWidget(new QLabel(
        "The resource_manager process runs Banker's check for every request in a forked allocation_worker, "
        "reads Fleet's " RESOURCE_DISPATCH_FIFO_PATH " and answers Incident on " RESOURCE_STATUS_FIFO_PATH
        ". Emergency mode sends SIGUSR2 to its whole process group with killpg()."));

    connect(startBtn_, &QPushButton::clicked, this, [this] { startManager(); });
    connect(stopBtn_, &QPushButton::clicked, this, [this] { stopManager(); });
    connect(statusBtn_, &QPushButton::clicked, this, [this] { process_.send("STATUS"); });
    connect(emergencyBtn_, &QPushButton::clicked, this, [this] {
        if (!process_.activateEmergency())
            QMessageBox::warning(this, "Coordinated Emergency Mode", "The Resource Manager is not running.");
        else
            addEvent("GUI", QString("killpg(%1, SIGUSR2) sent to the module process group").arg(process_.processGroup()));
    });
    connect(normalBtn_, &QPushButton::clicked, this, [this] { process_.send("EMERGENCY off"); });

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, [this] { onTick(); });
    timer_->start(1000);
    process_.setFifoPaths({RESOURCE_DISPATCH_FIFO_PATH, RESOURCE_STATUS_FIFO_PATH});
    setEmergency(false);
    updateState();
}

ResourceRuntimePanel::~ResourceRuntimePanel() { stopManager(); }

bool ResourceRuntimePanel::startManager() {
    if (process_.running()) return true;
    std::string error;
    if (!process_.start(programPath("resource_manager").toStdString(), {"--machine"}, error)) {
        addEvent("ERROR", QString::fromStdString(error));
        updateState();
        return false;
    }
    delete notifier_;
    notifier_ = new QSocketNotifier(process_.eventFd(), QSocketNotifier::Read, this);
    connect(notifier_, &QSocketNotifier::activated, this, [this] { onEvents(); });
    threads_->setRowCount(0);
    lastSnapshot_.clear();
    addEvent("GUI", QString("fork + exec resource_manager: pid %1, new process group %2")
                        .arg(process_.pid())
                        .arg(process_.processGroup()));
    updateState();
    return true;
}

void ResourceRuntimePanel::stopManager() {
    if (!process_.running()) return;
    delete notifier_;
    notifier_ = nullptr;
    process_.stop();
    addEvent("GUI", "Resource Manager stopped: " + QString::fromStdString(process_.exitDescription()));
    setEmergency(false);
    updateState();
}

void ResourceRuntimePanel::syncSnapshot(const relief::Snapshot &data) {
    QMap<QString, std::array<int, 3>> stock;  // free, minimum, essential
    for (const auto &s : data.stock) {
        if (!s.active) continue;
        auto &v = stock[runtimeName(s)];
        v[0] += s.available();
        v[1] += s.minimum;
    }
    QStringList lines;
    for (auto it = stock.begin(); it != stock.end(); ++it) {
        bool essential = it.key() == "water" || it.key() == "food" || it.key() == "medical";
        lines << QString("STOCK %1 %2 %3 %4").arg(it.key()).arg(it.value()[0]).arg(it.value()[1]).arg(essential);
    }
    for (const auto &s : data.shelters) {
        QString id = s.id;
        id.replace(QRegularExpression("\\s+"), "_");
        int capacity = s.mode == "Open" ? s.capacity : s.occupied;  // closed: no free places
        lines << QString("SHELTER %1 %2 %3").arg(id).arg(capacity).arg(s.occupied);
    }
    QString snapshot = lines.join('\n');
    if (snapshot == lastSnapshot_ || !process_.running()) return;
    for (const auto &line : lines) process_.send(line.toStdString());
    lastSnapshot_ = snapshot;
    process_.send("STATUS");
}

void ResourceRuntimePanel::onEvents() {
    bool statusStarted = false;
    for (const auto &e : process_.readEvents()) {
        QString kind = QString::fromStdString(e.kind), text = QString::fromStdString(e.text);
        if (kind == "STATUS" && text.startsWith("pid ")) {
            threads_->setRowCount(0);
            stock_->setRowCount(0);
            statusStarted = true;
            state_->setText("Resource Manager running. " + text);
            continue;
        }
        if (kind == "STATUS" || kind == "SHELTER") continue;
        if (kind == "THREAD") {
            // "allocation-update #0: SCHED_BATCH priority 0 [attribute]"
            QRegularExpression re("^(.*?): (.*?) \\[(.*)\\]$");
            auto m = re.match(text);
            if (m.hasMatch()) appendRow(threads_, {m.captured(1), m.captured(2), m.captured(3)});
            continue;
        }
        if (kind == "STOCK") {
            // "water 200 free, minimum 40, reserved 60"
            QRegularExpression re("^(\\S+) (\\d+) free, minimum (\\d+)(?:, reserved (\\d+))?");
            auto m = re.match(text);
            if (m.hasMatch())
                appendRow(stock_, {m.captured(1), m.captured(2), m.captured(3), m.captured(4).isEmpty() ? "0" : m.captured(4)});
            continue;
        }
        addEvent(kind, text);
        if (kind == "EMERGENCY") setEmergency(text.contains(" ON"));
        if (kind == "ALERT" || kind == "SHORTAGE" || kind == "SHELTER_LIMIT" || kind == "UNAVAILABLE")
            NotificationCenter::instance().pushNotification(
                "rm_" + e.kind + "_" + e.text, kind == "ALERT" ? "Medium" : "High", "RESOURCE",
                "Resource Manager: " + e.kind, e.text, "ALL", 0);
        if (kind == "ALLOCATED" || kind == "RELEASED" || kind == "UNAVAILABLE" || kind == "DEFERRED" ||
            kind == "EMERGENCY")
            process_.send("STATUS");  // refresh the stock table
    }
    (void)statusStarted;
    if (process_.checkExited()) onTick();
}

void ResourceRuntimePanel::onTick() {
    if (process_.checkExited()) {
        delete notifier_;
        notifier_ = nullptr;
        QString why = QString::fromStdString(process_.exitDescription());
        addEvent("ERROR", "Resource Manager process ended: " + why + " (reaped with waitpid, FIFOs removed)");
        NotificationCenter::instance().pushNotification("rm_died_" + process_.exitDescription(), "High", "RESOURCE",
                                                        "Resource Manager stopped", why.toStdString(), "ALL", 0);
        setEmergency(false);
    }
    if (process_.running() && ++ticks_ % 5 == 0) process_.send("STATUS");
    updateState();
}

void ResourceRuntimePanel::addEvent(const QString &kind, const QString &text) {
    appendRow(events_, {QTime::currentTime().toString("HH:mm:ss"), kind, text}, true);
    auto colour = kind == "ALLOCATED" || kind == "RELEASED" ? "#5eead4"
                  : kind == "ERROR" || kind == "UNAVAILABLE" || kind == "SHORTAGE" ? "#fb8686"
                  : kind == "ALERT" || kind == "DEFERRED" || kind == "EMERGENCY" ? "#fbbf24"
                                                                                  : "#b9ccdf";
    events_->item(0, 1)->setForeground(QColor(colour));
    while (events_->rowCount() > 500) events_->removeRow(events_->rowCount() - 1);
}

void ResourceRuntimePanel::setEmergency(bool on) {
    emergency_ = on;
    banner_->setText(on ? "COORDINATED EMERGENCY MODE ACTIVE: essential supplies reserved for Critical incidents"
                        : "Normal operation");
    banner_->setStyleSheet(on ? "background:#7f1d1d; color:white; font-weight:700; padding:8px; border-radius:6px;"
                              : "background:#0f2a1f; color:#5eead4; font-weight:600; padding:8px; border-radius:6px;");
}

void ResourceRuntimePanel::updateState() {
    bool up = process_.running();
    startBtn_->setEnabled(!up);
    stopBtn_->setEnabled(up);
    statusBtn_->setEnabled(up);
    emergencyBtn_->setEnabled(up);
    normalBtn_->setEnabled(up && emergency_);
    if (!up)
        state_->setText(process_.exitDescription().empty()
                            ? "Resource Manager is not running."
                            : "Resource Manager is not running (last run " +
                                  QString::fromStdString(process_.exitDescription()) + ").");
}

// ============================================================ experiment

ResourceExperimentChart::ResourceExperimentChart(QWidget *parent) : QWidget(parent) { setMinimumHeight(280); }

void ResourceExperimentChart::setPoints(const QVector<ResourceExperimentPoint> &points) {
    points_ = points;
    update();
}

// Log-scale y axis: the three series differ by up to 1000x.
void ResourceExperimentChart::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#0b1525"));
    const QRectF area(70, 20, width() - 200, height() - 70);
    p.setPen(QColor("#b9ccdf"));
    if (points_.isEmpty()) {
        p.drawText(rect(), Qt::AlignCenter, "No results yet. Press Run experiment.");
        return;
    }
    double lo = 1e9, hi = 0;
    int maxN = 1;
    for (auto &pt : points_) {
        for (double v : {pt.bankerMs, pt.graphMs, pt.runtimeMs})
            if (v > 0) lo = std::min(lo, v), hi = std::max(hi, v);
        maxN = std::max(maxN, pt.requests);
    }
    double y0 = std::floor(std::log10(lo)), y1 = std::ceil(std::log10(hi));
    if (y1 <= y0) y1 = y0 + 1;
    auto X = [&](int n) { return area.left() + area.width() * n / maxN; };
    auto Y = [&](double v) { return area.bottom() - area.height() * (std::log10(v) - y0) / (y1 - y0); };

    p.setPen(QColor("#334155"));
    for (int e = int(y0); e <= int(y1); ++e) {
        p.drawLine(QPointF(area.left(), Y(std::pow(10, e))), QPointF(area.right(), Y(std::pow(10, e))));
        p.drawText(QRectF(0, Y(std::pow(10, e)) - 8, 64, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(std::pow(10, e), 'g', 4) + " ms");
    }
    for (auto &pt : points_) {
        p.drawText(QRectF(X(pt.requests) - 20, area.bottom() + 4, 40, 16), Qt::AlignCenter, QString::number(pt.requests));
    }
    p.setPen(QColor("#b9ccdf"));
    p.drawText(QRectF(area.left(), area.bottom() + 24, area.width(), 18), Qt::AlignCenter,
               "Number of resource requests (X)   -   allocation processing time, log scale (Y)");

    struct Series {
        const char *name;
        QColor colour;
        double ResourceExperimentPoint::*field;
    } series[] = {{"A: Banker's algorithm", QColor("#f59e0b"), &ResourceExperimentPoint::bankerMs},
                  {"B: Allocation graph", QColor("#5eead4"), &ResourceExperimentPoint::graphMs},
                  {"Runtime with workers", QColor("#a78bfa"), &ResourceExperimentPoint::runtimeMs}};
    int legend = 0;
    for (auto &s : series) {
        QPolygonF line;
        for (auto &pt : points_)
            if (pt.*s.field > 0) line << QPointF(X(pt.requests), Y(pt.*s.field));
        if (line.isEmpty()) continue;
        p.setPen(QPen(s.colour, 2));
        p.drawPolyline(line);
        for (auto &q : line) p.drawEllipse(q, 3, 3);
        p.drawText(QPointF(area.right() + 14, area.top() + 14 + 20 * legend++), s.name);
    }
}

ResourceExperimentPanel::ResourceExperimentPanel(QWidget *parent) : QWidget(parent) {
    auto root = new QVBoxLayout(this);
    auto bar = new QHBoxLayout;
    runBtn_ = new QPushButton("Run experiment");
    status_ = new QLabel;
    status_->setWordWrap(true);
    bar->addWidget(runBtn_);
    bar->addWidget(status_, 1);
    root->addLayout(bar);
    chart_ = new ResourceExperimentChart;
    root->addWidget(chart_, 2);
    table_ = makeTable({"Requests (X)", "A: Banker ms", "B: Graph ms", "Runtime with workers ms"});
    root->addWidget(table_, 1);
    root->addWidget(new QLabel(
        "A = Banker's safety check for each of the N requests. B = one resource-allocation-graph detection "
        "over all N waiting requests. Runtime = the N requests through resource_manager's threads, each in a "
        "forked allocation_worker, at most 3 at a time. Same random workload (fixed seed) for every N."));
    connect(runBtn_, &QPushButton::clicked, this, [this] { run(); });
    load();
}

void ResourceExperimentPanel::run() {
    if (process_) return;
    process_ = new QProcess(this);
    runBtn_->setEnabled(false);
    status_->setText("Running resource_manager --experiment ... (a few seconds)");
    connect(process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        QString err = QString::fromLocal8Bit(process_->readAllStandardError());
        process_->deleteLater();
        process_ = nullptr;
        runBtn_->setEnabled(true);
        if (code != 0) status_->setText("Experiment failed: " + err);
        else load();
    });
    process_->start(programPath("resource_manager"), {"--experiment", "--out", kCsv});
}

void ResourceExperimentPanel::load() {
    QFile file(kCsv);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        status_->setText("No results yet. Press Run experiment.");
        return;
    }
    QVector<ResourceExperimentPoint> points;
    QTextStream in(&file);
    in.readLine();  // header
    while (!in.atEnd()) {
        auto cells = in.readLine().split(',');
        if (cells.size() < 4) continue;
        points.push_back({cells[0].toInt(), cells[1].toDouble(), cells[2].toDouble(), cells[3].toDouble()});
    }
    table_->setRowCount(0);
    for (auto &pt : points)
        appendRow(table_, {QString::number(pt.requests), QString::number(pt.bankerMs, 'f', 3),
                           QString::number(pt.graphMs, 'f', 3), QString::number(pt.runtimeMs, 'f', 1)});
    chart_->setPoints(points);
    status_->setText(QString("Results from %1, %2").arg(kCsv, QFileInfo(file).lastModified().toString("yyyy-MM-dd HH:mm")));
}
