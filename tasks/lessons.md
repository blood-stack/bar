# Bar lessons

- Rehearse an i3 config change through both directions in a nested WM. A valid bar definition can lack a running process after reload. Verify dock class and reserved height on every output.
- Test clicks against painted pixels. Window creation precedes Pango layout and a ready X window can still lack hit regions.
- Check both X11 wheel pairs on the actual pointer map. Xvfb defaults alone miss swapped axes.
- A status panel named bar can receive real-time refresh signals aimed at i3blocks-era processes. Reproduce with a real SIGRTMIN+1 before claiming it is stable.
