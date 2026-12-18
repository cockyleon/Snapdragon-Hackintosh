#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Cross-compile arm64e (PAC00) NativeAdrenoMetalV2.bundle on Linux from
# UniXNU/NativeMetal 91d38c1 + patches/NativeMetal-91d38c1-x1e.patch
# reusing local MacOSX26.1.sdk, Apple ld64 (cctools), stub-sdk, and prebuilt Mesa archives.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OLD_WORK="$ROOT/build/stage4-native-metal"
WORK="$ROOT/build/stage4-native-metal-next"
SRC="$WORK/src"
MESA_SRC="$OLD_WORK/mesa"
MESA_BLD="$OLD_WORK/build-mesa-arm64e"
MESA_AR="$OLD_WORK/build-bundle/obj/mesa-ar"
STUB_SDK="$OLD_WORK/stub-sdk"
SDK="${X1E_MACOS_SDK:-/home/music/Documents/Github/xnulinux-dvm/toolchains/sdks/MacOSX26.1.sdk}"
CCTOOLS="${X1E_CCTOOLS_BIN:-/home/music/Documents/Github/xnulinux-dvm/toolchains/linux/toolchain/bin}"

CC="${X1E_DARWIN_CC:-/usr/lib/llvm-21/bin/clang}"
CXX="${X1E_DARWIN_CXX:-/usr/lib/llvm-21/bin/clang++}"
OBJCOPY="${X1E_OBJCOPY:-/usr/bin/llvm-objcopy}"
LD64="$CCTOOLS/aarch64-apple-darwin-ld"
STRIP="$CCTOOLS/aarch64-apple-darwin-strip"
RANLIB="$CCTOOLS/aarch64-apple-darwin-ranlib"
OTOOL="$CCTOOLS/aarch64-apple-darwin-otool"

for req in "$SRC/Cargo.toml" "$MESA_SRC/include" "$MESA_BLD/src" "$MESA_AR/libfreedreno_ir3.a" "$STUB_SDK/usr/lib/libSystem.dylib" "$SDK/System/Library/Frameworks" "$CC" "$CXX" "$LD64" "$OBJCOPY"; do
  [ -e "$req" ] || { echo "ERROR: missing required build input: $req" >&2; exit 1; }
done

OBJ="$WORK/build-bundle/obj"
BUNDLE="$WORK/NativeAdrenoMetalV2.bundle"
EXE="$BUNDLE/Contents/MacOS/NativeAdrenoMetalV2"
MAP="$WORK/build-bundle/NativeAdrenoMetalV2.map"

if [ "${SKIP_RUST:-0}" != "1" ]; then
  echo "==> [0/6] Building Rust arm64e libnative_metal_v2_ffi.a (opt-level=${RUST_OPT_LEVEL:-3})..."
  (
    cd "$SRC"
    RUSTFLAGS="-C opt-level=${RUST_OPT_LEVEL:-3}" \
      cargo +nightly build -p native-metal-v2-ffi --release \
      --target arm64e-apple-darwin -Z build-std=std,panic_unwind
  )
fi

rm -rf "$WORK/build-bundle" "$BUNDLE"
mkdir -p "$OBJ" "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources"
cp -f "$ROOT/tools/stage4-native-metal/X1ENpuOffload.hpp" "$OBJ/X1ENpuOffload.hpp"

COMMON_FLAGS=(
  -target arm64e-apple-macos15.0
  -isysroot "$SDK"
  -O2 -g -fPIC -fstack-protector-strong
)

compile_pids=()

echo "==> [1/6] Compiling air-to-nir (arm64e, NM_AIR_HAS_MESA=1)..."
AIR_FLAGS=(
  "${COMMON_FLAGS[@]}"
  -std=c++20 -DNM_AIR_HAS_MESA=1 -DNDEBUG -DHAVE_FUNC_ATTRIBUTE_PACKED=1
  -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0
  -DHAVE_PTHREAD=1 -DHAVE_TIMESPEC_GET=1 -DHAVE_STRUCT_TIMESPEC=1
  -I"$SRC/cpp/air-to-nir/include"
  -I"$SRC/cpp/air-to-nir/src"
  -isystem "$MESA_SRC/include"
  -isystem "$MESA_SRC/src"
  -isystem "$MESA_SRC/src/compiler"
  -isystem "$MESA_SRC/src/compiler/nir"
  -isystem "$MESA_SRC/src/freedreno"
  -isystem "$MESA_SRC/src/freedreno/common"
  -isystem "$MESA_SRC/src/freedreno/ir3"
  -isystem "$MESA_BLD/src"
  -isystem "$MESA_BLD/src/compiler"
  -isystem "$MESA_BLD/src/compiler/nir"
  -isystem "$MESA_BLD/src/freedreno"
  -isystem "$MESA_BLD/src/freedreno/common"
  -isystem "$MESA_BLD/src/freedreno/ir3"
  -isystem "$MESA_BLD/src/freedreno/isa"
  -isystem "$MESA_BLD/src/util"
)
for f in air_cache.cpp air_metadata.cpp air_to_nir.cpp air_to_nir_cabi.cpp bitcode_reader.cpp ir3_pipeline.cpp mtlb_parser.cpp; do
  "$CXX" "${AIR_FLAGS[@]}" -c "$SRC/cpp/air-to-nir/src/$f" -o "$OBJ/air_${f%.cpp}.o" &
  compile_pids+=("$!")
done

echo "==> [2/6] Compiling pm4-a740 (arm64e)..."
PM4_FLAGS=(
  "${COMMON_FLAGS[@]}"
  -std=c++20 -DNDEBUG
  -I"$SRC/schema/include"
  -I"$SRC/cpp/pm4-a740/include"
  -I"$SRC/cpp/pm4-a740/third_party/mesa-registers"
  -I"$SRC/cpp/pm4-a740/third_party/mesa-registers/generated"
  -I"$SRC/cpp/pm4-a740/src"
)
for f in descriptors_a740.cpp emitter.cpp gmem_a740.cpp ib_writer.cpp sysmem_3d.cpp ubwc_a740.cpp; do
  "$CXX" "${PM4_FLAGS[@]}" -c "$SRC/cpp/pm4-a740/src/$f" -o "$OBJ/pm4_${f%.cpp}.o" &
  compile_pids+=("$!")
done

echo "==> [3/6] Compiling RustPacBoundary.c & NativeAdrenoMetalV2.mm (arm64e)..."
"$CC" "${COMMON_FLAGS[@]}" -std=c11 -c "$SRC/objc/NativeAdrenoMetalV2/RustPacBoundary.c" -o "$OBJ/RustPacBoundary.o" &
compile_pids+=("$!")
"$CXX" "${COMMON_FLAGS[@]}" -std=c++20 -fobjc-arc -Wno-deprecated-declarations \
  -I"$SRC/objc/NativeAdrenoMetalV2" \
  -I"$SRC/schema/include" \
  -I"$SRC/cpp/pm4-a740/include" \
  -I"$SRC/cpp/air-to-nir/include" \
  -I"$OBJ" \
  -c -x objective-c++ "$SRC/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm" -o "$OBJ/NativeAdrenoMetalV2.o" &
compile_pids+=("$!")

failed=0
for pid in "${compile_pids[@]}"; do
  wait "$pid" || failed=1
done
if [ "$failed" != 0 ]; then
  echo "ERROR: compilation failed" >&2
  exit 1
fi

echo "==> [4/6] Applying PAC symbol renames to arm64e libnative_metal_v2_ffi.a..."
"$OBJCOPY" \
  --redefine-sym=_pthread_create=_nmb_pac_pthread_create \
  --redefine-sym=__tlv_atexit=_nmb_pac_tlv_atexit \
  --redefine-sym=_atexit=_nmb_pac_atexit \
  --redefine-sym=___cxa_atexit=_nmb_pac_cxa_atexit \
  --redefine-sym=__dyld_register_func_for_add_image=_nmb_pac_dyld_register_func_for_add_image \
  --redefine-sym=__Unwind_Backtrace=_nmb_pac_Unwind_Backtrace \
  --redefine-sym=_dlsym=_nmb_pac_dlsym \
  "$SRC/target/arm64e-apple-darwin/release/libnative_metal_v2_ffi.a" \
  "$OBJ/libnative_metal_v2_ffi_pac.a"
"$RANLIB" "$OBJ/libnative_metal_v2_ffi_pac.a"

echo "==> [5/6] Linking arm64e NativeAdrenoMetalV2.bundle via Apple ld64..."
"$LD64" -arch arm64e -bundle -platform_version macos 15.0 26.1 \
  -syslibroot "$STUB_SDK" \
  -F"$STUB_SDK/System/Library/Frameworks" \
  -F"$STUB_SDK/System/Library/PrivateFrameworks" \
  -L"$STUB_SDK/usr/lib" \
  "$OBJ/NativeAdrenoMetalV2.o" \
  "$OBJ/RustPacBoundary.o" \
  "$OBJ"/air_*.o \
  "$OBJ"/pm4_*.o \
  "$OBJ/libnative_metal_v2_ffi_pac.a" \
  "$MESA_AR/libfreedreno_ir3.a" \
  "$MESA_AR/libir3encode.a" \
  "$MESA_AR/libir3decode.a" \
  "$MESA_AR/libisaspec.a" \
  "$MESA_AR/libfreedreno_common.a" \
  "$MESA_AR/libnir.a" \
  "$MESA_AR/libcompiler.a" \
  "$MESA_AR/libmesa_util.a" \
  "$MESA_AR/libmesa_util_c11.a" \
  "$MESA_AR/libmesa_util_simd.a" \
  "$MESA_AR/libblake3.a" \
  -map "$MAP" \
  -dead_strip \
  -lSystem -lc++ -lz -lobjc \
  -framework Foundation -framework CoreFoundation -framework Metal -framework IOSurface -framework IOKit -framework IOGPU \
  -o "$EXE"

echo "==> [6/6] Rewriting Rust PAC indirect branches, stripping, and ad-hoc 4K signing..."
python3 "$ROOT/tools/stage4-native-metal/rust-pac-rewrite.py" "$EXE" "$MAP" libnative_metal_v2_ffi_pac.a
"$STRIP" -x "$EXE"

cat > "$BUNDLE/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleIdentifier</key><string>org.x1e.NativeAdrenoMetalV2</string>
  <key>CFBundleExecutable</key><string>NativeAdrenoMetalV2</string>
  <key>CFBundlePackageType</key><string>BNDL</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>CFBundleShortVersionString</key><string>1</string>
  <key>NSPrincipalClass</key><string>NativeAdrenoMetalDevice</string>
  <key>LSMinimumSystemVersion</key><string>27.0</string>
</dict>
</plist>
PLIST

python3 - "$EXE" <<'PY'
import hashlib, struct, sys
from pathlib import Path

# Attach/replace LC_CODE_SIGNATURE (SHA-256, 4 KiB pages, CS_ADHOC) supporting 16 KiB __TEXT alignment.
p = Path(sys.argv[1])
ident = b"org.x1e.NativeAdrenoMetalV2\0"
raw = bytearray(p.read_bytes())
magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved = struct.unpack_from("<IIIIIIII", raw, 0)
assert magic == 0xFEEDFACF, f"expected MH_MAGIC_64, got {magic:#x}"

off = 32
linkedit_off = None
cs_off = None
text_fileoff = 0
text_filesize = 0
first_sect_off = len(raw)
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from("<II", raw, off)
    if cmd == 0x19:  # LC_SEGMENT_64
        segname = raw[off + 8 : off + 24].split(b"\0", 1)[0].decode("ascii", "replace")
        vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, segflags = struct.unpack_from("<QQQQIIII", raw, off + 24)
        if segname == "__LINKEDIT":
            linkedit_off = off
        elif segname == "__TEXT":
            text_fileoff, text_filesize = fileoff, filesize
            for s in range(nsects):
                soff = off + 72 + s * 80
                sect_off = struct.unpack_from("<I", raw, soff + 48)[0]
                if sect_off:
                    first_sect_off = min(first_sect_off, sect_off)
    elif cmd == 0x1D:  # LC_CODE_SIGNATURE
        cs_off = off
    off += cmdsize

assert linkedit_off is not None, "missing __LINKEDIT"
if cs_off is not None:
    sig_dataoff, _ = struct.unpack_from("<II", raw, cs_off + 8)
    code_limit = sig_dataoff
    raw = raw[:code_limit]
else:
    assert 32 + sizeofcmds + 16 <= first_sect_off, "no header pad for LC_CODE_SIGNATURE"
    code_limit = (len(raw) + 15) & ~15
    raw.extend(b"\0" * (code_limit - len(raw)))
    cs_off = 32 + sizeofcmds
    raw[cs_off : cs_off + 16] = struct.pack("<IIII", 0x1D, 16, code_limit, 0)
    ncmds += 1
    sizeofcmds += 16
    struct.pack_into("<II", raw, 16, ncmds, sizeofcmds)

PAGE = 4096
n_code_slots = (code_limit + PAGE - 1) // PAGE
cd_hdr_sz = 88  # version 0x20400 (execSegBase/Limit/Flags)
ident_off = cd_hdr_sz
hash_off = ident_off + len(ident)
cd_len = hash_off + n_code_slots * 32
super_len = 12 + 8 + cd_len

# Update __LINKEDIT filesize/vmsize and LC_CODE_SIGNATURE BEFORE hashing page 0
le_vmaddr, le_vmsize, le_fileoff, le_filesize = struct.unpack_from("<QQQQ", raw, linkedit_off + 24)
new_le_filesize = (code_limit - le_fileoff) + super_len
new_le_vmsize = max(le_vmsize, (new_le_filesize + 0x3FFF) & ~0x3FFF)
struct.pack_into("<QQ", raw, linkedit_off + 32, new_le_vmsize, le_fileoff)
struct.pack_into("<Q", raw, linkedit_off + 48, new_le_filesize)
struct.pack_into("<IIII", raw, cs_off, 0x1D, 16, code_limit, super_len)

hashes = bytearray()
for i in range(n_code_slots):
    start = i * PAGE
    end = min(start + PAGE, code_limit)
    hashes.extend(hashlib.sha256(raw[start:end]).digest())

# CodeDirectory v0x20400 (88 bytes), CS_ADHOC (0x2), SHA-256 (type=2, size=32), pageSize=12 (4 KiB)
cd_hdr = struct.pack(
    ">9I4B4I4Q",
    0xFADE0C02,   # magic CSMAGIC_CODEDIRECTORY
    cd_len,       # length
    0x00020400,   # version
    0x00000002,   # flags = CS_ADHOC
    hash_off,     # hashOffset
    ident_off,    # identOffset
    0,            # nSpecialSlots
    n_code_slots, # nCodeSlots
    code_limit,   # codeLimit
    32,           # hashSize (SHA-256)
    2,            # hashType (SHA-256)
    0,            # platform
    12,           # pageSize (log2 4096)
    0,            # spare2
    0,            # scatterOffset
    0,            # teamOffset
    0,            # spare3
    0,            # codeLimit64 (0 when <4 GiB)
    text_fileoff, # execSegBase
    text_filesize,# execSegLimit
    0,            # execSegFlags (0 for MH_BUNDLE)
)
assert len(cd_hdr) == cd_hdr_sz, len(cd_hdr)
cd_blob = cd_hdr + ident + hashes
cdhash = hashlib.sha256(cd_blob).digest()[:20]
superblob = struct.pack(">III", 0xFADE0CC0, super_len, 1) + struct.pack(">II", 0, 20) + cd_blob
assert len(superblob) == super_len
raw.extend(superblob)
p.write_bytes(raw)
print(f"ad-hoc 4K signed: code_limit={code_limit} slots={n_code_slots} super_len={super_len} cdhash={cdhash.hex()}")
PY

echo "=== Verification ==="
file "$EXE"
"$OTOOL" -L "$EXE"
ls -lh "$EXE"
sha256sum "$EXE"
