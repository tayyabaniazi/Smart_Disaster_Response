#include "fleet/dispatch_manager.h"
#include "gui/resource_panel.h"
#include "gui/resource_runtime_panel.h"
#include "security/auth_manager.h"
#include <QtWidgets>
#include <cassert>
using namespace relief;
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    auto &auth = AuthManager::instance();
    std::string err;
    assert(dir.isValid() && auth.initialize(dir.filePath("gui.db").toStdString()));
    Manager::initialize();
    assert(auth.login("admin", "Admin@1234", err));
    FleetDispatchManager fleet;
    ResourcePanel panel(fleet, [&] { panel.refresh(); });
    panel.resize(1060, 680);
    panel.show();
    panel.refresh();
    auto button = [&](QString title) -> QPushButton * {
        for (auto b : panel.findChildren<QPushButton *>())
            if (b->text() == title)
                return b;
        std::abort();
    };
    auto input = [](QString key, QString value) {
        auto line = QApplication::activeModalWidget()->findChild<QLineEdit *>(key);
        assert(line);
        line->setText(value);
    };
    auto number = [](QString key, int value) {
        auto box = QApplication::activeModalWidget()->findChild<QSpinBox *>(key);
        assert(box);
        box->setValue(value);
    };
    auto save = []() {
        QApplication::activeModalWidget()
            ->findChild<QDialogButtonBox *>()
            ->button(QDialogButtonBox::Save)
            ->click();
    };
    auto tabs = panel.findChild<QTabWidget *>();
    assert(tabs->count() == 9);
    assert(tabs->tabText(7) == "Runtime (OS)" && tabs->tabText(8) == "Experiment");
    assert(panel.runtime() && !panel.runtime()->managerRunning());  // started by main(), not here
    QTimer::singleShot(0, [&] {
        QTimer::singleShot(0, [] {
            auto warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            assert(warning && warning->text().contains("ID"));
            warning->accept();
        });
        save();
        input("ID", "F");
        input("Name", "Food");
        input("Storage location", "Depot");
        input("Category", "Rations");
        input("Unit", "packs");
        number("Total stock", 10);
        save();
    });
    button("Add resource")->click();
    assert(Manager::read().stock["F"].total == 10);
    auto search = panel.findChild<QLineEdit *>();
    auto stock = tabs->widget(0)->findChild<QTableWidget *>();
    search->setText("Other");
    assert(stock->isRowHidden(0));
    search->setText("Food");
    assert(!stock->isRowHidden(0));
    tabs->setCurrentIndex(1);
    QTimer::singleShot(0, [&] {
        input("ID", "A");
        input("Name", "School");
        input("Address", "West");
        input("Type", "Hall");
        input("Contact", "Desk");
        number("Capacity", 20);
        save();
    });
    button("Add shelter")->click();
    QTimer::singleShot(0, [&] {
        number("Group size", 5);
        save();
    });
    button("Manage occupancy")->click();
    assert(Manager::read().shelters["A"].occupied == 5);
    QTimer::singleShot(0, [&] {
        auto t = QApplication::activeModalWidget()->findChild<QTableWidget *>();
        assert(t->rowCount() == 1);
        static_cast<QSpinBox *>(t->cellWidget(0, 4))->setValue(4);
        save();
    });
    button("Request supplies")->click();
    assert(tabs->currentIndex() == 2);
    auto graph = panel.findChild<QGraphicsView *>();
    auto edges = [&] {
        int count = 0;
        for (auto i : graph->scene()->items())
            count += i->type() == QGraphicsLineItem::Type;
        return count;
    };
    assert(edges() == 1);
    button("Approve")->click();
    assert(Manager::read().stock["F"].held == 4);
    tabs->setCurrentIndex(3);
    assert(tabs->currentWidget()->findChild<QTableWidget *>()->item(0, 4)->text() == "4");
    tabs->setCurrentIndex(4);
    button("Fit")->click();
    assert(edges() == 1);
    for (auto i : graph->scene()->items())
        if (i->flags() & QGraphicsItem::ItemIsSelectable) {
            i->setSelected(true);
            break;
        }
    tabs->setCurrentIndex(2);
    button("Return stock")->click();
    assert(edges() == 0);
    assert(auth.login("viewer", "Viewer@123", err));
    panel.refresh();
    assert(!button("Approve")->isEnabled() && !button("Add resource")->isEnabled());
    panel.close();
    auth.close();
    std::cout
        << "[PASS] Qt forms, validation, search, occupancy, review, safety, graph and access controls\n";
}
