#pragma once
// Resources tab pages for the Module 3 OS runtime:
//   ResourceRuntimePanel     starts/stops the resource_manager process, keeps its
//                            stock in step with the database, shows its threads,
//                            events and alerts, and the Coordinated Emergency
//                            Mode button (killpg SIGUSR2 to the module group).
//   ResourceExperimentPanel  runs the M6 experiment and draws the result.
#include "../resources/manager.h"
#include "../resources/manager_link.h"
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QSocketNotifier;
class QTableWidget;
class QTimer;
class QProcess;

class ResourceRuntimePanel : public QWidget {
  public:
    explicit ResourceRuntimePanel(QWidget *parent = nullptr);
    ~ResourceRuntimePanel() override;

    bool startManager();
    void stopManager();
    void syncSnapshot(const relief::Snapshot &data);  // database figures -> process
    bool managerRunning() const { return process_.running(); }
    bool emergencyActive() const { return emergency_; }

  private:
    void onEvents();
    void onTick();
    void addEvent(const QString &kind, const QString &text);
    void updateState();
    void setEmergency(bool on);

    relief::ResourceManagerProcess process_;
    QSocketNotifier *notifier_ = nullptr;
    QTimer *timer_ = nullptr;
    QLabel *state_, *banner_;
    QPushButton *startBtn_, *stopBtn_, *statusBtn_, *emergencyBtn_, *normalBtn_;
    QTableWidget *threads_, *stock_, *events_;
    QString lastSnapshot_;
    bool emergency_ = false;
    int ticks_ = 0;
};

struct ResourceExperimentPoint {
    int requests = 0;
    double bankerMs = 0, graphMs = 0, runtimeMs = 0;
};

class ResourceExperimentChart : public QWidget {
  public:
    explicit ResourceExperimentChart(QWidget *parent = nullptr);
    void setPoints(const QVector<ResourceExperimentPoint> &points);

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QVector<ResourceExperimentPoint> points_;
};

class ResourceExperimentPanel : public QWidget {
  public:
    explicit ResourceExperimentPanel(QWidget *parent = nullptr);

  private:
    void run();
    void load();

    QProcess *process_ = nullptr;
    QPushButton *runBtn_;
    QLabel *status_;
    QTableWidget *table_;
    ResourceExperimentChart *chart_;
};
