#!/bin/zsh
. ~/esp/idf_env_x64.sh
cd /tmp/bridge/hw
for d in 0.55 0.70 0.90; do
  python3 -I hw.py f_$d --cut-regex 'caches off now' --cut-delay $d > f_$d.out 2>&1
done
echo done > matrix2.done
