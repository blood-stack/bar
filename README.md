# Bar

A single Blood 0.0.25 process draws three bottom panels on the ubuntu-h7 i3 desktop. It replaces i3bar, i3blocks and the Python layout wrappers. The clock retains minute precision. All data refreshes each second, and subscribed events and clicks can update the screen between ticks.

## Build and verify

On Ubuntu 24.04 use Blood 0.0.25, Clang 19, pkg-config, X11/Xrender, PangoCairo, GLib/GIO, ALSA, PulseAudio with its GLib adapter, and json-c. Run these from the checkout. The header helper downloads Ubuntu development packages into ignored target/deps. It does not install software system-wide.

    scripts/headers
    scripts/build
    scripts/check

The test suite needs Python 3 with dbus and GI, Xvfb, xauth, xdotool, XTest development files, xwininfo, xprop, i3, D-Bus and taskset. It runs in disposable displays with mock controls. Read [smoke checks](docs/smoke-tests.md) before activation.

| Layer | Evidence | Role |
|---|---|---|
| Blood | app/main.blood, app/layout.blood, core/ | Deadlines, input policy, slider mapping and layout |
| X11, Cairo and Pango | native/dock.c | Dock windows, bounded text cache, alpha and damaged areas |
| i3 IPC | native/ipc.c | Output and workspace geometry, focus and mode |
| GLib, GIO, ALSA and PulseAudio | native/state.c, native/media.c, native/audio.c | Main context, Dunst, MPRIS, jack and gain state |

## Qualification and use

The target is this desktop's HDMI-0, DVI-D-0 and DP-2 at Xft.dpi 135. Other outputs are ignored. It uses the current Hack Nerd Font Mono Bold fonts, X resources, wal palette, Dunst, yad, redshift-control and set-dual-jack-audio. A user action can execute a controller. Idle ticks read state directly. This is a desktop-specific replacement, without a tray, general widget configuration or Wayland support.

With legacy bars still running, use scripts/idle for a read-only exec trace and scripts/qualify for the three alternating trial pairs plus the one-hour soak. The latter needs the active i3 session, strace, xrdb and a stable display layout. It measures a read-only Xvfb mirror against the live stack. Raw samples stay under target/release. A quick diagnostic, scripts/qualify --quick, cannot qualify a binary. See [benchmarks](docs/benchmarks.md).

The installed executable is ~/.local/bin/bar. Run scripts/switch status to inspect dock ownership. Use scripts/switch legacy to restore the saved bars and scripts/switch blood to activate the qualified binary. Only the matching host uses the managed include. See [the plan](plans/bar.md) for the behavior reference, build gates and known risks.
