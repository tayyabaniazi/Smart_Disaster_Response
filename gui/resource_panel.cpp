#include "resource_panel.h"
#include "resource_runtime_panel.h"
#include "../coordination/agency_coordinator.h"
#include "../fleet/dispatch_manager.h"
#include "../incident/incident.h"
#include "../security/auth_manager.h"
#include <QtWidgets>
#include <cmath>
using namespace relief;
namespace {
QString n(qlonglong x) { return QString::number(x); }
QString str(const std::string &x) { return QString::fromStdString(x); }
QLabel *label(QString text = {}) {
    auto l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setStyleSheet("color:#b9ccdf; padding:6px;");
    return l;
}
QTableWidget *table(QStringList columns) {
    auto t = new QTableWidget(0, columns.size());
    t->setHorizontalHeaderLabels(columns);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->hide();
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setAlternatingRowColors(true);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    return t;
}
void row(QTableWidget *t, QStringList fields) {
    int i = t->rowCount();
    t->insertRow(i);
    for (int j = 0; j < fields.size(); j++) {
        auto cell = new QTableWidgetItem(fields[j]);
        cell->setToolTip(fields[j].toHtmlEscaped());
        t->setItem(i, j, cell);
    }
}
QString selected(QTableWidget *t) {
    auto c = t->item(t->currentRow(), 0);
    if (!c || t->isRowHidden(t->currentRow()))
        throw std::runtime_error("Select a row first.");
    return c->text();
}
QSpinBox *spin(int value, int min = 0) {
    auto b = new QSpinBox;
    b->setRange(min, INT_MAX);
    b->setValue(value);
    return b;
}
struct Form : QDialog {
    QFormLayout *fields = new QFormLayout;
    QVBoxLayout *body = new QVBoxLayout(this);
    Form(QWidget *parent, QString title) : QDialog(parent) {
        setWindowTitle(title);
        setMinimumWidth(430);
        body->addLayout(fields);
    }
    QLineEdit *line(QString name, QString value = {}) {
        auto e = new QLineEdit(value);
        e->setObjectName(name);
        fields->addRow(name, e);
        return e;
    }
    QSpinBox *number(QString name, int value, int min = 0) {
        auto b = spin(value, min);
        b->setObjectName(name);
        fields->addRow(name, b);
        return b;
    }
    bool run(std::function<void()> apply) {
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        body->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, [this, apply] {
            try {
                apply();
                accept();
            } catch (const std::exception &e) {
                QMessageBox::warning(this, "Check entry", e.what());
            }
        });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        return exec() == Accepted;
    }
};
} // namespace
ResourcePanel::ResourcePanel(FleetDispatchManager &f, std::function<void()> changed)
    : fleet_(f), changed_(changed) {
    setStyleSheet(
        "QTabWidget::pane{border:1px solid "
        "#263754;background:#111a2e;}QTabBar::tab{background:#192740;color:#bacce1;padding:10px "
        "12px;}QTabBar::tab:selected{background:#0f766e;color:white;}QPushButton{background:#225377;"
        "color:white;font-weight:600;border-radius:5px;padding:7px "
        "12px;}QPushButton:hover{background:#0d9488;}QPushButton:disabled{background:#1c2c42;color:#"
        "8595aa;}");
    auto root = new QVBoxLayout(this);
    auto top = new QHBoxLayout;
    root->addLayout(top);
    auto cards = new QHBoxLayout;
    root->insertLayout(0, cards);
    const QStringList headings{"AVAILABLE UNITS", "STOCK WARNINGS", "SHELTERS", "OPEN PLACES"};
    const QStringList accents{"#5eead4", "#fbbf24", "#7dd3fc", "#a5b4fc"};
    for (int i = 0; i < headings.size(); ++i) {
        auto card = new QFrame;
        card->setStyleSheet("QFrame{background:#16253c;border-radius:8px;}");
        auto layout = new QVBoxLayout(card);
        layout->setContentsMargins(14, 10, 14, 10);
        layout->setSpacing(3);
        auto heading = label(headings[i]);
        heading->setStyleSheet("font-size:11px;color:#a9bfd5;font-weight:600;");
        layout->addWidget(heading);
        auto value = label();
        value->setStyleSheet("font-size:25px;font-weight:bold;color:" + accents[i] + ";");
        counters_ << value;
        layout->addWidget(value);
        auto caption = label();
        caption->setStyleSheet("color:#c0cee0;font-size:12px;");
        captions_ << caption;
        layout->addWidget(caption);
        cards->addWidget(card, 1);
    }
    overview_ = label();
    overview_->setStyleSheet("color:#b9ccdf;font-weight:600;padding:5px;");
    top->addWidget(overview_, 1);
    tabs_ = new QTabWidget;
    root->addWidget(tabs_, 1);
    auto button = [&](QHBoxLayout *bar, QString title, const char *key, std::function<void()> call) {
        auto b = new QPushButton(title);
        bar->addWidget(b);
        buttons_.append({b, key});
        connect(b, &QPushButton::clicked, this, [this, call] {
            try {
                call();
            } catch (const std::exception &e) {
                QMessageBox::warning(this, "Resource management", e.what());
            }
        });
    };
    button(top, "Refresh", "view_dashboard", [this] {
        Manager::refreshAlerts();
        changed_();
    });
    auto page = [&](QString title) {
        auto w = new QWidget;
        tabs_->addTab(w, title);
        return new QVBoxLayout(w);
    };
    auto tools = [](QVBoxLayout *box) {
        auto bar = new QHBoxLayout;
        box->addLayout(bar);
        return bar;
    };
    auto box = page("Inventory");
    auto bar = tools(box);
    search_ = new QLineEdit;
    search_->setPlaceholderText("Search stock, category, depot or agency");
    bar->addWidget(search_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
    button(bar, "Add resource", "manage_stock", [this] { editSite(false, false); });
    button(bar, "Edit / adjust stock", "manage_stock", [this] { editSite(false, true); });
    stock_ = table({"ID", "Resource", "Available", "Held", "Total", "Unit", "Stock status", "Minimum",
                    "Expiry", "Category", "Depot", "Agency", "Description"});
    box->addWidget(stock_);
    box = page("Shelters");
    bar = tools(box);
    button(bar, "Add shelter", "manage_shelters", [this] { editSite(true, false); });
    button(bar, "Edit shelter", "manage_shelters", [this] { editSite(true, true); });
    button(bar, "Manage occupancy", "manage_shelters", [this] { move(); });
    button(bar, "Request supplies", "request_supplies", [this] { request(); });
    bar->addStretch();
    shelters_ = table({"ID", "Shelter", "Status", "Open places", "Present", "Capacity", "Supplies held",
                       "Pending units", "Limit", "Agency", "Address", "Contact", "Type", "Facilities"});
    box->addWidget(shelters_);
    box = page("Requests");
    bar = tools(box);
    button(bar, "New request", "request_supplies", [this] { request(); });
    auto decision = [&](QString title, const char *key, QString action) {
        button(bar, title, key, [this, action] {
            int id = selected(requests_).toInt();
            Manager::change(id, action);
            changed_();
        });
    };
    decision("Approve", "approve_supplies", "Approved");
    decision("Reject", "approve_supplies", "Rejected");
    decision("Cancel request", "request_supplies", "Cancelled");
    decision("Return stock", "manage_stock", "Released");
    bar->addStretch();
    requests_ = table({"ID", "Shelter", "Incident", "Status", "Delivery", "Vehicle", "Request / claim",
                       "Requester", "Destination"});
    box->addWidget(requests_);
    review_ = label();
    auto details = new QScrollArea;
    details->setWidgetResizable(true);
    details->setWidget(review_);
    details->setFrameShape(QFrame::NoFrame);
    details->setFixedHeight(90);
    box->addWidget(details);
    connect(requests_, &QTableWidget::itemSelectionChanged, this, [this] { review(); });
    bar = tools(box);
    button(bar, "Dispatch via Fleet", "dispatch_vehicle", [this] {
        Manager::dispatch(selected(requests_).toInt(), fleet_);
        changed_();
    });
    decision("Confirm receipt", "receive_supplies", "Delivered");
    bar->addWidget(label("Dispatch requires an approved incident request."), 1);
    box = page("Banker’s algorithm");
    safety_ = label();
    box->addWidget(safety_);
    matrix_ = table({"Shelter", "Resource", "Available", "Maximum", "Allocated", "Need", "Pending",
                     "Proposed result"});
    box->addWidget(matrix_);
    box->addWidget(label("Need = maximum − allocated. Proposals simulate each pending request "
                         "separately. Approve on the Requests tab."));
    box = page("Allocation graph");
    bar = tools(box);
    bar->addWidget(label("Circle = shelter    Square = stock    Amber → request    Teal → allocation"),
                   1);
    button(bar, "−", "view_dashboard", [this] { graph_->scale(.8, .8); });
    button(bar, "+", "view_dashboard", [this] { graph_->scale(1.25, 1.25); });
    button(bar, "Fit", "view_dashboard",
           [this] { graph_->fitInView(graph_->sceneRect(), Qt::KeepAspectRatio); });
    graph_ = new QGraphicsView(new QGraphicsScene(this));
    graph_->setRenderHint(QPainter::Antialiasing);
    graph_->setBackgroundBrush(QColor("#0b1525"));
    graph_->setDragMode(QGraphicsView::ScrollHandDrag);
    box->addWidget(graph_, 1);
    selection_ = label();
    box->addWidget(selection_);
    graphStatus_ = label();
    box->addWidget(graphStatus_);
    connect(graph_->scene(), &QGraphicsScene::selectionChanged, this, [this] {
        auto list = graph_->scene()->selectedItems();
        selection_->setText(list.empty() ? "Select a node to inspect its connections."
                                         : list.first()->data(0).toString());
    });
    box = page("Alerts && reports");
    alerts_ = table({"ID", "Resource", "Warning", "Available", "Minimum", "Expiry", "Agency"});
    box->addWidget(alerts_);
    box->addWidget(label("Breakdown by category, depot and unit"));
    report_ = table({"Category", "Depot", "Unit", "Available", "Held", "Total"});
    box->addWidget(report_);
    box = page("History");
    history_ = table({"UTC", "Operator", "Agency", "Action", "Record", "Details", "Incident"});
    box->addWidget(history_);
    // Module 3 OS runtime (separate resource_manager process) and M6 experiment.
    runtime_ = new ResourceRuntimePanel;
    tabs_->addTab(runtime_, "Runtime (OS)");
    tabs_->addTab(new ResourceExperimentPanel, "Experiment");
}
void ResourcePanel::editSite(bool shelter, bool edit) {
    auto id = edit ? selected(shelter ? shelters_ : stock_) : QString();
    auto s = data_.shelters.value(id);
    auto a = data_.stock.value(id);
    Site &site = shelter ? static_cast<Site &>(s) : static_cast<Site &>(a);
    Form form(this, shelter ? "Shelter details" : "Resource details");
    auto code = form.line("ID", site.id);
    code->setReadOnly(edit);
    auto title = form.line("Name", site.name);
    auto agency = new QComboBox;
    for (auto &ag : AgencyCoordinator::instance().listAgencies())
        if (ag.active && AuthManager::instance().canAccessAgencyRecord(ag.agencyId))
            agency->addItem(str(ag.agencyId));
    agency->setCurrentText(edit ? site.agency : str(AuthManager::instance().currentUser().agencyId));
    agency->setEnabled(!edit);
    form.fields->addRow("Agency", agency);
    auto location = form.line(shelter ? "Address" : "Storage location", site.location);
    auto lat = form.line("Latitude", site.lat);
    lat->setPlaceholderText("Optional • verified coordinates only");
    auto lon = form.line("Longitude", site.lon);
    auto saveSite = [&] {
        site = {code->text().trimmed(),     title->text().trimmed(), agency->currentText(),
                location->text().trimmed(), lat->text().trimmed(),   lon->text().trimmed()};
    };
    bool saved;
    if (shelter) {
        auto type = form.line("Type", s.type);
        auto facilities = form.line("Facilities", s.facilities);
        auto contact = form.line("Contact", s.contact);
        auto capacity = form.number("Capacity", s.capacity, 1);
        auto occupied = form.number("Present", s.occupied);
        occupied->setEnabled(!edit);
        auto limit = form.number("Claim limit (units)", s.limit, 1);
        auto mode = new QComboBox;
        mode->addItems({"Open", "Temporarily closed", "Under maintenance"});
        mode->setCurrentText(s.mode);
        form.fields->addRow("Status", mode);
        saved = form.run([&] {
            saveSite();
            s.type = type->text();
            s.facilities = facilities->text();
            s.contact = contact->text();
            s.capacity = capacity->value();
            s.occupied = occupied->value();
            s.limit = limit->value();
            s.mode = mode->currentText();
            Manager::save(s, edit);
        });
    } else {
        auto category = form.line("Category", a.category);
        auto unit = form.line("Unit", a.unit);
        auto description = form.line("Description", a.description);
        auto total = form.number("Total stock", a.total);
        auto min = form.number("Minimum stock", a.minimum);
        auto expiry = form.line("Expiry", a.expiry);
        expiry->setPlaceholderText("YYYY-MM-DD or leave blank");
        auto active = new QCheckBox("Active inventory");
        active->setChecked(a.active);
        form.fields->addRow(active);
        saved = form.run([&] {
            saveSite();
            a.category = category->text();
            a.unit = unit->text();
            a.description = description->text();
            a.total = total->value();
            a.minimum = min->value();
            a.expiry = expiry->text().trimmed();
            a.active = active->isChecked();
            Manager::save(a, edit);
        });
    }
    if (saved)
        changed_();
}
void ResourcePanel::move() {
    auto id = selected(shelters_);
    Form form(this, "Occupancy • " + id);
    auto type = new QComboBox;
    type->addItems({"Arrival", "Departure", "Transfer"});
    form.fields->addRow("Action", type);
    auto size = form.number("Group size", 1, 1);
    auto to = new QComboBox;
    for (auto &s : data_.shelters)
        if (id != s.id && s.agency == data_.shelters[id].agency && s.space())
            to->addItem(s.name + " • " + n(s.space()) + " free", s.id);
    to->setEnabled(false);
    form.fields->addRow("Transfer to", to);
    connect(type, &QComboBox::currentIndexChanged, to, [to](int idx) { to->setEnabled(idx == 2); });
    if (form.run([&] {
            int action = type->currentIndex();
            if (action == 2 && to->currentIndex() < 0)
                throw std::runtime_error("No other open shelter with space.");
            Manager::move(action ? id : QString(),
                          action == 0   ? id
                          : action == 2 ? to->currentData().toString()
                                        : QString(),
                          size->value());
        }))
        changed_();
}
void ResourcePanel::request(int incident) {
    try {
        const auto d = Manager::read();
        if (d.shelters.isEmpty() || d.stock.isEmpty())
            throw std::runtime_error("Register a shelter and inventory before requesting supplies.");
        Form form(this, "Request supplies");
        form.resize(820, 490);
        auto client = new QComboBox;
        for (auto &s : d.shelters)
            if (s.mode == "Open")
                client->addItem(s.id + " • " + s.name + " • " + s.agency + " • " + n(s.space()) +
                                    " spaces • limit " + n(s.limit),
                                s.id);
        if (client->count() == 0)
            throw std::runtime_error("No open shelters.");
        if (tabs_->currentIndex() == 1 && shelters_->currentRow() >= 0) {
            int i = client->findData(selected(shelters_));
            if (i >= 0)
                client->setCurrentIndex(i);
        }
        form.fields->addRow("Shelter", client);
        auto link = new QComboBox;
        link->addItem("Shelter only", 0);
        for (auto &i : getIncidentsSnapshot())
            if (i.status != RESOLVED &&
                AuthManager::instance().canAccessAgencyRecord(
                    i.agencyId, AgencyCoordinator::instance().getSharedAgencyIds(i.id)))
                link->addItem("#" + n(i.id) + " • " + str(i.type) + " • " + str(i.location) + " • " +
                                  str(getPriorityName(i.priority)) + " • " + n(i.affectedPeople) +
                                  " affected",
                              i.id);
        if (link->findData(incident) < 0)
            throw std::runtime_error("Choose an open incident.");
        link->setCurrentIndex(link->findData(incident));
        form.fields->addRow("Incident", link);
        form.body->addWidget(
            label("Enter quantities now and maximum simultaneous claims. Leave maximum at zero to use "
                  "the requested quantity. Current claims stay fixed until returned."));
        auto t = table({"ID", "Resource", "Free", "Held here", "Units now", "Maximum"});
        form.body->addWidget(t);
        auto populate = [&] {
            t->setRowCount(0);
            auto key = client->currentData().toString();
            int i = d.clients.indexOf(key);
            for (auto &a : d.stock)
                if (a.agency == d.shelters.value(key).agency && a.active && !a.expired()) {
                    int j = d.items.indexOf(a.id), m = i < 0 ? 0 : d.state.maximum[i][j],
                        held = i < 0 ? 0 : d.state.allocation[i][j];
                    row(t, {a.id, a.name + " • " + a.unit, n(a.available()), n(held)});
                    auto ask = spin(0);
                    auto claim = spin(m);
                    claim->setEnabled(!m);
                    int k = t->rowCount() - 1;
                    t->setCellWidget(k, 4, ask);
                    t->setCellWidget(k, 5, claim);
                    t->setRowHeight(k, 44);
                }
        };
        populate();
        connect(client, &QComboBox::currentIndexChanged, &form, populate);
        int order = 0;
        if (form.run([&] {
                ResourceAllocationRequest input;
                input.shelterId = client->currentData().toString().toStdString();
                input.incidentId = link->currentData().toInt();
                for (int i = 0; i < t->rowCount(); i++) {
                    int units = static_cast<QSpinBox *>(t->cellWidget(i, 4))->value();
                    auto maximum = static_cast<QSpinBox *>(t->cellWidget(i, 5));
                    int cap = maximum->value();
                    if (units || (maximum->isEnabled() && cap))
                        input.supplies.push_back(
                            {t->item(i, 0)->text().toStdString(), units, cap ? cap : units});
                }
                order = Manager::submit(input);
            })) {
            tabs_->setCurrentIndex(2);
            changed_();
            for (int i = 0; i < requests_->rowCount(); i++)
                if (requests_->item(i, 0)->text() == n(order))
                    requests_->selectRow(i);
        }
    } catch (const std::exception &e) {
        QMessageBox::warning(this, "Request supplies", e.what());
    }
}
QString ResourcePanel::summary(int incident) const { return data_.incidentSummary(incident); }
void ResourcePanel::filter() {
    for (int i = 0; i < stock_->rowCount(); i++) {
        bool show = false;
        for (int j = 0; j < stock_->columnCount(); j++)
            show |= stock_->item(i, j)->text().contains(search_->text(), Qt::CaseInsensitive);
        stock_->setRowHidden(i, !show);
    }
}
void ResourcePanel::review() {
    int i = requests_->currentRow();
    if (i < 0 || !requests_->item(i, 0)) {
        review_->setText("Select a request to review the proposed allocation.");
        return;
    }
    auto r = data_.orders.value(requests_->item(i, 0)->text().toInt());
    QString result = r.status;
    bool safe = true;
    if (result == "Pending") {
        auto v = data_.proposal(r.id);
        safe = v.safe;
        result = data_.explain(v) + (safe ? " • Ready for approval" : " • Cannot approve");
    }
    review_->setStyleSheet(QString("background:#18283d;padding:12px;color:") +
                           (safe ? "#67e8cf" : "#ffb273"));
    QStringList lines;
    for (const auto &l : r.lines) {
        auto item = data_.stock.value(str(l.resourceId));
        lines << item.name + " (" + item.id + ") × " + n(l.units) + " " + item.unit + " • " +
                     n(item.available()) + " free • max " + n(l.maximum);
    }
    review_->setText("#" + n(r.id) + "   " + result + "\n" + lines.join("     /     "));
}
void ResourcePanel::refresh() {
    QString error;
    try {
        Manager::syncFleet(fleet_);
        data_ = Manager::read(true);
        runtime_->syncSnapshot(data_);  // keep the runtime's stock in step
    } catch (const std::exception &e) {
        data_ = {};
        error = e.what();
    }
    for (auto &b : buttons_)
        b.first->setEnabled(error.isEmpty() && AuthManager::instance().hasPermission(b.second));
    render();
    if (!error.isEmpty())
        overview_->setText(error);
}
void ResourcePanel::render() {
    QList<QTableWidget *> tables{stock_, shelters_, requests_, matrix_, history_, alerts_, report_};
    QStringList previous;
    for (auto *t : tables) {
        auto *item = t->item(t->currentRow(), 0);
        previous << (item ? item->text() : QString());
        t->setRowCount(0);
    }
    auto &d = data_;
    int low = 0, out = 0, exp = 0, active = 0, full = 0, limited = 0, pending = 0, approved = 0,
        types = 0;
    qint64 free = 0, held = 0, places = 0, present = 0, capacity = 0;
    QMap<QStringList, std::array<qint64, 3>> groups;
    for (const auto &a : d.stock) {
        auto w = a.warnings();
        row(stock_, {a.id, a.name, n(a.available()), n(a.held), n(a.total), a.unit,
                     !a.active   ? "Inactive"
                     : w.empty() ? "Available"
                                 : w.join(", "),
                     n(a.minimum), a.expiry, a.category, a.location, a.agency, a.description});
        stock_->item(stock_->rowCount() - 1, 6)
            ->setForeground(QColor(!a.active        ? "#94a3b8"
                                   : !a.available() ? "#fb8686"
                                   : w.empty()      ? "#5eead4"
                                                    : "#fbbf24"));
        if (!a.active)
            continue;
        types++;
        free += a.available();
        held += a.held;
        auto &g = groups[{a.category, a.location, a.unit}];
        g[0] += a.available();
        g[1] += a.held;
        g[2] += a.total;
        for (auto &warning : w) {
            row(alerts_, {a.id, a.name, warning, n(a.available()), n(a.minimum), a.expiry, a.agency});
            low += warning.startsWith("Low");
            out += warning.startsWith("Out");
            exp += warning.startsWith("Expir");
        }
    }
    filter();
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        auto g = it.value();
        row(report_, it.key() + QStringList{n(g[0]), n(g[1]), n(g[2])});
    }
    auto need = d.state.need();
    for (auto &s : d.shelters) {
        active += s.mode == "Open";
        full += s.status() == "Full";
        capacity += s.capacity;
        present += s.occupied;
        places += s.space();
        int i = d.clients.indexOf(s.id);
        int waits = 0;
        QStringList holdings;
        if (i >= 0)
            for (int j = 0; j < d.items.size(); j++) {
                int qty = d.state.allocation[i][j];
                if (qty)
                    holdings << d.items[j] + " × " + n(qty);
                waits += d.state.pending[i][j];
            }
        limited += waits > 0;
        row(shelters_,
            {s.id, s.name, s.status(), n(s.space()), n(s.occupied), n(s.capacity), holdings.join(", "),
             n(waits), n(s.limit), s.agency, s.location, s.contact, s.type, s.facilities});
    }
    QMap<QString, QString> proposals;
    for (auto it = d.orders.cend(); it != d.orders.cbegin();) {
        --it;
        auto &r = it.value();
        pending += r.status == "Pending";
        approved += r.held();
        if (r.status == "Pending")
            proposals[r.shelter] = d.explain(d.proposal(r.id));
        row(requests_, {n(r.id), r.shelter, r.incident ? n(r.incident) : "—", r.status, r.delivery,
                        r.vehicle ? n(r.vehicle) : "—", r.manifest(), r.author, r.destination});
    }
    counters_[0]->setText(n(free));
    captions_[0]->setText(n(types) + " active types   •   " + n(held) + " allocated");
    counters_[1]->setText(n(low + out + exp));
    captions_[1]->setText(n(low) + " low   •   " + n(out) + " out   •   " + n(exp) + " expiry");
    counters_[2]->setText(n(d.shelters.size()));
    captions_[2]->setText(n(active) + " active   •   " + n(full) + " full   •   " +
                          n(d.shelters.size() - active) + " closed");
    counters_[3]->setText(n(places));
    captions_[3]->setText(n(present) + " of " + n(capacity) + " places occupied");
    overview_->setText("Pending requests  " + n(pending) + "     /     Approved allocations  " +
                       n(approved) + "     /     Shelters with unmet requests  " + n(limited));
    for (auto &h : d.history)
        row(history_, h);
    auto v = safety(d.state);
    safety_->setText("Current state   •   " + d.explain(v) +
                     (d.clients.empty() ? " • No active claims" : ""));
    safety_->setStyleSheet(v.safe ? "color:#5eead4;font-weight:bold;padding:8px"
                                  : "color:#fdba74;padding:8px");
    for (int j = 0; j < d.items.size(); j++) {
        bool used = false;
        for (int i = 0; i < d.clients.size(); i++)
            if (d.state.maximum[i][j]) {
                used = true;
                row(matrix_, {d.clients[i], d.items[j], n(d.state.available[j]),
                              n(d.state.maximum[i][j]), n(d.state.allocation[i][j]), n(need[i][j]),
                              n(d.state.pending[i][j]), proposals.value(d.clients[i])});
            }
        if (!used)
            row(matrix_, {"—", d.items[j], n(d.state.available[j]), "0", "0", "0", "0", "—"});
    }
    for (int k = 0; k < tables.size(); k++) {
        auto t = tables[k];
        if (!t->rowCount())
            continue;
        int index = 0;
        for (int i = 0; i < t->rowCount(); i++)
            if (t->item(i, 0)->text() == previous[k]) {
                index = i;
                break;
            }
        t->selectRow(index);
    }
    review();
    drawGraph();
}
void ResourcePanel::drawGraph() {
    auto scene = graph_->scene();
    scene->clear();
    auto &d = data_;
    auto g = analyze(d.state);
    int count = d.clients.size();
    auto name = [&](int i) {
        return i < count ? "Shelter " + d.clients[i] : "Stock " + d.items[i - count];
    };
    auto sequence = [&](const Units &path) {
        QStringList p;
        for (int i : path)
            p << name(i);
        return p.join(" → ");
    };
    QString summary = g.cycle.empty() ? "No cycle" : "Cycle • " + sequence(g.cycle);
    summary += g.deadlocked.empty() ? "\nNo deadlock detected."
                                    : "\nDeadlocked holders • " + sequence(g.deadlocked);
    if (!g.shortages.empty())
        summary += "   Shortage • " + sequence(g.shortages);
    summary +=
        g.singleInstance
            ? "   With single units, a circular wait implies deadlock."
            : "   With multiple units, only unresolved waits after simulated returns indicate deadlock.";
    graphStatus_->setText(summary);
    selection_->setText("Select a node to inspect its connections.");
    QMap<int, QStringList> details;
    auto center = [&](int i) {
        return QPointF(i < count ? 100 : 630, 60 + 110 * (i < count ? i : i - count));
    };
    for (auto &e : g.edges) {
        int left = e.client, right = count + e.resource;
        QPointF a = center(left) + QPointF(43, e.request ? -12 : 12),
                b = center(right) + QPointF(-43, e.request ? -12 : 12);
        QColor color(e.request ? "#fbbf24" : "#2dd4bf");
        if (!e.request)
            std::swap(a, b);
        QLineF line(a, b);
        scene->addLine(line, QPen(color, 2, e.request ? Qt::DashLine : Qt::SolidLine));
        auto u = line.unitVector().p2() - a;
        QPointF v(-u.y(), u.x());
        scene->addPolygon(QPolygonF{b, b - u * 13 + v * 6, b - u * 13 - v * 6}, Qt::NoPen, color);
        auto t = scene->addSimpleText(n(e.units));
        t->setBrush(color);
        t->setPos(line.pointAt(.28) - QPointF(0, 18));
        QString edge =
            name(e.request ? left : right) + " → " + name(e.request ? right : left) + " × " + n(e.units);
        details[left] << edge;
        details[right] << edge;
    }
    for (int i = 0; i < count + d.items.size(); i++) {
        auto p = center(i);
        QRectF rect(p.x() - 43, p.y() - 43, 86, 86);
        QPen pen(QColor(i < count ? "#60a5fa" : "#38bdb0"), 2);
        QBrush brush(QColor("#182e48"));
        QAbstractGraphicsShapeItem *node;
        QString title, desc;
        if (i < count) {
            node = scene->addEllipse(rect, pen, brush);
            title = d.clients[i];
            desc = d.shelters[title].name;
        } else {
            node = scene->addRect(rect, pen, brush);
            auto &a = d.stock[d.items[i - count]];
            title = a.id + "\n" + n(a.available()) + " free";
            desc = a.name + " • " + a.location;
        }
        node->setFlag(QGraphicsItem::ItemIsSelectable);
        node->setData(0, name(i) + " • " + desc + "   " + details[i].join("   |   "));
        auto t = scene->addSimpleText(title);
        t->setBrush(Qt::white);
        t->setAcceptedMouseButtons(Qt::NoButton);
        t->setScale(std::min(1., 78. / t->boundingRect().width()));
        t->setPos(p - t->boundingRect().center() * t->scale());
    }
    if (!scene->items().size())
        scene->addSimpleText("Register inventory to start the graph.")->setBrush(Qt::white);
    scene->setSceneRect(scene->itemsBoundingRect().adjusted(-18, -18, 18, 18));
}
