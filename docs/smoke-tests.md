# Bar verification

Verify three separate stages. Exercise isolated inputs, qualify the same binary with read-only providers, then confirm i3 reserves space after activation.

## Before activation

- **Action** — Run scripts/check from the repository. **Expected** — Unit and provider checks pass. Xvfb observes actual pixel changes for 100 normal and 100 CPU-contended inputs. Nested i3 reserves 77, 112 and 88 pixels on the three monitors.
- **Action** — Run scripts/idle and scripts/qualify while the legacy desktop is unchanged. **Expected** — No helper executions and a passing report for the current executable. Leave the original desktop active if either fails.
- **Action** — On the original three-bar desktop, run scripts/switch prepare once before applying the managed include. **Expected** — Both ~/.config/i3/legacy-bars.conf and active-bars.conf contain the original three definitions. Neither file is tracked.

## Live ownership

- **Action** — Apply the ubuntu-h7 include with refresh-config, validate i3, then run scripts/switch blood. **Expected** — i3 reports one BloodBar per bottom dock, and only one installed process owns the session. Failure restores the original include and reloads i3.
- **Action** — Switch workspaces, enter and exit resize mode, and play or pause a song. **Expected** — Focus, mode and playback markers change immediately. A long filename retains its ending. Calendar text stays at HH:MM.
- **Action** — Toggle Hex dictation, which sends SIGRTMIN+1 to processes named i3blocks and bar. **Expected** — The installed bar keeps running and all three docks stay drawn.
- **Action** — Scroll temperature up and back, scroll gain down and back, and test the three notification modes. **Expected** — The controls use 250 K and five displayed volume points per wheel notch. The secondary bar shows Notis, Silent or DND. Restore the prior settings.
- **Action** — Run scripts/switch legacy for rollback. **Expected** — The three original i3bars return at their previous heights. The backup remains available. Only run scripts/switch blood again for a qualified build.

The nested check also loads the legacy definitions, switches to Blood and restores i3bar. i3 4.23 can accept the new config without starting a missing i3bar on reload. The switch checks the session socket and bar IDs before stopping or starting those instances.
