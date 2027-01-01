#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <glib.h>
#include <gio/gio.h>
// Main GLib context only. Flag dirty after asynchronous state changes.
void bar_dirty(void);
void bar_spawn(const char *const argv[]);
void bar_audio_init(void);
void bar_audio_tick(void); // refresh all data without blocking
int bar_gain(void); // Bluetooth, hardware or default sink first channel percent, -1 unavailable
int bar_muted(void);
int bar_jack(void); // 0 generic, 1 headphones, 2 speakers
void bar_set_gain(int percent);
void bar_set_mute(int muted);

void bar_media_init(void);
void bar_media_tick(void);
const char *bar_track(void); // valid UTF8 plain text, title - artist or ""
int bar_playing(void);
void bar_media_displayed(void); // capture owner, identity after drawing
void bar_media_click(int button); // verify displayed owner, identity, capability, 15s freshness

// Draw primitives. screen 0 HDMI-0, 1 DVI-D-0, 2 DP-2. No automatic monitor discovery.
int bar_dock_init(void); // nonzero on success. Return zero on display failure
void bar_dock_set(int screen, int x, int y, int width, int height); // bottom dock rect, width=0 removes
int bar_dock_width(int screen);
int bar_measure(int screen, const char *markup); // Pango pixels
void bar_begin(int screen); // begin frame. Clear frame list
void bar_draw(int screen, int x, int width, const char *markup, const char *fg, const char *bg, int id); // center text; NULL bg transparent, id=0 inert
void bar_end(int screen); // only changed regions, flush
void bar_dock_stop(void);
// Input callback implemented by parent, root coords, id as passed to bar_draw
void bar_click(int screen, int id, int button, int root_x, int root_y);

void bar_ipc_start(void);
void bar_ipc_tick(void);
void bar_focus(int id);
int bar_workspace_count(int screen);
int bar_workspace_state(int screen, int index);
const char *bar_workspace_name(int screen, int index);
const char *bar_mode(void);
void bar_demo(void);
