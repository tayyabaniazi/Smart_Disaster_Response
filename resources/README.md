# Resource & Shelter Management

Run `make all`, `make test` and `./disaster_gui` from the project root with the Qt 6 dependencies in the [main README](../README.md). New databases start with empty resource tables. The existing demo administrator can create named operators in **User & Role Management**.

## Operator workflow

1. Open **14. Resources & Shelters**. Register stock with a stable ID for each depot, unit and expiry lot. Use **Edit / adjust stock** to change the physical total, relocate the whole lot, or deactivate it. Active claims protect the unit, expiry, and minimum required total. Split lots require separate IDs. Only available units can be allocated.
2. Register a shelter with the same agency. Enter both verified coordinates or leave both blank. The facilities layer displays these sites without sending them to the route service. **Manage occupancy** records group arrivals, departures and transfers within an agency. Capacity includes people already present. Only open shelters count toward open places.
3. Choose **Request supplies** or start from a selected open incident. Share the incident with the shelter agency first if needed. Enter the quantity needed now and the maximum simultaneous claim. A zero quantity with a positive maximum declares a future claim. At least one quantity must be positive. The default per-shelter ceiling is 10,000 claimed units across all stock IDs. Change it on the shelter form. One pending request per shelter is permitted.
4. **Requests** shows the proposed result. Each decision uses fresh data. A failed approval leaves the request pending and stock unchanged. A commander can reject it or wait for returns. **Cancel request** withdraws it. **History** records actions in UTC. The incident detail and agency timeline show linked activity.
5. For incident deliveries choose **Dispatch via Fleet**. The existing dispatcher selects a vehicle by its current policy or queues the ticket. Retry waiting jobs in Fleet. Confirm receipt at the shelter. Return the vehicle through Fleet separately. Receipt preserves the reservation. **Return stock** releases a complete reservation once the units are physically returned. The model assumes reusable units. Never return consumed supplies to availability.
6. **Alerts & reports** lists current stock warnings, with a breakdown by unit, category and depot. Low means positive free stock at or below threshold. Expiry warnings start 30 days ahead. Stock is unusable after its expiry day. Refresh after a date change to update notifications. Duplicate active warnings share a notification key. The overview sums unit counts across unlike units for operational visibility. Use the grouped report for quantities.
7. Ask Copilot “Which resources are running low?”, “Which shelters have available capacity?”, “Which resource requests are pending for this incident?” or “Is the allocation safe?”. Pending requests are the proxy for unmet supplies. Water queries use requests for items named water. There are no consumption estimates.

## Permissions and storage

| Role | Additional actions |
| --- | --- |
| Resource manager | Register, edit and deactivate inventory, submit requests and return stock |
| Shelter manager | Register and update shelters, move occupants, request and receive supplies |
| Incident manager | Submit incident supply requests |
| Agency operator | Request and receive supplies in scope |
| Emergency commander | Request, approve, reject, cancel, dispatch and confirm |
| Fleet dispatcher | Dispatch approved incident deliveries |
| Analyst and viewer | Read permitted records |
| Super admin | All actions |

Requesters may cancel their own pending requests. The existing AuthManager controls visibility, including its central EOC, administrator, commander, incident manager and analyst access rules. Stock stays within the shelter agency. Refresh or switch pages after external changes.

`Manager` implements the shared C++ interface. Qt SQL uses the existing AuthManager connection and configured EOC database. Call it on the connection's application thread. Background callers must queue work to that thread. Each write takes a SQLite immediate transaction before reading current values. Occupancy, transfers, request status, lines, scoped audit rows and stock notifications roll back together on failure. No personal occupant data is stored.

- `rs_stock` stores lot metadata, total units, threshold, location and agency. `rs_shelters` stores site details, capacity, occupancy, mode and claim ceiling.
- `rs_requests` links an optional text-file incident ID to a shelter, author, decision and delivery ticket. `rs_lines` holds each distinct stock ID, requested quantity and maximum. Only approved lines count as holdings. Repeated installments retain the same maximum until the last active claim for that stock closes.
- `rs_history` records scoped changes. Current inventory, matrices and graph are reconstructed from the same read transaction. Expired or inactive stock contributes zero free units.
- Fleet saves vehicles separately and keeps its queue in memory. SQLite cannot atomically commit the vehicle file. After a crash verify the assignment in Fleet before resubmitting an orphaned queued ticket. Use one active dispatcher. History and the graph are intended for the project-scale dataset.

## Banker and allocation graph

Each active shelter is a client. One column represents one stock ID. **Available** is usable stock minus holdings. **Need** is maximum minus allocation. **Pending** records the next actual request. The safety test starts with Work equal to Available and no clients finished. A client whose entire need fits Work can finish and add its allocation back to Work. Repeat until all finish or no client can proceed.

For example, use columns food and water with Available = (1, 1).

| Shelter | Maximum | Allocation | Need | Pending |
| --- | --- | --- | --- | --- |
| A | (3, 2) | (2, 1) | (1, 1) | (0, 0) |
| B | (2, 2) | (0, 1) | (2, 1) | (1, 0) |

A can finish first, taking Work to (3, 2). B can then finish, leaving (3, 3). The sequence A → B is safe. B's request fits both Need and Available. Simulating the grant on a copy leaves (0, 1) free and both clients needing (1, 1). Neither can finish. Approval fails without writing the tentative allocation. This unsafe proposal does not establish an actual deadlock.

The graph uses circles for shelters and squares for stock. Amber arrows show pending quantities toward stock. Teal arrows show held units toward shelters. Select a node for details. Depth-first search shows a representative cycle. With a single unit of each resource, a circular wait implies deadlock under the return-on-completion assumption. With multiple units a cycle can be harmless. Detection reduces actual pending requests against Work, skipping clients holding nothing. Holders still unable to finish are blocked. Impossible demands beyond physical supply are reported separately as shortages. An operator can break a wait by cancelling a request or arranging a return.

The application claim ceiling is independent of the kernel-level [`setreslimit` syscall](../xv6/README.md), which caps a process's open files in xv6.

## OS runtime: the resource_manager process

The database workflow above runs in the GUI. The operating-system mechanisms of the specification (M1 to M5) live in a separate process, `resource_manager`. The GUI starts it when it opens and stops it when it closes. **Resources & Shelters → Runtime (OS)** shows it.

```
./resource_manager --demo          # terminal walk-through of every mechanism; Ctrl+C to stop
./resource_manager --experiment    # M6 timings -> data/resource_experiment.csv
make test                          # includes tests/test_resource_runtime and tests/test_module_links
```

| Spec | What happens | Where |
| --- | --- | --- |
| M1 processes | Every allocation request runs in an `allocation_worker` child: `fork()`, `execv()`, then `waitpid()` reaps it. A worker killed with `kill -9` is reported as failed, its reservation is returned, and no zombie is left. | `worker_runner.cpp`, `allocation_worker.cpp` |
| M2 pipes | Two unnamed pipes per worker: the job goes to its stdin, the verdict comes back on its stdout (`allocation_protocol.h`). The GUI talks to `resource_manager` the same way: commands in, `EVENT` lines out. | `worker_runner.cpp`, `manager_link.cpp` |
| M2 FIFOs | Reads Fleet's `/tmp/disaster_dispatch_fifo` (incident, team, estimated needs, or `STATUS:COMPLETED`). Writes `/tmp/disaster_resource_fifo` for Incident (`ALLOCATED`, `UNAVAILABLE`, `DEFERRED`, `RELEASED`, `LOW_STOCK`, `SHORTAGE`, `SHELTER_LIMIT`, `EMERGENCY`). Formats are in `common/communication/fifo_protocol.h`. | `resource_runtime.cpp` |
| M3 signals | `SIGUSR1` = low-stock alert, `SIGINT` = clean shutdown, `SIGUSR2` = coordinated emergency. The handler only writes one byte to a self-pipe; the signal thread does the work. | `resource_signals.cpp` |
| M4 threads | 4 allocation-update threads (non-default scheduling attribute), an inventory thread (default attributes), a dispatch-FIFO listener and a signal thread. | `resource_runtime.cpp` |
| M5 sync | `sem_t` with 3 allocation slots: at most 3 workers run at once. `pthread_mutex_t` on stock and shelter counts: checking and reserving happen in one locked step. | `resource_runtime.cpp` |

### One request, step by step

1. A request arrives from Fleet's FIFO, a GUI command or the demo, and goes into a queue. A sleeping allocation thread wakes up (condition variable).
2. **Mutex locked.** The thread checks free stock, minus the emergency reserve for non-Critical incidents, and shelter places. If anything is short, the request is `UNAVAILABLE`, nothing changes and `SIGUSR1` is raised. Otherwise it copies the Banker state, then **reserves** the units straight away, so no other thread can promise them. **Mutex unlocked.**
3. `sem_wait` takes one of the 3 slots. The worker is forked, gets the state through a pipe, runs Banker's `simulate()` and the graph's `analyze()`, and answers through the other pipe. `waitpid()` reaps it. `sem_post` frees the slot.
4. If the answer is safe, the reservation stays: `ALLOCATED`. If it is unsafe (`DEFERRED`) or the worker failed (`FAILED`), the mutex is taken again and the reservation is given back.
5. The result goes to Incident over the FIFO. The inventory thread notices items that fell to their minimum and raises `SIGUSR1`.

Reserving before the worker runs is conservative. A request checked while another is still in flight sees those units as allocated. Giving units back never makes a safe state unsafe, so a rollback cannot invalidate another grant.

### Scheduling attribute (M4)

The allocation threads are created with `PTHREAD_EXPLICIT_SCHED`, not the default `PTHREAD_INHERIT_SCHED`, and ask for `SCHED_RR`. A normal user may not use real-time policies, so `pthread_create` then fails with `EPERM`. The runtime retries with an explicit `SCHED_OTHER` attribute, and the thread switches itself to `SCHED_BATCH`. glibc's `pthread_attr_setschedpolicy` rejects `SCHED_BATCH` with `EINVAL`, which is why that step happens after creation. The Runtime tab and `--demo` print the policy the kernel reports for each thread. To see real `SCHED_RR`, run `sudo setcap cap_sys_nice+ep ./resource_manager` once.

### Coordinated Emergency Mode (Member 3 part)

The GUI starts `resource_manager` as the leader of a new process group (`setpgid`). **Activate Coordinated Emergency Mode** sends one signal to that whole group with `killpg(group, SIGUSR2)`. On `SIGUSR2` the manager:

- reserves 30% of every essential stock (water, food, medical) for Critical incidents only;
- reports shortages and shelters at 90% or more of capacity to Incident over the FIFO;
- emits `EMERGENCY` so the GUI shows the system-wide banner.

Allocation workers are in the same group. They ignore `SIGUSR2` (set before `exec`, which keeps an ignored signal ignored), so an emergency never kills an allocation in progress. If the manager is killed during emergency mode, the GUI notices with `waitpid(WNOHANG)`, reaps it, removes its FIFOs and raises a notification.

### Keeping the runtime in step with the database

The GUI sends `STOCK` and `SHELTER` lines whenever the database changes. Categories are mapped to water, food and medical, the names Fleet uses. The runtime subtracts the units it has already reserved for Fleet incidents, so a resync never hands the same units out twice. Supplies for Fleet incidents are reserved in the runtime and returned when Fleet releases the team. Shelter requests in the database keep their own approval workflow.

### FIFO details

Writers open the FIFO, write one line and close it. A FIFO reports end-of-file when its last writer closes, and a reader that reopened at that moment would lose the next message. So `FifoLineReader` (`common/communication/fifo_io.h`) keeps its own write end open, and reopens only if the FIFO is replaced. `resource_manager` opens its dispatch FIFO before it reports that it has started, so Fleet's first message is never refused. Fleet never creates the FIFO: if it is missing, the Resource Manager is not running and the message is only logged.

### M6 experiment

X is the number of resource requests (10 to 400). Y is the allocation processing time. Every count uses the same random workload (fixed seed): 4 resource types, each incident holding part of its maximum and asking for more.

| Requests | A: Banker's (ms) | B: allocation graph (ms) | Runtime with workers (ms) |
| --- | --- | --- | --- |
| 10 | 0.31 | 0.06 | 13.7 |
| 25 | 1.90 | 0.12 | 31.4 |
| 50 | 6.33 | 0.17 | 58.6 |
| 100 | 19.6 | 0.26 | 118 |
| 200 | 60.4 | 0.45 | 273 |
| 400 | 215 | 0.82 | 654 |

Measured on 2026-12-22, average of 5 runs. **Experiment** in the Resources tab re-runs it and draws the chart.

- Banker's algorithm runs a full safety check per request, and each check scans all N incidents repeatedly. Doubling the requests roughly triples or quadruples the time.
- The graph check is one pass over all edges plus a cycle search, so it grows about linearly. It only detects a deadlock that already exists; it does not prevent one.
- The runtime column adds a real `fork` and `exec` per request, 3 at a time. Process creation, about 1.5 ms per request, dominates at small N. Banker's share grows with N: about a third of the total at 400 requests.
