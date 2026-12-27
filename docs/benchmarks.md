# Performance measurements

Reproduce the release comparison on the three-monitor i3 desktop with scripts/qualify before enabling Blood. Keep the same legacy processes alive throughout the comparison. Use scripts/idle to verify there are no helper executions on the refresh path.

## Method

AMD Ryzen 5 5500, Ubuntu 24.04, i3 4.23, 135 DPI, 2026-12-27. Each pair samples the legacy stack and then Blood for 300 seconds each after separate 30-second warmups. The Blood executable also runs continuously for a one-hour soak after warmup. Its Xvfb display mirrors the live i3 socket and X resources, with real read-only status providers. The legacy stack runs on the real X server. These are application costs. X servers, the compositor and independent desktop services are outside the measured process sets.

scripts/bench sums user and system ticks including reaped child CPU across the nine persistent legacy processes or the Blood process, normalized to one core. PSS and RSS are sums from smaps_rollup sampled every second. Short-lived helper memory may be missed. Task schedule counts from schedstat are a wakeup proxy. The timing log records actual monotonic tick lateness. scripts/smoke measures input-to-changed-pixel latency through XTest and XGetImage in an isolated fixture, including one run contending for a single CPU. It does not measure physical scanout or external controller completion.

## Preliminary observations

The first 300-second baseline finished at 28.6958% CPU and 41690 KiB PSS. A 12-second read-only Blood diagnostic measured 0.2499% CPU and 6911 KiB peak PSS. Only full trials qualify an executable.
