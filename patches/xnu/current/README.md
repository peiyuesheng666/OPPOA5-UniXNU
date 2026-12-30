# Current PBAM00 core changes (not v369)

`restore_xnu_v369.sh` and `patches/xnu/series` deliberately remain tied to the
immutable v369 patch. To prepare a **later** candidate, restore v369, then review
and explicitly run `python3 scripts/pbam00/sync_sources.py --apply TARGET`.
Non-v369 `rebuild.py` checks the current driver and core overlays before make.
The manifest pins every patch and each exact pre/postimage. Unknown or partially
applied core files are rejected rather than overwritten; restore a fresh v369
source tree if recovering a partial application. There is no automatic patching
of the device and no implicit promotion of a build to hardware-tested status.

## IPC copyout diagnostics

The old `bb2sb`/`bbu` USB counters were send **attempts**, before queue acceptance.
The console now labels them `bb2sb_attempt`/`bbu_attempt`. `[IPCRX]` distinguishes:

- `dequeued`: a successful receive found a message whose sender and receiver
  audit PID **and PID version** match the recorded backboardd and SpringBoard.
  The trailer is read before any body/header conversion.
- `copied`: that receive finished with `MACH_MSG_SUCCESS` and copied at least
  the complete message proper to the user receive buffer, not merely a minimal
  error header or a truncated buffer. It does not require the entire trailer.
- `error` / `short`: a failed receive/copyout or a successful-but-short copyout.
- `last_id`: independent atomic metadata from a successful copyout. Console
  counters/metadata are individual snapshots, not a coherent transaction.

No payload inspection, task-pointer dereference, queue/timer logic change,
retry, allocation, or logging is added to the receive hot path. Final accounting
uses saved scalars only because the original helpers free `kmsg`. Ordinary trap
and kevent receives share this witness point. A message too large and left on
the queue, or an early receive error, is not counted as dequeued.

**Neither send attempt nor successful copyout proves UI consumption, identifies
an IPC payload as a touch event, or establishes visible UI response.** Tests use
synthetic audit/copyout data; a new attended phone test is still required.
