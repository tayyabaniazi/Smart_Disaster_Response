# Smart Disaster Response & Rescue Coordination System
### AI-Powered Emergency Operations Platform | C++17 | Qt6 | Linux OS | SQLite

An advanced, modular Linux Emergency Operations Centre (EOC) platform that combines real Operating Systems mechanisms (`fork/exec/waitpid`, anonymous pipes, Named FIFOs, `sigaction` signals, `pthreads`, mutexes, semaphores, CPU scheduling algorithms) with an AI Emergency Intelligence Engine, Real-Time External Data Integration, Interactive Command Map, Grounded AI Emergency Copilot, Multi-Agency Coordination, and Role-Based Access Control (RBAC).

> **Note:** This is a university Operating Systems & Software Engineering platform prototype. It is not certified for live production emergency deployment without field testing, security audits, and authorized agency integrations.

---

## 1. Technology Stack (Preserved & Extended)
- **Core Language:** C++17 (`g++ -std=c++17 -Wall -Wextra -pthread`)
- **GUI & Networking & Database:** Qt6 (`Qt6Widgets`, `Qt6Gui`, `Qt6Core`, `Qt6Network`, `Qt6Sql` + `QSQLITE` driver)
- **OS Primitives:** POSIX `fork()`, `execl()`, `waitpid()`, `pipe()`, `mkfifo()`, `sigaction()`, `pthread`, `pthread_mutex_t`, `pthread_cond_t`, `sem_t`
- **Persistence:** Backward-compatible text files (`data/incidents.txt`, `data/vehicles.txt`, `data/alerts.txt`) + SQLite database (`data/eoc.db` in WAL mode)

---

## 2. Team Ownership & Git Branch Architecture

- **`Tayyaba`** (`Tayyaba <tayyabaniazi506@gmail.com>` — GitHub: `tayyabaniazi`):
  - Existing Incident Manager, FCFS & Priority Scheduling, Scheduling Experiments, `fork/exec/pipe/waitpid` worker, Named FIFO sender, `SIGUSR1`/`SIGINT` handling, `pthreads` + mutex + semaphores.
  - **AI Emergency Intelligence Engine** (`ai/incident_intelligence.*`, `gui/ai_intelligence_panel.*`)
  - **Real-Time Data Integration** (`integrations/external_data_service.*`, `gui/live_intel_panel.*`)
  - **Live Emergency Command Map** (`gui/command_map_panel.*`)
  - Core config & SQLite foundation (`common/config/env_config.*`, `common/database/eoc_database.*`)
- **`natasha`** (`Natasha.h <Natashahassan888@gmail.com>` — GitHub: `natashahassan888`):
  - Existing Fleet Dispatcher, Vehicle Management, Round Robin & SJF Scheduling, Named FIFO receiver (`fleet/dispatch_manager.*`, `fleet/fleet_receiver.cpp`, `gui/fleet_panel.*`).
  - **AI Emergency Copilot** (`copilot/emergency_copilot.*`, `gui/copilot_panel.*`)
  - **Multi-Agency Coordination** (`coordination/agency_coordinator.*`, `gui/coordination_panel.*`)
  - **Centralised Notification Centre** (`notifications/notification_center.*`, `gui/notifications_panel.*`)
  - **Authentication, RBAC & Audit Logs** (`security/auth_manager.*`, `gui/auth_admin_panel.*`)
- **`Zille`** (Resource & Shelter Manager):
  - Inventory, shelter occupancy, incident supply requests, safe approvals, allocation graph and deliveries in `resources/` and `gui/resource_panel.*`. See the [operator and algorithm guide](resources/README.md).
- **`integration`**:
  - Combined baseline for the local 14-section Qt6 GUI.
- **`main`**:
  - Kept stable; updated only via approved Pull Request from `integration`.

---

## 3. Major Platform Features

### Feature 1 — AI Emergency Intelligence Engine (`ai/`)
- Natural-language extraction of emergency type, affected people, trapped/casualty indicators, immediate risks, required services, and missing details.
- Live fleet availability checking (never recommends unavailable vehicles as available).
- Explainability panel showing *what* was detected, *why*, influencing data, bounded confidence score, and missing information.
- Duplicate report detection (text + location/coordinate + timestamp similarity) with **human-confirmed linking** (never auto-merges).
- Escalation risk alerts (unassigned Critical/High incidents, regional clusters, delayed pending incidents, external hazard overlaps).
- Human-in-the-loop approval (`Accepted`, `Modified`, `Rejected`) persisted in SQLite (`ai_assessments`).

### Feature 2 — Real-Time Data Integration (`integrations/`)
- **Public APIs (No Key Required):**
  - **Open-Meteo Weather API** (`api.open-meteo.com`) — temperature, rainfall, wind, WMO storm codes.
  - **Open-Meteo Flood API** (`flood-api.open-meteo.com`) — 3-day GloFAS river discharge forecast.
  - **USGS Earthquake GeoJSON Feed** (`earthquake.usgs.gov`) — recent M2.5+ earthquakes with coordinates & magnitude.
  - **OpenStreetMap Nominatim** (`nominatim.openstreetmap.org`) — rate-limited geocoding + verified local Pakistani city fallback.
  - **OSRM Public Routing** (`router.project-osrm.org`) — driving distance/ETA & route geometry (with explicit notice when live traffic/road-closure APIs are not configured).
- **Optional Credentialed APIs (Configured via Environment / `.env`):**
  - `OPENWEATHER_API_KEY` (OpenWeatherMap severe alerts)
  - `TOMTOM_API_KEY` (TomTom live traffic incidents & closures)
  - `OPENAI_API_KEY` / `GEMINI_API_KEY` (optional external LLM augmentation)
  - Unconfigured providers honestly report `NOT_CONFIGURED`.
- Clearly distinguishes `LIVE`, `CACHED`, `NOT_CONFIGURED`, and `SIMULATED_DEMO` data modes.

### Feature 3 — Live Emergency Command Map (`gui/command_map_panel.*`)
- Interactive pan/zoom map using cached OpenStreetMap tiles (with automatic offline vector graticule fallback).
- Displays color-coded Incidents (with zoom-based clustering), **Verified Emergency Facilities** (hospitals, Rescue 1122, fire stations), **Fleet Vehicles** (explicitly labelled as station/manual coordinates, not live GPS), and **External Hazard Layers**.
- Severity/status/type filters, marker inspector, location search, and OSRM route calculation from the nearest verified facility.

### Feature 4 — AI Emergency Copilot (`copilot/`)
- Grounded natural-language queries ("Show me all critical incidents", "Which incidents have not been assigned a vehicle?", "Which incidents have been waiting the longest?", "Are there any active flood or weather warnings?", "Prepare a shift handover report").
- Enforces user role and agency permissions; never invents records.
- Prepares high-impact actions (e.g., vehicle dispatch) and requires explicit human confirmation + permission check before execution.
- Persists general per-user conversation history (`copilot_history`). Scoped stock and shelter answers stay in the current session.

### Feature 5 — Multi-Agency Coordination, RBAC & Audit Logs (`security/`, `coordination/`, `notifications/`)
- **9 Roles:** `SUPER_ADMIN`, `EMERGENCY_COMMANDER`, `INCIDENT_MANAGER`, `FLEET_DISPATCHER`, `AGENCY_OPERATOR`, `ANALYST`, `VIEWER`, `RESOURCE_MANAGER`, `SHELTER_MANAGER`.
- Salted 5,000-round SHA-256 password hashing, account validation, enable/disable enforcement, session timeout, and agency-level scoping.
- Seeded demo accounts (see login screen): `admin` / `Admin@1234`, `commander` / `Cmdr@1234`, `tayyaba` / `Tayyaba@123`, `natasha` / `Natasha@123`, `rescue_op` / `Rescue@123`, `analyst` / `Analyst@123`, `viewer` / `Viewer@123`.
- Cross-agency incident sharing, agency acknowledgements, coordination timeline, immutable append-only `audit_logs`, and deduplicated `notifications`.

---

## Resource & Shelter Management

Open **14. Resources & Shelters** after signing in. An administrator can create the two manager roles under User & Role Management. Use Inventory and Shelters to register records for the same agency. Request supplies from a shelter or a selected incident, inspect the proposal and approve with a commander account. See the [worked example, permissions and delivery workflow](resources/README.md).

## 4. Database Schema (`data/eoc.db`)
Managed automatically in SQLite WAL mode:
- `rs_stock`, `rs_shelters`, `rs_requests`, `rs_lines`, `rs_history`
- `ai_assessments`, `incident_links`, `external_intel_events`, `integration_health`
- `agencies`, `users`, `audit_logs`, `incident_shares`, `coordination_timeline`, `notifications`, `copilot_history`

---

## 5. Build, Run & Testing Instructions

### Dependencies (Ubuntu / Debian)
```bash
sudo apt-get update
sudo apt-get install -y g++ make pkg-config qt6-base-dev libqt6sql6-sqlite
```

### Build All Binaries
```bash
make clean && make all
```

### Run All 9 Test Suites
```bash
make test
```
Executes:
1. `./tests/test_incident` — Incident validation, FCFS/Priority/Experiments, `fork/exec/pipe/waitpid`, Named FIFO, `sigaction` signals, `pthreads` + mutex + semaphores.
2. `./tests/test_fleet` — Vehicle CRUD/guards, Round Robin, SJF, `FleetDispatchManager` live Named FIFO receiver.
3. `./tests/test_integration` — End-to-end OS IPC + Fleet dispatch workflow.
4. `./tests/test_ai_and_intel` — Coordinates validation, AI assessment/explainability/duplicates/human approval, USGS/Open-Meteo/OSRM parsing & config checks.
5. `./tests/test_natasha_platform` — RBAC, salted hashing, disabled accounts, cross-agency restrictions, notification deduplication, grounded Copilot.
6. `./tests/test_eoc_workflows` — Full end-to-end Workflows A–D + OS IPC + audit logs.

7. `./tests/test_banker` — multi-resource safety, rollback, cycles and deadlock.
8. `./tests/test_resources` — database, access controls, allocation lifecycle, concurrent occupancy, incidents, map, Copilot and Fleet.
9. `QT_QPA_PLATFORM=offscreen ./tests/test_resource_gui` — Qt validation, controls, tables and graph updates.
10. `./tests/test_resource_runtime` — Module 3 OS runtime: allocation worker (`fork/exec/pipe/waitpid`, `kill -9`), SIGUSR1/SIGINT/SIGUSR2, semaphore limit, mutex (stock never negative), scheduling attribute, both FIFOs, GUI process link (`setpgid`, `killpg`), M6 experiment.
11. `./tests/test_module_links` — Fleet assignment → dispatch FIFO → resource allocation → resource FIFO → Incident, and release.

### Run the Application
```bash
make run
# Optional CLI auto-login for automated verification:
./disaster_gui --login admin Admin@1234
# Optional standalone Fleet FIFO daemon in a second terminal:
./fleet_dispatcher --sjf
# Module 3 Resource Manager (the GUI starts it automatically; this is the terminal demo):
./resource_manager --demo
# Module 3 M6 experiment (also on Resources -> Experiment):
./resource_manager --experiment
```

---

## 6. Known Limitations
- **xv6 Kernel Extensions (`xv6/README.md`):** `setreslimit()` is implemented as `xv6/setreslimit.patch` for xv6-riscv `fa2ddcb` and tested in QEMU. `setincidentprio()` and `dispatchstat()` remain pending.
- **Live GPS & Live Traffic Closures:** Vehicle locations use station/manual coordinates unless GPS hardware is connected; live traffic closures require `TOMTOM_API_KEY`.
- **External LLM Augmentation:** Runs a transparent local NLP/heuristic AI engine unless `OPENAI_API_KEY` or `GEMINI_API_KEY` is configured.
