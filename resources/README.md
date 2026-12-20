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

The application claim ceiling is independent of the [proposed xv6 syscall](../xv6/README.md). The kernel source and target revision are absent.
