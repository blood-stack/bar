# Bar — native Blood replacement for i3bar

Build one process for three bottom docks. Preserve behavior, refresh all providers every second, then prove resource and latency budgets before enabling on ubuntu-h7. Approved 2026-12-27. No publication target configured.

## Source and decisions

Read-only behavior reference: ~/linux-config main bacf0377810dc4de806f26d034f6a6a8adf5cafd, dot_config/i3/config.tmpl, dot_config/i3blocks/{i3blocks*.conf*,scripts/executable_*}, tests/test_i3blocks_*.py, tests/test_redshift*.py and tests/test_dual_jack_audio.py. Reimplement behavior, no third-party source imports. Live i3 4.23 at 135 dpi. AMD Ryzen 5 5500 preliminary 30 s /proc CPU delta including reaped children 31.86% of one core, PSS 40.73 MiB, RSS 115.47 MiB for 9 persistent processes. Never treat this sample as a release trial.

| Output | Size at 135 dpi | Hack Nerd Font Mono Bold | Right blocks in order |
|---|---|---|---|
| HDMI-0 | 1920×88 | 35.6 | Temperature, volume, calendar |
| DVI-D-0 | 2048×77 | 30 | Temperature, DND, volume, calendar |
| DP-2 | 3840×112 | 46.2667 | Temperature, volume, music, calendar |

Preserve workspace markup, colors, mode indicator, wheel behavior, icon gaps, 15/25 px right padding, no tray, alpha cc and HH:MM. One shared state, immediate input, absolute monotonic ticks, bounded data and no polling subprocesses. User chose all layers and live cutover only after passing gates. Existing user-action controllers may run asynchronously.

## Prior art

| Repo | Stars | Language | Pushed | License | Study only | Avoid |
|---|---:|---|---|---|---|---|
| i3/i3 | 10655 | C | 2026-11-01 | BSD-3-Clause | i3bar/src/xcb.c:1752 dock struts | tray code |
| polybar/polybar | 15406 | C++ | 2025-09-24 | MIT | src/components/bar.cpp:565 placement | module framework |
| greshake/i3status-rust | 3167 | Rust | 2026-12-26 | GPL-3.0 | src/blocks/music.rs:294 owner events | copying source |

## Contract and progress

Blood 0.0.25. Pure barcore owns policy, app owns scheduling, layout and dispatch. barnative owns C ABI handles, X11, IPC, audio and bus IO. See native/bar.h for native contract once bootstrapped. Keep callbacks nonblocking, never evaluate data as code. Commands below unverified until recorded. For each card reproduce the spec failure first, implement, rerun and record evidence. File pairs include sibling tests. Only change owned files. Parent integrates and commits.

| Card | Files | Depends | Contract and RED case | Done-check | Commit |
|---|---|---|---|---|---|
| [x] baseline | scripts/bench, scripts/test_bench.py | – | /proc totals include reaped CPU, missing PID invalidates run | python3 scripts/test_bench.py | test: measure bar process trees |
| [x] bootstrap | workspace.blood, package manifests, scripts/build, native/bar.h | – | pin and link bar.main | scripts/build | build: pin Blood workspace |
| [x] scheduler | app/main.blood, core/model.blood pair | bootstrap | next deadline skips missed ticks, no drift | blood test core/model_tests.blood | feat: schedule shared snapshots |
| [x] dock | native/dock.c, native/test_dock.c | bootstrap | ARGB bottom struts on offset outputs, expose and button delivery | scripts/smoke | feat: draw X11 docks |
| [x] workspaces | native/ipc.c, app/layout.blood | dock | i3 workspace changes, reconnect, urgent and mode | scripts/smoke | feat: follow i3 events |
| [x] layout | app/layout.blood, core/layout.blood pair | scheduler | Pango fit, media suffix, compact date then hide music before volume | blood test core/layout_tests.blood | feat: fit status to screens |
| [x] temperature | native/state.c, core/model.blood pair | scheduler | 150 K wheel, clamp 1000–6500, ordered steps | scripts/smoke | feat: preserve temperature clicks |
| [x] audio | native/audio.c, native/test_audio.c | bootstrap | pulse hardware fallback, ALSA Front/Surround, 5 point steps to 300% | scripts/check | feat: subscribe to audio |
| [x] notifications | native/state.c, app/main.blood | scheduler | pause count and three modes | scripts/smoke | feat: preserve DND |
| [x] media | native/media.c, native/test_media.c | bootstrap | only eligible MPRIS players, stale target refused | scripts/check | feat: follow media |
| [x] calendar | native/state.c, app/main.blood | scheduler | local date, HH:MM, anchored yad | scripts/smoke | feat: render clock |
| [x] integration | scripts/smoke, scripts/check | all providers | isolated X11 and mock services, input storms and provider stalls | scripts/check | test: exercise desktop |
| [x] optimize | scripts/bench, docs/benchmarks.md | integration | 3 alternating 300s trials after 30s warmup, 1h soak | scripts/bench | perf: verify release budgets |
| [x] cutover | scripts/switch, managed i3 template, docs/smoke-tests.md | optimize | validate rendered config, apply, reload, check docks, restore legacy on failure | scripts/switch | feat: activate Blood bar |

## Worker prompt

- Target. Implement one card. Raw inputs are the scripts, tests and live measurements above. Close the child CPU accounting gap, use monotonic timestamps, judge by independent tests.
- Success Criteria. Card done-check and full gates before activation.
- External Context. Card files plus native/bar.h and the named upstream behavior sources.
- Optimized Prompt. See prompts/bar-card.md. Substitute the card name for CARD.
- Adapter Notes. Use opendesign/deepseek-v4.1-flash-eco in an isolated checkout. Launch from its root with the following Bash command for each card (set CARD to its table name).

    opencode run -m opendesign/deepseek-v4.1-flash-eco "$(sed "s/{{CARD}}/$CARD/g" prompts/bar-card.md)"

- Eval Set. Missed ticks, burst input, malformed markup, stalled players, reconnect, incomplete trial. No model comparison claimed.
- Optimization Log. Require output evidence and no shortcuts on performance. Exclude new widgets and redesign.
- Residual Risks. Missing development headers, Pango glyph fallback, CPU contention, external helper latency, live output offsets.

## Release and rollback

Gate each idle run on ≤1% of a core, ≤25 MiB PSS, no periodic spawns. Record RSS, peaks, wakeups, jitter, p95 input-to-paint ≤50 ms, zero dropped clicks and one hour of stable memory. Test synthetic providers before real desktop. No release on partial evidence. Preserve original managed bar definitions and other hosts. Revert to them, refresh-config and reload i3 if live verification fails.

### Parallel native work

Workers branch from the interface commit. dock owns native/dock.c and native/test_dock.c, media owns native/media.c and native/test_media.c, audio owns native/audio.c and native/test_audio.c. Each builds its own standalone harness with GLib and the corresponding libraries before parent integration. No other shared writable paths. Main owns the remaining cards.

### 2026-12-27 implementation evidence

The isolated provider branches were integrated, with follow-up fixes for gain quantization, Pulse operation ownership, long browser argument lists and offset output reservations. The internal dock API takes the calculated panel rectangle. The IPC adapter converts output rectangles once. Current release candidate passed scripts/check, including 4 Blood unit tests, 84 media assertions, 53 X checks, 200 pixel responses and nested i3 reservations. The original five-minute baseline in target/baseline.jsonl reached 28.6958% CPU and 41690 KiB final PSS. Remaining gates are the timed release run and verified live cutover. Full evaluation uses scripts/qualify, which drives scripts/bench. No remote is configured for this repository.

### Integrated provider and switch tests

The live read-only idle trace passed with zero helpers. Private X11 + session D-Bus + i3 IPC tests passed with a hung player, changed track, DND controls, i3 reconnect and serialized Redshift actions. The input harness compares real X pixels on an isolated display. scripts/switch uses a host-scoped i3 include and a local backup of the three original definitions. The bmoi renderer rejected an unknown flag even on the alternate hostname, so no new template data variable is required. The three switch tests passed. The timed candidate remains unchanged.

### Rollback rehearsal

Nested i3 4.23 accepted the new bar configuration on reload without starting its processes. Added a socket-scoped reconciliation step to scripts/switch and extended scripts/nested to exercise removal and restoration. PASS i3bar to Blood and back using the host include. Do not rely on reload alone.

### Live verification

scripts/qualify exited 0. The three pairs and one-hour results are in docs/benchmarks.md. scripts/idle independently verified zero refresh helper executions. Both rendered configurations passed i3 -C. The managed conditional applies only on ubuntu-h7. scripts/switch legacy restored three i3bars, then scripts/switch blood restored all three BloodBar docks. ps confirmed one process directly under i3 after the explicit exec correction. The binary matches the release digest. Physical device actions were not triggered on the user's session.

### Signal hardening (2026-12-30)

The panel exited repeatedly with no X error. Traced runs showed termination on SIGRTMIN+1 while hex-dictation started; that helper refreshes processes named `bar` with `pkill -RTMIN+1`. `bar_start` now ignores SIGRTMIN+1 through SIGRTMIN+11 and `scripts/smoke` asserts the process survives a real SIGRTMIN+1. The rebuilt binary is installed, live SIGRTMIN+1 delivery left the panel running, DP-2 workspace clicks focused 1, 3, 4 and 11, and the process is directly parented by i3. scripts/check passed.

### Delivery

Dotfiles commit 3677de98 was verified at origin/main. The Blood checkout has no configured upstream. The live confirmation measured 0.1267% of one core and 7.14 MiB peak PSS over 300.001 seconds. Final scripts/check and scripts/switch status both exited 0 and the rebuilt executable matched the installed bytes. Rollback remains scripts/switch legacy. On this host preserve the active and backup includes along with the locally installed binary.
