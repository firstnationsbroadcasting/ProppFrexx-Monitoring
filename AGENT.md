# Agent Guide: ProppFrexx Monitor

## Project purpose

This project provides equivalent Python (`monitor.py`) and C (`monitor.c`) applications for monitoring ProppFrexx TCP control and HOMEcast streams at the configured studios. Both default to read-only operation; `--restart` explicitly enables stream restart commands.

## Runtime behavior

- Read the TCP password from `PROPPFREXX_TCP_PASSWORD`. Never add credentials to source or documentation.
- Keep the studio addresses, port numbers, stream name, and polling interval aligned between Python and C implementations.
- `--run-once` performs one check pass; otherwise checks repeat every 30 seconds.
- `--silent-unless-restart` suppresses all routine output and healthy studio checks. Report a studio when its stream is inactive, including restart-skipped reasons and restart outcomes.
- Do not enable automatic restarts by default.
- The C application should remain POSIX/Linux compatible and compile on Ubuntu without third-party libraries.

## Change guidance

Keep the Python and C command-line options and monitoring behavior equivalent. When changing CLI options or runtime behavior, update `README.md` and this file. Verify C changes with a warning-enabled compile (`cc -std=c11 -Wall -Wextra -O2 -o monitor-c monitor.c`) and inspect `--help` output. Do not store secrets in tracked files.
