#!/bin/sh
# Plasma data engine helper: queries the lightweight applet payload from the daemon
# and falls back to the cached snapshot without starting a direct provider refresh.
exec aium-ctl applet-json "$@"
