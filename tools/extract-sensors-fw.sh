#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
# extract-sensors-fw.sh: Extract Qualcomm ADSP sensor registry configuration files
# (sns_reg_config + *.json) from a local Windows DriverStore or firmware tree
# and stage them (plus generated json.lst) for macOS:
#   /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/
#
# Never commits vendor files into git; defaults output to build/sensors-fw/
# (which is listed in .gitignore).
#
# Usage:
#   tools/extract-sensors-fw.sh --win /mnt/win [--out build/sensors-fw]
#   tools/extract-sensors-fw.sh --src /path/to/driver/dir [--out build/sensors-fw]
#   tools/extract-sensors-fw.sh --win /mnt/win --check-only

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/sensors-fw"
WIN_MOUNT=""
CHECK_ONLY=0
declare -a SRC_DIRS=()

usage() {
  cat <<'EOF'
Usage: tools/extract-sensors-fw.sh [options]

Options:
  --win <mount>    Mounted Windows NTFS root (scans DriverStore/FileRepository)
  --src <dir>      Additional source directory to scan (repeatable)
  --out <dir>      Output staging directory (default: build/sensors-fw)
  --check-only     Inspect sources and print report without writing files
  -h, --help       Show this help
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --win) WIN_MOUNT="$2"; shift 2 ;;
    --src) SRC_DIRS+=("$2"); shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --check-only) CHECK_ONLY=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

declare -a ROOTS=()
if [ -n "$WIN_MOUNT" ]; then
  for sub in \
    "Windows/System32/DriverStore/FileRepository" \
    "Windows/System32/drivers" \
    "ProgramData/Qualcomm"; do
    if [ -d "$WIN_MOUNT/$sub" ]; then
      ROOTS+=("$WIN_MOUNT/$sub")
    fi
  done
  if [ "${#ROOTS[@]}" -eq 0 ]; then
    echo "error: no Windows DriverStore found under $WIN_MOUNT" >&2
    exit 1
  fi
fi

if [ "${#SRC_DIRS[@]}" -gt 0 ]; then
  for d in "${SRC_DIRS[@]}"; do
    if [ ! -d "$d" ]; then
      echo "error: source directory does not exist: $d" >&2
      exit 1
    fi
    ROOTS+=("$d")
  done
fi

if [ "${#ROOTS[@]}" -eq 0 ]; then
  # Check common Linux firmware paths if no explicit flags were passed.
  for d in \
    "/lib/firmware/qcom/x1e80100/LENOVO/83ED" \
    "/lib/firmware/qcom/x1e80100" \
    "/usr/share/qcom/x1e80100"; do
    [ -d "$d" ] && ROOTS+=("$d")
  done
fi

if [ "${#ROOTS[@]}" -eq 0 ]; then
  echo "error: no search roots specified or auto-detected. Pass --win <mount> or --src <dir>." >&2
  usage >&2
  exit 1
fi

echo "Scanning for Qualcomm ADSP sensor registry files in:"
for r in "${ROOTS[@]}"; do
  echo "  - $r"
done

python3 - "$OUT" "$CHECK_ONLY" "${ROOTS[@]}" <<'PYEOF'
from __future__ import annotations

import os
import re
import shutil
import sys
from pathlib import Path

out_dir = Path(sys.argv[1])
check_only = sys.argv[2] == "1"
roots = [Path(p) for p in sys.argv[3:]]

# Expected registry groups read by sns_tcs3408_sensor.c in Yoga Slim 7x qcadsp8380.mbn
REQUIRED_GROUPS = [
    "tcs3408_platform.config",
    "tcs3408_platform.coefficient",
    "tcs3408_platform.als.fac_cal",
    "tcs3408_platform.rgb.fac_cal",
    "tcs3408.als.config",
    "tcs3408.rgb.config",
]

NAME_RE = re.compile(
    r"(tcs3408|tcs3701|sns_|hamoa|x1e80100|83ed|qcm|sensors|ambient|als|rgb|color)",
    re.IGNORECASE,
)
CONTENT_MARKERS = (
    b"tcs3408",
    b"tcs3701",
    b"sns_reg_version",
    b"sns_als",
    b"sns_rgb",
    b"sns_tcs",
    b'"owner": "sns_',
    b'"owner":"sns_',
)
MAX_JSON_BYTES = 512 * 1024

reg_configs: list[Path] = []
json_by_name: dict[str, Path] = {}
reg_config_dirs: set[Path] = set()

def score_candidate(p: Path) -> tuple[int, int, str]:
    s = str(p).lower()
    prio = 0
    if "83ed" in s or "lenovo" in s or "yoga" in s:
        prio += 4
    if "x1e80100" in s or "hamoa" in s:
        prio += 3
    if "sensor" in s or "qcssc" in s or "qcsns" in s:
        prio += 2
    if p.parent in reg_config_dirs or p.parent.parent in reg_config_dirs:
        prio += 5
    try:
        sz = p.stat().st_size
    except OSError:
        sz = 0
    return (prio, sz, str(p))

def record_json(p: Path) -> None:
    key = p.name
    prev = json_by_name.get(key)
    if prev is None or score_candidate(p) > score_candidate(prev):
        json_by_name[key] = p

DEFAULT_SNS_REG_CONFIG = (
    "version=2\n"
    "file=output=/mnt/vendor/persist/sensors/registry/registry\n"
    "file=config=/vendor/etc/sensors/config\n"
    "file=input=json.lst\n"
    "file=hw_platform=/sys/devices/soc0/hw_platform\n"
    "file=soc_id=/sys/devices/soc0/soc_id\n"
    "file=platform_subtype=/sys/devices/soc0/platform_subtype\n"
    "file=platform_subtype_id=/sys/devices/soc0/platform_subtype_id\n"
    "file=platform_version=/sys/devices/soc0/platform_version\n"
    "file=revision=/sys/devices/soc0/revision\n"
    "file=machine=/sys/devices/soc0/machine\n"
    "file=family=/sys/devices/soc0/family\n"
)

def is_directive_reg_config(p: Path) -> bool:
    try:
        raw = p.read_bytes()
    except OSError:
        return False
    stripped = raw.lstrip()
    # Windows persists a JSON cache named sns_reg_config (starts with '{');
    # ADSP qcadsp8380.mbn sns_secure.c scans only the first 10 lines for "output".
    if not stripped or stripped.startswith(b"{"):
        return False
    if b"dir=config=" in raw or b"dir=output=" in raw:
        return False
    first10 = b"\n".join(raw.splitlines()[:10])
    return b"file=config=" in raw and b"file=output=" in first10

# Pass 1: find sns_reg_config directories first
for root in roots:
    for dirpath, _dirnames, filenames in os.walk(root):
        dp = Path(dirpath)
        for fn in filenames:
            if fn.lower() == "sns_reg_config":
                cand = dp / fn
                reg_config_dirs.add(dp)
                if is_directive_reg_config(cand):
                    reg_configs.append(cand)
                else:
                    print(f"  [SKIP] Ignoring JSON-cache sns_reg_config: {cand}")

# Pass 2: collect all JSONs next to sns_reg_config + Qualcomm sensor JSONs elsewhere
for root in roots:
    for dirpath, _dirnames, filenames in os.walk(root):
        dp = Path(dirpath)
        in_reg_tree = (dp in reg_config_dirs) or (dp.parent in reg_config_dirs)
        for fn in filenames:
            if not fn.lower().endswith(".json"):
                continue
            p = dp / fn
            try:
                st = p.stat()
            except OSError:
                continue
            if st.st_size == 0 or st.st_size > MAX_JSON_BYTES:
                continue
            if in_reg_tree:
                record_json(p)
                continue
            # Outside a sns_reg_config directory, require both a plausible path/name
            # or explicit Qualcomm sensor registry markers inside the JSON.
            if not NAME_RE.search(str(p)):
                continue
            try:
                head = p.read_bytes()
            except OSError:
                continue
            if any(m in head for m in CONTENT_MARKERS):
                record_json(p)

# Pick best sns_reg_config if multiple exist
best_reg_cfg: Path | None = None
if reg_configs:
    reg_configs.sort(key=score_candidate, reverse=True)
    best_reg_cfg = reg_configs[0]

print("")
print(f"Found sns_reg_config : {best_reg_cfg if best_reg_cfg else 'NONE'}")
print(f"Found sensor JSONs   : {len(json_by_name)}")

# Check which tcs3408 registry groups are satisfied
found_groups: dict[str, list[str]] = {g: [] for g in REQUIRED_GROUPS}
for name, p in sorted(json_by_name.items()):
    try:
        txt = p.read_text(encoding="utf-8", errors="ignore")
    except OSError:
        continue
    for g in REQUIRED_GROUPS:
        if f'"{g}"' in txt or g in txt:
            found_groups[g].append(name)

print("")
print("AMS TCS3701 / sns_tcs3408 registry group coverage:")
missing_groups = []
for g in REQUIRED_GROUPS:
    hits = found_groups[g]
    if hits:
        print(f"  [OK]      {g}  <- {', '.join(hits)}")
    else:
        print(f"  [MISSING] {g}")
        missing_groups.append(g)

if not best_reg_cfg and not json_by_name:
    print("")
    print("No sensor registry files were found.")
    print("Tips:")
    print("  1. Mount Windows NTFS (e.g. sudo mount -o ro /dev/nvme0n1p3 /mnt/win)")
    print("     and pass --win /mnt/win.")
    print("  2. On some Lenovo images, sensor JSONs live inside the Lenovo Qualcomm")
    print("     Sensor / ADSP driver package (check DriverStore/FileRepository/*qcssc*")
    print("     or *sensor* or *adsp*, or extract Lenovo's SCCM/driver installer).")
    sys.exit(1)

if check_only:
    print("")
    print("--check-only specified; no files written.")
    sys.exit(0 if not missing_groups else 0)

out_dir.mkdir(parents=True, exist_ok=True)
written_jsons: list[str] = []

if best_reg_cfg is not None:
    raw = best_reg_cfg.read_bytes().replace(b"\r\n", b"\n")
    (out_dir / "sns_reg_config").write_bytes(raw)
    print(f"\nWrote {out_dir / 'sns_reg_config'} ({len(raw)} bytes, from {best_reg_cfg})")
else:
    raw = DEFAULT_SNS_REG_CONFIG.encode("utf-8")
    (out_dir / "sns_reg_config").write_bytes(raw)
    print(f"\nGenerated standard directive {out_dir / 'sns_reg_config'} ({len(raw)} bytes)")

for name in sorted(json_by_name):
    src = json_by_name[name]
    dst = out_dir / name
    shutil.copy2(src, dst)
    written_jsons.append(name)

json_lst = out_dir / "json.lst"
json_lst.write_text("\n".join(written_jsons) + ("\n" if written_jsons else ""), encoding="utf-8")
print(f"Wrote {json_lst} ({len(written_jsons)} entries)")

if missing_groups:
    print("\nWARNING: some tcs3408 registry groups were not detected in the extracted JSONs.")
    print("Double-check your Windows DriverStore for additional *tcs3408*/*tcs3701*/*83ed* files.")

print(f"""
Next steps to install onto macOS (Yoga Slim 7x):
  1. Copy {out_dir}/ to macOS, e.g.:
       scp -r "{out_dir}" user@yoga.local:/tmp/x1e-sensors-fw
  2. On macOS, install into the kernel FastRPC firmware root:
       sudo mkdir -p /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
       sudo cp /tmp/x1e-sensors-fw/* /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/
       sudo chown -R root:wheel /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
       sudo chmod 755 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
       sudo chmod 644 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/*
       rm -rf /tmp/x1e-sensors-fw
  3. Rebuild & deploy the Kernel Collection, reboot into macOS, and run:
       tools/macos/check-als.sh
""")
PYEOF
