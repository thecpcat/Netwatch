#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Run the same offline Netwatch checks locally and in the firmware workflow.
set -eu
cd "$(dirname "$0")/.."
export X0X_FONTSET=terminus PYTHONDONTWRITEBYTECODE=1
out=build/tests
mkdir -p "$out"
python3 tools/generate_youtube_networks.py --check
python3 -m unittest discover -s tests -p 'test_*.py'
python3 tools/netwatch_home_netflow.py --dump "$out/home.json" --script "$out/home.txt"
cmp tests/home_netflow_v9.json "$out/home.json"
cmp tests/home_netflow.txt "$out/home.txt"

# Feed original multi-record datagrams, not the simulator's token-size splits.
python3 - > "$out/packets.bin" <<'PY'
import json
import sys
from pathlib import Path

for packet in json.loads(Path("tests/home_netflow_v9.json").read_text())["packets"]:
    data = bytes.fromhex(packet["hex"])
    sys.stdout.buffer.write(len(data).to_bytes(2, "big") + data)
PY
for src in tests/*_unit.c; do
    name=$(basename "$src" .c)
    "${CC:-cc}" -I. -std=c11 -O1 -g -Wall -Wextra -Werror \
        -fsanitize=address,undefined -fno-sanitize-recover=all "$src" netflow.c -o "$out/$name"
    if [ "$name" = rec_direction_unit ]; then
        "$out/$name" "$out/packets.bin"
    else
        "$out/$name"
    fi
done

python3 fm1-base/tools/build.py . --host
for scenario in tests/*.txt; do
    echo "Running $scenario"
    build/host/netwatch_host "$scenario" build/host
done
