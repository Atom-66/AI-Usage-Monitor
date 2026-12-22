#!/bin/sh
# Plasma data engine helper: queries the daemon and falls back to cached snapshot.
exec aium-ctl snapshot --json "$@"
