# Compatibility with starforge-legacy

Links this repository's real host code (`SfLink`, `Session`, `settings`) with the
real daughterboard code from a `starforge-legacy` checkout (`SfLinkNode`,
`SeatEngine`, `RhNode`) in one process, joins them with a simulated UART and a
simulated clock, and flies races
over both protocols: the binary one, and C5MK/FPVGate with the binary one blocked. No hardware and no changes to either tree.

    test/compat/run.sh [path/to/starforge-legacy]     # default: ../starforge-legacy

`host/` and `node/` hold the few ESP-IDF / Arduino names each side needs.
