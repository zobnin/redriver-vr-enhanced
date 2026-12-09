#!/usr/bin/env bash
set -eu
exec "$(dirname "$0")/../tools/prepare-enhancements.sh" --quest
