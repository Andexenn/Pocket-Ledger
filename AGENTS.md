# AGENTS.md

PocketLedger is a small C++17 learning project: a ledger core whose 11 C++
concepts are each covered by a unit test and a benchmark row, a 4-route Drogon
API that exists only to practise plugin/advice, and a Mini-SIP diagnostic server
on Boost.Asio. `README.md` is the source of truth for scope, domain, API,
concept map, and plan.

No frontend. No Chart.js. No CORS. No one-endpoint-per-lab.

## State

Issues #1-#5 are implemented: CMake/presets, `domain`, `store` with
`InstrumentedStore`, `LedgerService`, `Aggregator`, `HashTable`,
`TransactionIndex`, instrumentation/concurrency modules, the GoogleTest suite,
and the map/hash/thread benchmark rows. The HTTP, SQLite, and Asio adapters are
specified in README §3 but are not implemented yet. `src/` exists; keep it
matching the structure in README §11.

## Gate

`no-deps` is the merge gate: configure, build, and test must pass **without**
Drogon or Boost.

```
cmake --preset no-deps
cmake --build --preset no-deps
ctest --preset no-deps
```

Run the `asan` preset for any new core module and its test. ASan/TSan run under
Linux/WSL; MinGW on Windows does not support them.

Every new concept module ships with: one test in `tests/test_core.cpp` and one
row in `pocketledger_bench` (or an explicit note that it has no metric).

## Build rules

- C++17, namespace `pocketledger`. Headers in `include/pocketledger/`, sources
  in `src/`.
- Target-based CMake only. Flags live on `pocketledger_options`.
  No global `include_directories` / `link_libraries`.
- Optional deps: `find_package(... QUIET)`. If missing, print `STATUS` and skip
  the target. A missing optional dep never triggers `FATAL_ERROR`.
- Tests use GoogleTest, test-only. CMake prefers a system `GTest` and falls back
  to FetchContent v1.15.2; core never links or includes it.
- One concept, one module, one test. No test, no merge.
- Sanitizers: ASan/UBSan for core and tests, TSan for the concurrency module.

## Layering

- `pocketledger_core` (domain, store, app, core) links only `Threads`: no
  `drogon/`, no `boost/`, no `json/json.h`. It is the only thing `no-deps`
  builds, so an accidental web/net include breaks the gate immediately.
- `pocketledger_http` is the only place Drogon/JSON types appear (4 endpoints,
  codec, envelope, plugin, advice). `pocketledger_asio` is the only place
  Boost.Asio and SIP types appear.
- Controllers, filters, and plugins are Drogon singletons. No per-request
  members; per-request state goes in `req->attributes()`; the service comes from
  `app().getPlugin<LedgerPlugin>()`.
- `LedgerService` is concrete and returns `Result<T>` / `Status`; only
  `envelope` maps `ErrorCode` to an HTTP status. No exception crosses a Drogon
  callback.
- Add a `virtual` interface only when two real adapters exist. The store is the
  one seam that qualifies (`MemoryStore`, `InstrumentedStore`).
- The SIP server is an adapter over `sip::parse` + `SessionManager`; keep
  framing, state transitions and timing testable without a socket.

## Editing rules

- `README.md` is the single source of truth. Update it in the same change as
  code; do not create parallel docs.
- Keep claims grounded: no invented latency/throughput numbers, no
  microservice language. Benchmark output is printed, not asserted in docs.
- The concept map in README §5 is the checklist: a concept is done when its
  test passes and its benchmark row runs.

## Where things live

- Scope, domain, API: README §1–4.
- Architecture, layering, Drogon/SIP idioms: README §3.
- Concept → module → test → bench: README §5.
- CMake, GDB, SIP acceptance, scripts: README §8.
- Build commands: README §9.

## Done

- `no-deps` build and `ctest` pass with all concept tests listed.
- `asan` build and smoke test are clean (Linux/WSL).
- SIP: ten scripts in `scripts/` exit 0; call flow matches RFC 3261
  (`INVITE → 100 → 180 → 200 → ACK`, no response to ACK, CANCEL → 200 + 487);
  no crash under ASan; no session leak.
- README updated; no fact duplicated across docs.
