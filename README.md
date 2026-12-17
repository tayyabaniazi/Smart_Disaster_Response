# Smart Disaster Response & Rescue Coordination System

An interactive Linux-based Emergency Operations Centre simulator built in **C++17**, **POSIX Linux System Calls**, **pthreads**, **Named FIFOs / Pipes**, **Signals**, and **Qt6 Widgets**.

---

## Project Objectives & Operating Systems Concepts

| OS Concept | Implementation | Module / Owner |
|---|---|---|
| **Process Management** | Real `fork()`, `execl()`, `waitpid()`, `getpid()`, `getppid()`, `EINTR` & zombie prevention | Tayyaba (`incident/process_manager.cpp`, `incident/incident_worker.cpp`) |
| **Anonymous Pipe IPC** | Child worker writes validated triage payload (`WORKER_OK\|...`) to parent over `pipe()` | Tayyaba (`incident/process_manager.cpp`) |
| **Named FIFO IPC** | Structured cross-process messaging on `/tmp/disaster_incident_fifo` (`mkfifo`, `O_NONBLOCK`, `poll()`) | Tayyaba (`incident/fifo_manager.cpp`) & Natasha (`fleet/dispatch_manager.cpp`) |
| **Linux Signal Handling** | `sigaction()` for `SIGUSR1` (priority alerts) and `SIGINT` (graceful shutdown) with async-safe self-pipe + `QSocketNotifier` | Tayyaba (`incident/signal_manager.cpp`) |
| **Multithreading** | POSIX `pthreads` Intake Thread & Queue Processor Thread; Intake uses non-default 2 MB stack (`pthread_attr_setstacksize`) | Tayyaba (`incident/thread_manager.cpp`) |
| **Synchronization** | `pthread_mutex_t`, `pthread_cond_t`, and `sem_t` (`emptySlots`, `filledSlots`) bounded producer-consumer queue | Tayyaba (`incident/thread_manager.cpp`) |
| **CPU / Task Scheduling** | FCFS, Priority Scheduling, Round Robin (configurable quantum), Non-Preemptive SJF + X-vs-Y benchmarks | Tayyaba (`incident/scheduler.cpp`) & Natasha (`fleet/round_robin.cpp`, `fleet/sjf.cpp`) |
| **Qt6 Operations GUI** | Dark navy/teal EOC dashboard with KPI cards, filtering, Gantt & comparison charts, live OS monitor, and event log | Shared (`gui/`) |
| **Data Persistence** | Validated text-file persistence in `data/incidents.txt`, `data/vehicles.txt`, `data/alerts.txt` | Tayyaba & Natasha |
| **xv6 Kernel Extensions** | `setincidentprio()` & `dispatchstat()` — **Pending** (xv6 source tree & RISC-V/QEMU toolchain not present in workspace) | See `xv6/README.md` |

---

## Team Ownership & Branch Workflow

- **Tayyaba Niazi (`tayyabaniazi`)** — Branch `Tayyaba` (`Tayyaba <tayyabaniazi506@gmail.com>`): Incident Manager, FCFS & Priority Scheduling, `fork/exec/pipe/waitpid`, Named FIFO sender, `SIGUSR1`/`SIGINT`, `pthreads` + mutex + semaphores, Scheduling Benchmarks, Shared GUI shell.
- **Natasha Hassan (`natashahassan888`)** — Branch `natasha` (`Natasha.h <Natashahassan888@gmail.com>`): Fleet Dispatcher, Vehicle Management, Round Robin & SJF Scheduling, Named FIFO receiver, Waiting-for-Resources queue, Fleet Statistics, Fleet & Dispatch GUI panel.
- **Zille** — Resource & Shelter Manager (independent module; only abstract boundary defined in `common/shared_interfaces/resource_shelter_interface.h`).

---

## Folder Structure

```text
Smart_Disaster_Response/
├── common/
│   ├── communication/fifo_protocol.h
│   ├── logging/event_logger.{h,cpp}
│   └── shared_interfaces/resource_shelter_interface.h
├── incident/
│   ├── incident.{h,cpp}
│   ├── incident_manager.{h,cpp}
│   ├── scheduler.{h,cpp}
│   ├── process_manager.{h,cpp}
│   ├── incident_worker.cpp
│   ├── fifo_manager.{h,cpp}
│   ├── fifo_sender.cpp
│   ├── fifo_receiver.cpp
│   ├── signal_manager.{h,cpp}
│   ├── thread_manager.{h,cpp}
│   └── main.cpp
├── fleet/
│   ├── fleet.{h,cpp}
│   ├── round_robin.{h,cpp}
│   ├── sjf.{h,cpp}
│   ├── dispatch_manager.{h,cpp}
│   └── fleet_receiver.cpp
├── gui/
│   ├── main.cpp
│   ├── chart_widgets.{h,cpp}
│   └── fleet_panel.{h,cpp}
├── data/
│   ├── incidents.txt
│   ├── vehicles.txt
│   └── alerts.txt
├── tests/
│   ├── test_incident.cpp
│   ├── test_fleet.cpp
│   └── test_integration.cpp
├── xv6/
│   └── README.md
└── Makefile
```

---

## Prerequisites & Build Instructions

### Dependencies (Ubuntu / Debian)
```bash
sudo apt-get update
sudo apt-get install -y g++ make pkg-config qt6-base-dev
```

### Build Everything
```bash
make all
```
This compiles:
- `disaster_gui` — Main Qt6 Emergency Operations Centre GUI
- `incident_worker` — Child worker binary executed via `fork()` + `execl()`
- `fleet_dispatcher` — Standalone Fleet Dispatcher Named FIFO receiver daemon
- `fifo_sender` / `fifo_receiver` — Standalone CLI FIFO utilities
- `incident_app` — CLI interface for Incident & Fleet management

### Run Automated Tests
```bash
make test
```
Runs `tests/test_incident`, `tests/test_fleet`, and `tests/test_integration` using isolated temporary data files (`tests/tmp_*.txt`) so `data/` records are never overwritten.

### Run the Application
```bash
make run
# Optional: run standalone Fleet Dispatcher receiver in a second terminal:
./fleet_dispatcher --sjf
```
You can also enable the built-in Fleet FIFO Receiver directly inside the **Fleet & Dispatch** tab in `disaster_gui`.

---

## Implementation & Testing Status

- **Implemented & Tested:** Incident CRUD/validation/persistence, FCFS & Priority scheduling, `fork/exec/pipe/waitpid` worker, Named FIFO IPC (`/tmp/disaster_incident_fifo`), `sigaction` `SIGUSR1`/`SIGINT` handling, `pthreads` intake/processor with 2 MB stack + mutex + semaphores, Vehicle CRUD/guards/persistence, Round Robin & SJF scheduling, Fleet Dispatch Manager & waiting queue, X-vs-Y Scheduling Experiment, End-to-end integration test.
- **Implemented & Build-Verified (Interactive Visual Run Pending User Desktop):** Qt6 Operations Centre GUI (`disaster_gui` builds cleanly and links all modules).
- **Pending:** `xv6/` kernel extensions (`setincidentprio()`, `dispatchstat()`) — awaiting `xv6` source tree and `riscv64-unknown-elf-gcc` / `qemu-system-riscv64` toolchain.
