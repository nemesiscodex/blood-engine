# Working on Blood Engine

Build a small, fast game engine in Blood. Optimize for the time it takes a person or an agent to make a correct change and prove it.

Read [the simulation skill](.agents/skills/blood-engine/SKILL.md) for API discovery, an exact replay, and focused checks. Run `./check` for the release check. This builds the example, tests the library, checks lint results, and compares two fresh processes.

## Public by default

This is an independent, public MIT project. Everything in a commit, issue, example, log, benchmark, and CI artifact must be suitable for public release.

- Work from this checkout and public documentation. Do not inspect or depend on downstream checkouts. Keep game code, project names, roadmaps, assets, recordings, identifiers, credentials, local paths, and internal discussions out of the repository and its history.
- Reproduce issues with small original fixtures. A downstream game may depend on this engine. The engine must never import a downstream game or require its data, accounts, editor, or infrastructure.
- Review every staged file, commit message, and author address before publishing. Never push a scratch branch, a mirror, or unreviewed history. Stop if the origin or publication rights of any material are unclear. Record compatible third-party licenses before accepting dependencies.
- Keep build output in `target/` and private working notes outside the checkout. Never commit compiler stores, binaries, generated machine reports, or credentials.

## Design for short feedback loops

- Give each public concept one name across code, CLI, documentation, and tests. Document units, ownership, and rejection behavior with `///` at the declaration so agents can query the compiled API. Keep tests in sibling `*_tests.blood` files. Use shell only to invoke tools and compare artifacts.
- Use Blood for the engine, tests, and examples. Model state with typed values. Make failure explicit and validate input at the boundary. Prefer a small public API and a runnable example to an abstraction with only a hypothetical use.
- Keep simulation independent of wall time, files, threads, sockets, and graphics. Supply ticks, seeded randomness, and ordered inputs explicitly. Preserve stable IDs, repeatable iteration, and deterministic replay. Keep mutable state under one owner.
- Give agents a way to discover inputs, run without a display, inspect a tick, and reproduce failures. Make JSON output stable and bounded. Errors should identify the input and location. Return a failing exit status for rejected inputs. Keep diagnostics separate from machine output.
- Data-only experiments should avoid rebuilding. Use isolated outputs, reversible edits, and revision checks for persisted changes. A fresh process must be able to reproduce an accepted result.
- Support macOS and Linux now. Exercise both on native machines. Keep Windows possible by isolating windowing, files, paths, input, graphics, audio, and networking behind narrow host boundaries. Use portable value formats with explicit units and byte order. Keep OS conditionals out of game rules. Mark Windows unverified until tested on hardware.

## Work on the GPU host

Keep the [optional viewer](host/README.md) independent of the core workspace. Keep projection, mesh construction and input decisions in Blood. Limit native code to the device boundary. Run `./host/check` on a native GPU, then `./host/target/viewer --smoke` in a desktop session. Compare depth on and off at the same camera. A working window alone does not verify the pixels.

## Verify every change

1. Read the pinned toolchain version. Use `blood guide`, `blood map`, and `blood show` to check contracts. Run the smallest relevant `blood test` while editing.
2. Cover the observable behavior and a failure case. Use Blood's type and effect checks, contracts, allocation budgets, and seeded tests where they express real invariants. Preserve smaller failing cases as regression tests.
3. Run the full suite, `blood check`, `blood lint`, and the example build before release. Run the built example and compare actual outputs on both supported platforms. Verify from a clean checkout with no sibling dependencies.
4. Protect steady-state tick and frame costs. Reuse storage in hot paths. Test allocation bounds and measure release binary size, build time, edit-to-verdict latency, and relevant CPU or GPU work. Time correct results, separate cold and warm runs, and compare matched inputs against main. Report regressions and measurement limits.
5. Keep the build simple. Justify new dependencies with measured benefit, portability, license, and size. Document the command that reproduces each new public behavior.
