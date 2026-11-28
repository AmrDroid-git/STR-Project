#!/bin/bash
# build_all.sh - compile TOUS les programmes C du projet (MSYS2 / UCRT64)
# Utilisation (terminal MSYS2 UCRT64, dans le dossier projet_final) : bash build_all.sh
#
# -static : les .exe embarquent libwinpthread et se lancent directement depuis
# PowerShell (sans C:\msys64\ucrt64\bin dans le PATH). Si -static est impossible,
# repli sur la liaison dynamique (dans ce cas, avant de lancer dans PowerShell :
#    $env:Path = "C:\msys64\ucrt64\bin;" + $env:Path )
cd "$(dirname "$0")" || exit 1
ECHECS=0

# compiler <dossier> <nom> "<options>" "<bibliotheques>"
compiler() {
    local dir="$1" name="$2" opt="$3" libs="$4"
    echo "[build] $dir/$name.exe"
    if ( cd "$dir" && gcc $opt -Wall "$name.c" -o "$name.exe" -static $libs ); then
        return 0
    fi
    echo "[build]   liaison statique impossible -> liaison dynamique"
    if ( cd "$dir" && gcc $opt -Wall "$name.c" -o "$name.exe" $libs ); then
        return 0
    fi
    echo "[build]   ECHEC : $dir/$name.c"
    ECHECS=$((ECHECS + 1))
}

echo "=== Systeme integre (Milestones 7 et 8) ==="
compiler system node_a_vols      "-O2" "-lws2_32 -lpthread"
compiler system node_c_sched     "-O2" "-lws2_32 -lpthread"
compiler system node_d_passagers "-O2" "-lws2_32 -lpthread"

echo "=== Etudes des Milestones 4 a 6 ==="
compiler sched m4_sans_sync "-O0 -pthread" ""
compiler sched m4_avec_sync "-O0 -pthread" ""
compiler sched m4_bus_sem   "-O0 -pthread" ""
compiler sched m5_sched     "-O2" ""
compiler sched m6_ai_sched  "-O2" "-lm"

echo
if [ "$ECHECS" -eq 0 ]; then
    echo "Compilation OK : tous les programmes sont prets."
    echo "Etape suivante (PowerShell) : powershell -ExecutionPolicy Bypass -File .\\setup_check.ps1"
else
    echo "$ECHECS programme(s) en echec : voir les messages ci-dessus."
    exit 1
fi
