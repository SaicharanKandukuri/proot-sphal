#!/bin/sh
set -eu
exec env LD_LIBRARY_PATH="$KWIN_LIBS" "$HOME/kwin-x11-tfp/build/bin/kwin_x11" "$@"
