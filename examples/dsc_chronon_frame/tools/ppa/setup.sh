#!/bin/bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
# Preserve the native logs on macOS and the GNU time summary on Linux.
measure() {
  if [[ "$(uname)" == Darwin ]]; then
    /usr/bin/time -l "$@"
  else
    /usr/bin/time -v "$@"
  fi
}
