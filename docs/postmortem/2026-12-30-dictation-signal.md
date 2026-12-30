# Bar exits on i3blocks refresh signals

The panel disappeared every few minutes and reported no X error or core. Workspace clicks stopped because no bar process remained. The pattern followed Hex dictation toggles.

An isolated read-only run died on a real-time signal, and a traced instance showed the same termination while hex-dictation was starting. `scripts/executable_hex-dictation` refreshes legacy status bars with `pkill -RTMIN+1 i3blocks` and `pkill -RTMIN+1 bar`. The bar process name matches the second command, and its default action for SIGRTMIN+1 is termination.

The panel does not draw a dictation block and already refreshes on its one-second tick. It now ignores SIGRTMIN+1 through SIGRTMIN+11 (the i3blocks refresh range used here) in `bar_start`, so a stray refresh request cannot end it. `scripts/smoke` sends SIGRTMIN+1 to the isolated process and asserts that it stays alive.

Verified after installing the rebuilt binary: the live bar kept running after SIGRTMIN+1, all four DP-2 workspace clicks focused the expected workspace, and the process is directly parented by i3. scripts/check passed.
