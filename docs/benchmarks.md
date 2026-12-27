# Performance measurements

Reproduce the release comparison on the three-monitor i3 desktop with scripts/qualify before enabling Blood. Keep the same legacy processes alive throughout the comparison. Use scripts/idle to verify there are no helper executions on the refresh path.

## Method

AMD Ryzen 5 5500, Ubuntu 24.04, i3 4.23, 135 DPI, 2026-12-27. Each pair samples the legacy stack and then Blood for 300 seconds each after separate 30-second warmups. The Blood executable also runs continuously for a one-hour soak after warmup. Its Xvfb display mirrors the live i3 socket and X resources, with real read-only status providers. The legacy stack runs on the real X server. These are application costs. X servers, the compositor and independent desktop services are outside the measured process sets.

scripts/bench sums user and system ticks including reaped child CPU across the nine persistent legacy processes or the Blood process, normalized to one core. PSS and RSS are sums from smaps_rollup sampled every second. Short-lived helper memory may be missed. Task schedule counts from schedstat are a wakeup proxy. The timing log records actual monotonic tick lateness. scripts/smoke measures input-to-changed-pixel latency through XTest and XGetImage in an isolated fixture, including one run contending for a single CPU. It does not measure physical scanout or external controller completion.

## Preliminary observations

The first 300-second baseline finished at 28.6958% CPU and 41690 KiB PSS. A 12-second read-only Blood diagnostic measured 0.2499% CPU and 6911 KiB peak PSS. Only full trials qualify an executable.

## Release trials

The build at 4c15fbe has SHA-256 `276f1b2e856ef0444316d6453037ecd2c3ef4d0db8cb21093fcd459c65d93bbe`. Subsequent changes to the test harness and switch do not affect that binary.

| Trial | CPU % of one core | Peak PSS MiB | Peak RSS MiB | Task schedules/s |
|---|---:|---:|---:|---:|
| Legacy 1 | 39.9089 | 40.54 | 121.48 | 92.35 |
| Blood 1 | 0.1967 | 6.89 | 26.05 | 22.93 |
| Legacy 2 | 36.0791 | 40.69 | 121.79 | 87.56 |
| Blood 2 | 0.1900 | 6.90 | 26.07 | 22.24 |
| Legacy 3 | 36.4760 | 41.18 | 122.16 | 85.15 |
| Blood 3 | 0.1800 | 6.91 | 26.08 | 21.22 |

Each five-minute Blood trial stayed below 1% of a core and 25 MiB PSS. The median CPU fell from 36.476% to 0.190%. Median peak PSS fell from 40.69 to 6.90 MiB. The separate five-second strace check recorded only the main executable.

## Soak and responsiveness

The 3,600-second sample averaged 0.1942% of one core and peaked at 7.02 MiB PSS and 26.49 MiB RSS. Final PSS was 6.96 MiB. The open descriptor count was unchanged. No one-second deadlines were skipped. Tick lateness was 3.16 ms at p95 and 27.73 ms maximum.

In the final qualification run, 100 wheel events produced changed pixels at p95 1.499 ms. Another 100 under CPU contention measured p95 1.590 ms. These numbers apply to the synthetic controller on Xvfb. They do not establish latency for hardware applying color or sound changes.

## Installed desktop confirmation

After a live legacy rollback and reactivation, one installed process owned all three BloodBar docks with i3 as its direct parent. The same executable ran for a 30-second warmup and 300.001 measured seconds on the physical desktop. scripts/bench --pid recorded 38 CPU ticks (0.1267% of one core), peak PSS 7.14 MiB, peak RSS 25.93 MiB and 3,772 task schedules. The final dock check passed. This sample uses real providers. Synthetic input timings above remain separate.

On this machine, raw JSON Lines, timing logs and summaries are in the ignored target/release directory. The on-desktop sample is live.jsonl. Repeating the legacy comparison requires switching back first. Hardware controls were not manually exercised during the live run.
