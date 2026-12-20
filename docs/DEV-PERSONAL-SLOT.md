# Personal slot refusal for both registration actions

## What the captures establish

The old experimental v5.1 direct add created the blocking item. Match the
full inventory GUID, vehicle item, instance and stored-state ID across
these reports. No player-specific identifier is needed in the code.

* Dec 16, ForcedFinalAttemptFailed, 21:23:32 and 21:23:37. The live state
  already exists. NativeV51 run 1 submits a new slot 0 child and binds it
  with byte +0x44 clear. Run 2 reuses that GUID. At 21:31:04 the state
  still exists. The 22:00:23 and 22:01:53 vehicle dumps retain the child
  but lack its state. The exact event that dropped the state is unknown.
* Dec 17, ParkCarFirstBug. All three refusals select that same child.
  Its flags change from 0x830 to 0x30 while byte +0x44 stays clear and
  its metadata state ID is absent from all 17 registry rows. The SUV is
  already in property storage. A null owned handle alone proves little.
* ReloadSaveWithSUVout. The SUV occupies personal slot 2 with +0x44 set
  and a matching state, then returns to property storage. Slot 0 persists
  in both dumps. The owned handle remains nonzero even in the latter.
* RevertedToBaseTestSave. The stale child is absent. The count is 12/15
  instead of 13/15. Both reports refuse the active SUV in slot 3. Later
  registration success was reported separately.

The original preflight stops at the first different instance owned by the
character. This explains both the repeated prompt and the hidden SUV.
There is no evidence of impound or destruction in these reports.

## Script evidence on 1.0.2.1

In shared.cs 603344-55, the character-specific f_48 comes from func_06E0E4.
For Jason, that lookup checks the returned child's f_28 flag before owner
(20137-20210). See DEVELOPING.md for the inventory +0x44 evidence. The
special wildcard lookup skips this check. The registry ID is at +0x10.

In gamemodes.story000.cs, Method_155 checks manager records and the
character's cached f_48 (220327-420). Its standard store goes through
func_3A4394 (220588-89, 216565-74) and shared.func_06E906 (20405-47).
Method_42 (shared.cs 517151-251) picks the first declared slot with a
nonpositive child count. That is a separate lookup. A clear flag does
not establish that slot 0 is free. The SUV in slot 2 is consistent with
this distinction. It does not prove a new registration would be safe.

## Shared behavior and verification boundary

Report a possible stale Jason slot 0 only for a non-story instance with
a GUID, item and nonzero state ID, clear +0x44 and no match in a nonempty
registry with all rows readable and nonzero IDs. Preserve other blockers
and prioritize a separate active car. Refuse even on a matching target
instance. Keep the hybrid empty-slot requirement on initial and post-strip
checks. No deletion, count discount, automatic repair or new permission
to invoke Method_155. Both Register Current Car and Register High-End Car use this check.

Use a known clean backup predating the direct add. On disposable copies
only, verify the SUV prompt first, then the stale warning after parking,
with no initial tracker removal or VM call. Compare against the clean
save. Before considering a bypass, verify manager f_48 and f_18, actual
child counts and destination, then ownership and state persistence across
parking and reload. These runtime checks remain open.

## Locked-tracker save and reload observation

One class 7 capture on 1.0.2.1 added one Jason slot 0 item with 24 children.
Instance `0x1E1C7B8B` referenced the existing unique state `0x5CF9480A`.
The item retained byte 44 set to 1, matching entity binding, personal flag
and empty tracker slot through reload. Four siblings under property entry
`0x25797657` were present beforehand and unchanged. At five minutes the
entity handle differed and the registered/unregistered decorators read
0/1. Both were absent again after reload. The captures do not explain
that transient change or justify rewriting decorators. They do not test
the stale-slot refusal on a damaged save.
