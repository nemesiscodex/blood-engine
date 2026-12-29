---
name: blood-engine
description: Find a Blood Engine API, reproduce a simulation at a specific tick, diagnose rejected input, verify a change to timing or replay, or make a game's frames, loading or memory cheaper.
---

# Work on a simulation

Run commands from the repository root. Start with a seed, an exact tick, and one expected difference. Keep the input fixed while changing code.

## Find the owner

| Question | Command |
| --- | --- |
| What is public? | `blood --json map --sig 'engine.*'` |
| What does a step promise? | `blood --json show --docs engine.Timeline.step` |
| What calls it? | `blood show --callers engine.Timeline.step` |
| Which way do dependencies run? | `blood --json map --deps` |

The library checks time and input order. The caller supplies actions and owns the state they change. Read [the counter example](../../../example/counters.blood) for the boundary.

## Reproduce an observation

```sh
mkdir -p target
blood build example.main --release -o target/example
target/example --seed 42 --tick 11
target/example --seed 42 --tick 12
```

Expect totals of 35 and 27 at tick 11, then 39 and 29 at tick 12. Each invocation starts at zero. Reuse the same binary when changing only the seed or requested tick. For a code edit, keep the original executable under a separate name and rebuild.

If a comparison fails, find the first different tick. Compare the submitted batch first, then acceptance, then state. Indexes in an input error start at zero. A rejected batch leaves the previous tick intact. Fix the batch and retry it before applying any action. If a failure is intermittent, preserve the failing seed and the smallest input sequence that still triggers it.

## Save a failure

```sh
target/example --record --seed 42 --tick 600 >target/baseline.json
target/example --verify <target/baseline.json
```

Keep the baseline unchanged and verify it with the candidate binary. A mismatch prints one JSON diagnostic on stderr. `expected` comes from the recording, `actual` from replay. A missing observation has a null value. Check the first difference even when the final totals match.

## Record a visual change

Use [the recording guide](../../../host/RECORD.md) and the consuming game's
record command. Keep all game captures in that project's ignored output folder.
For repeatable comparisons use the same script, seed, camera, tick rate and
resolution. Check the decoded picture and sound at the first changed tick.
Report total wall time through the final MP4, plus any first build separately.
Use `./host/record-check` for public tests with synthetic frames and sound.

## Make a game faster

Read [the speed guide](../../../host/PERFORMANCE.md) before you change a shader, a mesh, loading or
memory. Take the suspect out and time that first. Check its list of what did not pay before you try an
idea. Time a Mac and a desktop GPU separately.

## Prove the fix

Run `blood test engine/timeline_tests.blood` for ordering or `blood test engine/time_tests.blood` for deadlines. Exercise the rejected case as well as the successful case. For a hot path, keep allocation budgets on a private test wrapper with setup outside the measured call.

Run `./check` before handoff. Record the revision, compiler, platform, exact input, expected and actual results, and any checks still open. Do not change expected totals to silence a failure.
