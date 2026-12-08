#!/usr/bin/env bash
# Compile les 3 noeuds C. A lancer dans un terminal MSYS2 UCRT64 (Windows) ou sous Linux.
set -e
cd "$(dirname "$0")/nodes"
for n in node_a_vols node_c_sched node_d_passagers; do
  echo "== compilation de $n"
  case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
      gcc -O2 -Wall $n.c -o $n.exe -static -lws2_32 -lpthread || gcc -O2 -Wall $n.c -o $n.exe -lws2_32 -lpthread ;;
    *) gcc -O2 -Wall $n.c -o $n -lpthread ;;
  esac
done
echo "OK : noeuds compiles."
