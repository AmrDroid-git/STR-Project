#!/bin/bash
# build.sh - compile les 3 noeuds C du Milestone 8 (MSYS2 / UCRT64)
# Utilisation (terminal MSYS2 UCRT64, dans le dossier mile8) : bash build.sh
#
# -static : les .exe embarquent libwinpthread, donc ils se lancent directement
# depuis PowerShell, sans avoir C:\msys64\ucrt64\bin dans le PATH.
# (si -static est impossible, on retombe sur la liaison dynamique : dans ce cas,
#  avant de lancer les .exe dans PowerShell :
#     $env:Path = "C:\msys64\ucrt64\bin;" + $env:Path )
cd "$(dirname "$0")" || exit 1

compiler() {
    if gcc -O2 -Wall "$1.c" -o "$1.exe" -static -lws2_32 -lpthread; then
        return 0
    fi
    echo "[build] liaison statique impossible pour $1 -> liaison dynamique"
    gcc -O2 -Wall "$1.c" -o "$1.exe" -lws2_32 -lpthread
}

compiler node_a_vols      || exit 1
compiler node_c_sched     || exit 1
compiler node_d_passagers || exit 1

echo "Compilation OK : node_a_vols.exe node_c_sched.exe node_d_passagers.exe"
