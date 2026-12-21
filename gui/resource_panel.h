#pragma once
#include "../resources/manager.h"
#include <QWidget>
#include <functional>
class QGraphicsView;
class QLabel;
class QTableWidget;
class QTabWidget;
class QLineEdit;
class QPushButton;
class ResourceRuntimePanel;
class ResourcePanel : public QWidget {
  public:
    ResourcePanel(FleetDispatchManager &, std::function<void()> changed);
    void refresh();
    void request(int incident = 0);
    QString summary(int incident) const;
    ResourceRuntimePanel *runtime() const { return runtime_; }

  private:
    FleetDispatchManager &fleet_;
    std::function<void()> changed_;
    relief::Snapshot data_;
    QTabWidget *tabs_;
    QList<QLabel *> counters_, captions_;
    QLabel *overview_, *review_, *safety_, *graphStatus_, *selection_;
    QLineEdit *search_;
    QTableWidget *stock_, *shelters_, *requests_, *matrix_, *history_, *alerts_, *report_;
    QGraphicsView *graph_;
    ResourceRuntimePanel *runtime_ = nullptr;
    QList<QPair<QPushButton *, const char *>> buttons_;
    void editSite(bool shelter, bool edit);
    void move();
    void render();
    void drawGraph();
    void review();
    void filter();
};
