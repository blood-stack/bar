# Fix bar wheel controls

Support the desktop's swapped wheel axes on temperature and sound. Keep normal
buttons, the 1000–6500 K range and the existing 0–100 volume display.

- [x] Inspect input mapping and dispatch. Xmodmap maps physical 4/5 to 6/7.
- [x] Reproduce with scripts/smoke, then cover 250 K and five display points.
- [x] Check providers and all docks, install with a backup, verify and review.

Both axes will adjust these blocks. Leave other clicks and the global map alone.
Restore the previous executable and relaunch if dock verification fails.

## Review and verification

Milestone `fix: handle remapped wheel buttons and step Redshift by 250 K`.
The old binary dropped 6/7. scripts/check, scripts/idle, scripts/qualify --quick
and scripts/switch status passed. Updated the running panel in place with
target/fix-wheel and retained target/bar.before-wheel for rollback. The installed
and running hashes match target/bar. Synthetic HDMI input restored both settings
after 4400–4650 K and 45–40 display points. No global remapping or i3 config
change. No fresh legacy comparison or hour-long release qualification.
Manual check left to confirm physical wheel direction on the user's mouse.
