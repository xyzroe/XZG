#!/bin/zsh
. ~/esp/idf_env_x64.sh
cd /tmp/bridge/hw
python3 -I hw.py c1_selfcopy_mid --cut-regex 'copying the bridge to app0' --cut-delay 8 > c1.out 2>&1
python3 -I hw.py c2_download_mid --cut-regex 'downloading http' --cut-delay 4 > c2.out 2>&1
python3 -I hw.py c3_finisher_app0 --cut-regex 'caches off now' --cut-delay 1.5 > c3.out 2>&1
python3 -I hw.py c4_after_erase --cut-regex 'ERASE_LEGACY ok' --cut-delay 0.2 > c4.out 2>&1
echo MATRIX_DONE > matrix.done
