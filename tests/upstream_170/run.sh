#!/usr/bin/env bash
# Run from the fork with a separate checkout of the upstream 1.70 PR.
# Usage: tests/upstream_170/run.sh /path/to/pr /path/to/FastCRC
set -euo pipefail

tests=$(cd "$(dirname "$0")" && pwd)
pr=${1:?pass the library PR checkout}
crc=${2:?pass a checkout of vinnyspb/FastCRC}/src
out=$(mktemp -d)
trap 'rm -f "$out/replay" && rmdir "$out"' EXIT
compiler=${CXX:-c++}
flags=(-std=c++11 -include "$tests/host_clock.h" -I"$pr" -I"$crc")

for protocol in 160 180 221 250; do
    "$compiler" "${flags[@]}" -DHP_PROTOCOL="$protocol" -fsyntax-only "$pr"/*.cpp
    echo "Protocol $protocol syntax OK"
done
"$compiler" "${flags[@]}" -DHP_PROTOCOL=170 -DCZ_REPLAY_V170 \
    -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$tests/replay_v170.cc" "$pr"/*.cpp "$crc/FastCRCsw.cpp" -o "$out/replay"
"$out/replay"
echo "Protocol 170 replay OK"
