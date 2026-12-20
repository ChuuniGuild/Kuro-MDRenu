# PhoneTrace V3 live-capture module (opt-in, observe-only, host-managed)

Spec: 3 minimal cold semantic entry hooks in `src/pt/pt_sites.h` (generated from `src/pt/hooktable.csv` via `python tools/gen_pt_sites.py`):
- `H01` (`state_setter`, `0x011C4BF0`): exact 4-arg (`rcx, edx, r8d, r9d`), preserves live `AL`/`RAX`.
- `H06` (`nat_create_handler`, `0x04C22140`): exact 6-arg (`rcx, edx, xmm2 float, r9b, [rsp+0x28], [rsp+0x30]`), `void` return.
- `H13` (`call_outcome_applier`, `0x014A04D0`): exact 4-arg (`rcx, rdx, r8d, r9b`), preserves live `AL`/`RAX`.

All mid-function probes (`M01`–`M04`) and high-frequency/classifier hooks (`H02`–`H05`, `H07`–`H12`, `H14`–`H17`) were retired in V3.

> Note: **Do Not Disturb** is now a live feature in standard **Tools & Unlocks** (auto-persisted `[General] phoneDnd`, zero binary hooks). It lives in `src/dnd/` (`kuro_core`) and uses the game's official incoming-call goal-context natives (`0x61C1B6BF`) live on the script tick without a restart. PhoneTrace V3 stays strictly DevMode-only and observe-only (`enableDndHookOnly = false`, `updatePhoneDndContext(false, ...)`).

## Activation & Safety Contract

- **Strictly DevMode-only & explicit opt-in:** when `DevMode = false`, Kuro skips `bootstrapPhoneTrace()` completely (never reads `KuroMDRenu-PhoneTrace.ini`, never registers hooks, never spawns a writer thread, and never polls notifications). Even with `DevMode = true`, regular DevMode installs **zero** PhoneTrace hooks unless explicitly requested via:
  - `[General] phoneTraceEnabled = true` in `KuroMDRenu.ini` (with `DevMode = true`) -> arms `3/3` host-managed VISE hooks (`H01`, `H06`, `H13`), `-10s .. +15s` rolling window (auto-extended to `45s`), and off-thread `KuroPhoneTail.txt`.
  - `[phone_trace] enabled = 1` in `KuroMDRenu-PhoneTrace.ini` (with `DevMode = true`) -> arms `3/3` host-managed VISE hooks (`H01`, `H06`, `H13`) for passive full-session logging (`phone_trace_*.log`).
- **One-shot live-tick arming, clean DevMode-OFF teardown:** PhoneTrace V3 never installs detours inside `VISE_PLUGIN_ENTRY` and never arms hooks on INI reload (arming from dormant always requires a restart). Turning `DevMode = false` on a live INI reload triggers full verified teardown (`shutdownPhoneTrace()`: unregisters all hooks, drains in-flight callbacks, stops and joins the writer thread, and closes passive logging) so `DevMode = false` always runs with zero hooks and zero background threads; re-arming afterward requires a restart. Changing `phoneDnd` takes effect live via Goal-Context Do Not Disturb without a restart.
- **Host-managed VISE hooks (ABI 1.6+):** uses `vise::Host::register_hook` / `unregister_hook` (`"hooks"` capability) with thread suspension, 20-byte expected-prologue verification, and one-hook-per-function collision detection (`VISE_ERR_ALREADY_REGISTERED`). Fails closed cleanly on pre-0.5.2 hosts where `"hooks"` is absent (no custom live-thread `memcpy` fallback).
- **Exact-arity Windows x64 stubs only:** every detour declares the exact parameter count, float register types, and return type of the hooked function (never a generic 8-arg shim), preventing MSVC `/O2` from reusing nonexistent stack-arg slots as locals.
- **Observe-only runtime wiring:** Kuro's main plugin always keeps `H06` veto disabled so PhoneTrace V3 never alters phone behavior (even when run alongside Goal-Context Do Not Disturb v3).
- **Crash-surviving rolling tail:** while active, the writer thread flushes the last 200 events atomically (`KuroPhoneTail.txt.tmp` -> `KuroPhoneTail.txt`) every `250 ms` off the game thread.
- **Verified teardown:** `shutdownPhoneTrace()` unregisters every hook (checking every status), drains `inFlight` counters, flushes any active window and tail snapshot, and joins the writer thread. Any unregister/drain failure pins the DLL and reports the exact incomplete-teardown reason instead of claiming dormancy.

## Files

| file | what |
|---|---|
| `src/pt/pt_sites.h` | GENERATED 3-site V3 hook table (`H01`, `H06`, `H13`) with exact arity/float/return metadata — `python tools/gen_pt_sites.py` |
| `src/pt/hooktable.csv` | verified 1.0.2.1 hook catalog source CSV |
| `src/pt/pt_config.*` | module-local INI (`KuroMDRenu-PhoneTrace.ini`, section `[phone_trace]`) |
| `src/pt/pt_ring.h` | lock-free MPSC ring (Vyukov, drop-newest) |
| `src/pt/pt_rolling.*` | pure `-10s .. +15s` rolling window (45s cap, 250ms extend throttle), tail snapshot formatter, and no-rehook reload planner |
| `src/pt/pt_sha256.*` | compact SHA-256 for informational `PHN|META` provenance |
| `src/pt/pt_trace.*` | `IHookBackend` / `ViseHookBackend`, exact-arity typed stubs (`stubSet`, `stubCreate`, `stubOutcome`), all-or-nothing registration/rollback, writer thread + `KuroPhoneTail.txt` flush, verified teardown |
| `src/dnd/phone_dnd.*` | Goal-Context Do Not Disturb (v3) pure state machine + per-PID hot-reload handoff (zero binary hooks) |
| `src/dnd/vise_phone_dnd_ops.*` | Strict 1.0.2.1 VISE native adapter for Goal-Context DnD v3 (`MISC::*GOAL_CONTEXT*` + `SCRIPT::*THREAD*`) |
| `tests/test_pt.cpp` | PhoneTrace V3 unit, x64 ABI canary, seqlock, rolling window, tail, and teardown tests |
| `tests/test_dnd.cpp` | Goal-Context DnD v3 lifecycle, owner-matching, failed-teardown retry, thread-death cleanup, hot-reload handoff, and strict probe tests |
| `KuroMDRenu-PhoneTrace.ini` | sample passive-log config, `enabled=0` (default OFF) |
