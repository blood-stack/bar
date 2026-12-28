# bar

**Three i3 panels. One process.** A native X11 status bar written in Blood and C.

![Four i3 workspaces on the secondary display, followed by color temperature, muted notifications, volume and the clock](assets/workspaces.png)

The previous setup ran i3bar, i3blocks and a Python wrapper on each monitor. Bar shares one snapshot across all three screens. Every block refreshes once a second. Clicks, workspace switches and playback events can update the display between ticks.

The installed panel averaged **0.127% of one CPU core** and peaked at **7.14 MiB of proportional memory** over five minutes. The [benchmark report](docs/benchmarks.md) separates that live measurement from the comparison trials and simulated input tests.

Bar targets a [specific three-monitor layout](plans/bar.md). You can build and test it without changing your i3 configuration. To use it on different hardware, start with the [output map](native/ipc.c) and [dock geometry](native/dock.c).

## Tech Stack and Why Chosen

| Layer | Job |
| --- | --- |
| [Blood 0.0.25](workspace.blood) | The [main loop](app/main.blood) schedules the next refresh against a monotonic clock. The [layout code](app/layout.blood) fits each screen independently. |
| [C bindings](native/platform.blood) and [i3 IPC](native/ipc.c) | Native libraries expose X11 and desktop events to Blood without starting a shell on each tick. |
| [Xlib, Cairo and Pango](native/dock.c) | Each dock reserves space in i3, measures the actual font and repaints only changed regions. |
| [GLib and D-Bus](native/state.c), [PulseAudio and ALSA](native/audio.c) | The same event loop follows notification state, [MPRIS players](native/media.c) and audio changes while waiting for input. |

## Install dependencies and run the tests

The tested environment is Ubuntu 24.04 with [Blood](https://github.com/anomalyco/blood) 0.0.25, Clang 19 and pkg-config. Install the development files for X11, Xrender, XRandR, Xext, PangoCairo and GLib/GIO. The linker also needs the runtime libraries for PulseAudio, its GLib adapter, ALSA and json-c.

The tests use Python 3 with D-Bus and PyGObject, dbus-run-session, i3, Xvfb, xauth, xdotool, xwininfo, xprop, taskset and the XTest development files. The screenshots use Hack Nerd Font Mono Bold at 135 DPI.

From the checkout root, run the following without sudo.

```sh
scripts/headers
scripts/build
scripts/check
```

[headers](scripts/headers) uses APT to download and extract the PulseAudio, ALSA and json-c development packages under `target/deps`. Skip it if those headers are already available. [build](scripts/build) writes `target/bar`. [check](scripts/check) rebuilds it, exercises the controls on an isolated X server and verifies that nested i3 reserves space for all three docks. These scripts take no flags.

## Day-to-Day Usage

![The smaller panel shows a single game workspace, color temperature, speaker volume and local date and time](assets/compact.png)

Click a workspace to focus it. Scroll up or down over the thermometer for ±250 K or the speaker for ±5 points on the displayed volume scale. Both X11 wheel pairs (4/5 and 6/7) work. Middle-click the speaker to switch outputs. Click the date to open a calendar. The clock shows hours and minutes.

| Output | Panel at 135 DPI | Controls |
| --- | --- | --- |
| HDMI-0 | 1920 × 88 | Workspaces, temperature, volume and calendar |
| DVI-D-0 | 2048 × 77 | Adds notification modes and a waiting count |
| DP-2 | 3840 × 112 | Adds playback controls and keeps the end of long track names visible |

The output names are compiled in. Other outputs are ignored. The desktop uses X resources, a wal palette, Dunst, yad and two external helpers, `redshift-control` and `set-dual-jack-audio`. Those helpers and the managed i3 include are specific to the original setup. There is no tray or Wayland backend.

## Commands for the reference desktop

The switch tool installs `target/bar` as `bar` in the user’s local bin directory. The binary takes no command-line flags. With a matching i3 session, set `BAR_READ_ONLY=1` to ignore clicks. Running the full application creates real dock windows. Use the isolated tests above to try it safely.

| Command | When to use it |
| --- | --- |
| `scripts/idle` | Trace a read-only instance with strace and verify that no helper starts on refresh. |
| `scripts/qualify --quick` | Run a short diagnostic with live providers on Xvfb. Requires xrdb. This cannot approve a build for installation. |
| `scripts/qualify` | With the original nine processes running, compare three pairs of five-minute trials and run a one-hour soak. |
| `scripts/switch prepare` | Save the original three bar definitions before enabling the managed include. |
| `scripts/switch blood` | Install and activate the exact binary that passed qualification. |
| `scripts/switch status` | Verify the owner and geometry of all three docks. |
| `scripts/switch legacy` | Restore the original i3bars and verify their return. |

The [switch tool](scripts/switch) checks the hostname and exact display geometry. It only supports the original host. Read the [activation and rollback checks](docs/smoke-tests.md) before adapting it.

## License

This repository does not include a license.
