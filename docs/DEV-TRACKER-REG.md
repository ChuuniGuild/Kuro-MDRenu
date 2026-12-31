# Register High-End Car tracker verification

Backup save only. Keep Story Lock on, park the active personal car first and
use a fresh, unbound street car in free roam. Stay seated until completion.
Do not use Register Current Car on the same vehicle. On a refusal after
removal, reload the backup without saving. A VM fault requires a restart.
No rollback is attempted. No game run or save persistence is proven offline.

## Two class 7 captures on 1.0.2.1

The captures are 90,125 ms apart. Values below are hexadecimal unless counts.
Both have model C5DFEB180225A12A, item C26DB349, variant 30261540, plate
type 2, matching component key, full health, unlocked doors, driveable,
unbound, no owned handle and no stored-current indication. Both are mission
entities with E8=001C0F80 and mission bits 3, treated-as-mission false.
The player remains the same. Positions, target handles, last/closest handles,
entity identities and component addresses change between captures.

| Field | Hotel rental | Street |
| --- | --- | --- |
| Tracker slot 8C570222 | 0 | BCD8A25F |
| Script and runtime +20 counts | 168 | 142 |
| Compact storage counts | 22 | 17 |
| Decor 34482059 (ineligible) | true | absent |
| Instance 45EEBD7D | 8FF7FD3F | 5E0EDA45 |
| Decor 8966D371 | absent | present, zero |
| Transport 40/48/60/77 | 0/1/0/0 | 0/0/0/0 |
| Vehicle E0 | 02 | 0A |
| Entity F8 | 1E38 | 12E6 |
| Keys +10, bytes 11/12 | 00480004, 00/48 | 00084004, 40/08 |
| Registry entry 16 state / F8 | A0FFBADA / 7320 | DCDB8DB7 / 12E6 |

The owned bit stays set. Only the stolen bit changes in the vehicle window.
The stolen native follows it, while operatingStolenVeh remains false. Key
bits 14 and 22 change. Both support keys, neither needs keys or has
neverUnlocks set. Event flags stay 00010020. Force-tracker, registered,
unregistered, personal and blocked decorators are absent on both. Copying
the rental's flags would introduce a separate eligibility failure.

Each script list equals its fitted runtime list in order. They share 49
keys across cars. Storage lists share eight. The street tracker is at
zero-based runtime index 135 and storage index 15. Storage compacts nonzero
descriptor keys and cannot be joined by index. ItemDB (stride 0x68) pairs
runtime +50 with storage +20 at file offsets 3B3220 / 3B31F0 for
BCD8A25F / 2650B00F and 51CF30 / 51CF00 for 6CFDDD3E / AC17B5F3.
Only the first pair appears in the captures. Neither storage hash is a
removal argument.

Registry counts stay 17 with five detailed entries. Entries 0 through 15
are unchanged. Entry 16 changes from 36827158/AC33179C, count 145, to
C26DB349/1044926F, count 142, matching the street F8. Entry 15 is a
different property car with the same key pair, state 9A445AB4, F8 7AD0.
The rental has no live F8 match. Never identify ownership by model alone.
The entire inventory tail is identical (2,779 walked, 89 storage nodes,
348 property nodes, 13 persistent). All 441 byte44 observations match
(433 zero, eight one). Personal slot 0 has instance 81A4CA8F, state
1C1CC4D1 and byte44 zero. It is occupied in both captures.

## Evidence and live acceptance

In the story script, func_2CAF35 mask 8 returns 5 for any tracker. Mask
16 returns 6 for either locked hash. The separate func_37DAE4 reads the
tracker slot and calls removal on its nonzero hash when f_9E is set.
Method_155 (func_3B079C) has no direct locked-hash test. It checks the
entity and driveability, resolves an instance and destinations and starts
asynchronous work. Its return alone cannot prove storage.

The target PE getter RVA 04A82780 calls 04AB35E0. Removal RVA 04A8CF40
passes a two-cell handle and a runtime hash to 04AA5360, which resolves
the inventory component via 04E68150 and tails into 03D1E200. That path
checks the fitted array and record eligibility and can return early.
There is no success result. Register High-End Car accepts these hashes
and asks the engine to remove the fitted mod once.

With DevMode enabled, inspect `KuroVehicleReg_NativeDev_*.txt` for the before snapshot, immediate
slot, strip polls, fresh mid snapshot, VM result, and post-commit `storedStateRefresh`
readback. After a clear slot the same car must lose only the expected runtime and
storage keys and pass preflight again. A timeout, inconsistent read or unrelated
change stops the attempt.

After `Method_155` binds the vehicle (`evaluateDevCompletion`), both `Register Current Car`
and `Register High-End Car` invoke `VEHICLE::_UPDATE_KEPT_VEHICLE_STATE(veh, stateId, true)`
(`0x2D38D84FA78DE555`, wrapper RVA `0x04A96C00` -> `0x04A98D00` -> `0x05CAE8F0`) exactly
once so the bound `StoredVehicleState` mod array (`+0x20/+0x24/+0x28`) drops any pre-strip
tracker hash instead of resurrecting it on save/reload (as observed when saving before a
garage store or the game's 30-second keep-vehicle timer refreshed the stale snapshot).
Completion requires `detailed(b2)=1`, complete guarded readback of the stored mod array
matching the post-VM live fitted mod multiset, zero locked/removed tracker runtime or
storage hashes, empty tracker slot, intact binding, and `isStolen=0`. Any mismatch fails
closed with a do-not-save warning. Live save/reload confirmation remains required in-game.
