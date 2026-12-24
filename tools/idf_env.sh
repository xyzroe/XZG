#!/bin/bash
# Native arm64 ESP-IDF environment for this project.
#
# Usage (from any shell):
#   arch -arm64 /bin/bash -c '. tools/idf_env.sh && idf.py build'
#
# Why: Intel Homebrew in /usr/local/bin (bash, cmake, ninja, python3.12, git) is x86_64.
# If it leaks into PATH, IDF tools/venv get installed or run under Rosetta and break.
# Override defaults with IDF_PATH / XZG_PYTHON_DIR / XZG_NODE_DIR if needed.

if [ "$(uname -m)" != "arm64" ] || [ "$(sysctl -n sysctl.proc_translated 2>/dev/null)" = "1" ]; then
    echo "idf_env.sh: must run natively on arm64 (use: arch -arm64 /bin/bash)" >&2
    return 1 2>/dev/null || exit 1
fi

: "${IDF_PATH:=$HOME/esp/v6.1/esp-idf}"
: "${XZG_PYTHON_DIR:=/Library/Frameworks/Python.framework/Versions/3.13/bin}"
: "${XZG_NODE_DIR:=$HOME/.nvm/versions/node/v20.18.3/bin}"

export PATH="$XZG_NODE_DIR:$XZG_PYTHON_DIR:/usr/bin:/bin:/usr/sbin:/sbin"
export IDF_PATH

if ! . "$IDF_PATH/export.sh" >/dev/null 2>&1; then
    echo "idf_env.sh: export.sh failed, run: . $IDF_PATH/export.sh   for details" >&2
    return 1 2>/dev/null || exit 1
fi
