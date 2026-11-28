#!/bin/bash
# build.sh - compile les 3 noeuds C du Milestone 7 (MSYS2 / UCRT64)
# Utilisation : bash build.sh
set -e
cd "$(dirname "$0")"

gcc -O2 -Wall node_a_vols.c      -o node_a_vols.exe      -lws2_32
gcc -O2 -Wall node_c_sched.c     -o node_c_sched.exe     -lws2_32
gcc -O2 -Wall node_d_passagers.c -o node_d_passagers.exe -lws2_32

echo "Compilation OK : node_a_vols.exe node_c_sched.exe node_d_passagers.exe"
