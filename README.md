# bar

**Three i3 panels, one process: a native X11 status bar written in Blood and C.**

[Build](#build-and-check) · [Controls](#day-to-day-usage) · [Measurements](docs/benchmarks.md) · [Checks](docs/smoke-tests.md) · [Plan](plans/bar.md) · [Changelog](CHANGELOG.md) · [License](#license)

![Four i3 workspaces on the secondary display, followed by color temperature, muted notifications, volume and the clock](assets/workspaces.png)
*The secondary dock at 135 DPI: four i3 workspaces, colour temperature, muted notifications, volume and
the clock. A capture of the running panel on the reference desktop, not a mockup.*

## Why it exists

The previous setup ran i3bar, i3blocks and a Python wrapper on each monitor — nine persistent
processes doing the same work three times. Bar shares one snapshot across all three screens, refreshes
every block once a second, and lets clicks, workspace switches and playback events update the display
between ticks. Measured over five-minute trials on the reference desktop, median CPU fell from
**36.476%** of one core to **0.190%**, and median peak PSS from **40.69 MiB** to **6.90 MiB**.

| Trial | CPU % of one core | Peak PSS MiB | Peak RSS MiB |
|---|---:|---:|---:|
| Legacy stack (i3bar + i3blocks + Python) | 36.476 | 40.69 | 121.79 |
| Blood bar | 0.190 | 6.90 | 26.07 |

The [benchmark report](docs/benchmarks.md) separates that live measurement from the comparison trials,
the one-hour soak and the simulated input tests. A separate five-minute run of the installed panel
averaged **0.127%** of one core and peaked at **7.14 MiB** of proportional memory.

## First minute

From the checkout root, run the following without sudo. The tested environment is Ubuntu 24.04 with
Clang 19 and pkg-config, and the workspace pins Blood 0.0.26 in `workspace.blood`. Install development
files for X11, Xrender, XRandR, Xext, PangoCairo and GLib/GIO, and the runtime libraries for
PulseAudio, its GLib adapter, ALSA and json-c.

```sh
scripts/headers     # APT-download PulseAudio, ALSA and json-c headers into target/deps; skip if present
scripts/build       # writes target/bar
scripts/check       # rebuilds, drives the controls on an isolated X server, checks three nested docks
```

[headers](scripts/headers) uses APT to download and extract the three development packages. These
scripts take no flags. The tests use Python 3 with D-Bus and PyGObject, dbus-run-session, i3, Xvfb,
xauth, xdotool, xwininfo, xprop, taskset and the XTest development files; the screenshots use Hack
Nerd Font Mono Bold at 135 DPI.

## Day-to-day usage

![The smaller panel shows a single game workspace, color temperature, speaker volume and local date and time](assets/compact.png)
*The compact panel: one game workspace, colour temperature, speaker volume, local date and time.*

Click a workspace to focus it. Scroll over the thermometer for ±250 K or the speaker for ±5 points on
the displayed volume scale; both X11 wheel pairs (4/5 and 6/7) work. Middle-click the speaker to
switch outputs, click the date to open a calendar. The clock shows hours and minutes.

| Output | Panel at 135 DPI | Controls |
|---|---|---|
| HDMI-0 | 1920 × 88 | Workspaces, temperature, volume and calendar |
| DVI-D-0 | 2048 × 77 | Adds notification modes and a waiting count |
| DP-2 | 3840 × 112 | Adds playback controls and keeps the end of long track names visible |

## Tech Stack and Why Chosen

| Layer | Where it lives | Job |
|---|---|---|
| Blood | `app/main.blood`, `app/layout.blood` | The workspace pins **0.0.26** in [`workspace.blood`](workspace.blood); the recorded benchmark trials ran on 0.0.25. The main loop schedules the next refresh against a monotonic clock, and the layout code fits each screen independently. |
| [C bindings](native/platform.blood) and [i3 IPC](native/ipc.c) | `native/` | Native libraries expose X11 and desktop events to Blood without starting a shell on each tick. |
| [Xlib, Cairo and Pango](native/dock.c) | `native/dock.c` | Each dock reserves space in i3, measures the actual font and repaints only changed regions. |
| [GLib and D-Bus](native/state.c), [PulseAudio and ALSA](native/audio.c) | `native/` | The same event loop follows notification state, [MPRIS players](native/media.c) and audio changes while waiting for input. |

## Commands for the reference desktop

The switch tool installs `target/bar` as `bar` in the user's local bin directory. The binary takes no
command-line flags. With a matching i3 session, `BAR_READ_ONLY=1` ignores clicks; running the full
application creates real dock windows, so try the isolated tests above first.

| Command | When to use it |
|---|---|
| `scripts/idle` | Trace a read-only instance with strace and verify that no helper starts on refresh. |
| `scripts/qualify --quick` | Short diagnostic with live providers on Xvfb. Requires xrdb; cannot approve a build for installation. |
| `scripts/qualify` | With the original nine processes running, compare three pairs of five-minute trials and run a one-hour soak. |
| `scripts/switch prepare` | Save the original three bar definitions before enabling the managed include. |
| `scripts/switch blood` | Install and activate the exact binary that passed qualification. |
| `scripts/switch status` | Verify the owner and geometry of all three docks. |
| `scripts/switch legacy` | Restore the original i3bars and verify their return. |

The [switch tool](scripts/switch) checks the hostname and exact display geometry: it only supports the
original host. Read the [activation and rollback checks](docs/smoke-tests.md) before adapting it.

## Limits

- Bar targets one [three-monitor layout](plans/bar.md). Output names are compiled in; other outputs are ignored.
- The desktop side expects X resources, a wal palette, Dunst, yad and two external helpers,
  `redshift-control` and `set-dual-jack-audio`, which are specific to the original setup.
- There is no tray, no Wayland backend and no installer for other hardware; to port it, start with the
  [output map](native/ipc.c) and [dock geometry](native/dock.c).

## License

This repository does not include a license.
