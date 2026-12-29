#!/bin/bash
# Stage kernel, merged DTB, ramdisk modules, system_dlkm, and vendor_dlkm
# in the exact layout expected by device/xiaomi/camellia (a15-k66):
#   <STAGE_OUT>/
#     Image.gz
#     dtb/mt6833.dtb
#     ramdisk/*.ko
#     modules.load.ramdisk
#     system_dlkm/*.ko
#     modules.load.system_dlkm
#     vendor_dlkm/*.ko
#     modules.load.vendor_dlkm
#     build-info.json
set -euo pipefail

R="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${OUT:-$R/out}"
O="$OUT/kernel"
TC="${CLANG_BIN:?set CLANG_BIN to the bin/ of Android clang r510928}"
STAGE_OUT="${STAGE_OUT:-$OUT/camellia-kernel}"
export PATH="$TC:$PATH"

REL="$(<"$O/include/config/kernel.release")"
if [ -f "$O/kernel.release.lock" ]; then
  [ "$REL" = "$(<"$O/kernel.release.lock")" ] || { echo "kernel release changed during build" >&2; exit 1; }
fi
grep -Fxq "#define UTS_RELEASE \"$REL\"" "$O/include/generated/utsrelease.h" || { echo "kernel UTS release mismatch" >&2; exit 1; }

W="$OUT/dlkm-stage"
rm -rf "$W" "$STAGE_OUT"
mkdir -p "$W/all/lib/modules/$REL" "$STAGE_OUT/dtb" "$STAGE_OUT/ramdisk" "$STAGE_OUT/system_dlkm" "$STAGE_OUT/vendor_dlkm"

# 1. Build merged mt6833.dtb + camellia.dtbo
DTS="$R/kernel_device_modules-6.6/arch/arm64/boot/dts"
CPP=(cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp
  -I "$R/kernel_device_modules-6.6/include" -I "$R/include"
  -I "$R/scripts/dtc/include-prefixes" -I "$DTS" -I "$DTS/mediatek")
"${CPP[@]}" "$DTS/mediatek/mt6833.dts" -o "$W/mt6833.pre.dts"
"${CPP[@]}" "$DTS/mediatek/camellia.dts" -o "$W/camellia.pre.dts"
dtc -q -@ -I dts -O dtb -o "$W/mt6833.dtb" "$W/mt6833.pre.dts"
dtc -q -@ -I dts -O dtb -o "$W/camellia.dtbo" "$W/camellia.pre.dts"
fdtoverlay -i "$W/mt6833.dtb" -o "$STAGE_OUT/dtb/mt6833.dtb" "$W/camellia.dtbo"

# 2. Compress kernel Image and export UAPI headers tarball for LineageOS
gzip -9 -c "$O/arch/arm64/boot/Image" > "$STAGE_OUT/Image.gz"
make -C "$R" O="$O" ARCH=arm64 INSTALL_HDR_PATH="$W/uapi/usr" headers_install > /dev/null
tar -czf "$STAGE_OUT/kernel-uapi-headers.tar.gz" -C "$W/uapi" usr

# 3. Collect all built in-tree GKI modules (candidates for system_dlkm)
M_ALL="$W/all/lib/modules/$REL"
find "$O" -path "$O/kernel_device_modules-6.6" -prune -o -path "$O/vendor" -prune -o -name '*.ko' -print | sort -u > "$W/gki-ko-paths.txt"
: > "$W/gki-names.txt"
while IFS= read -r src; do
  [ -n "$src" ] || continue
  ko="$(basename "$src")"
  "$TC/llvm-strip" --strip-debug -o "$M_ALL/$ko" "$src"
  echo "$ko" >> "$W/gki-names.txt"
done < "$W/gki-ko-paths.txt"

# 4. Collect requested ramdisk and vendor_dlkm modules
for list_file in "$R/camellia/ramdisk-modules-boot.txt" "$R/camellia/vendor_dlkm-modules.txt"; do
  while IFS= read -r ko; do
    [ -n "$ko" ] || continue
    [[ "$ko" == \#* ]] && continue
    if [ ! -f "$M_ALL/$ko" ]; then
      src=$(find "$O" "$OUT/kernel_device_modules-6.6" "$OUT/vendor" -name "$ko" -print -quit)
      [ -n "$src" ] || { echo "missing module: $ko" >&2; exit 1; }
      "$TC/llvm-strip" --strip-debug -o "$M_ALL/$ko" "$src"
    fi
  done < "$list_file"
done

# Sanity check critical audio, GPU, camera, and native 6.6 VCU/vcodec modules
for ko in camellia_aw87559 camellia_fs1815 mt6833-mt6359p snd-soc-mt6359 snd-soc-mt6833-afe \
          camera_isp camera_mem mali_kbase_mt6833_r49 mtk-vcu mtk-vcodec-common mtk-vcodec-dec-v1 mtk-vcodec-enc-v1 isee; do
  [ -s "$M_ALL/$ko.ko" ] || { echo "missing required module: $ko.ko" >&2; exit 1; }
done

# 5. Run full-tree depmod + unknown-symbol verification + GOT relocation check
depmod -b "$W/all" "$REL"
depmod -e -F "$O/System.map" -b "$W/all" "$REL" 2> "$W/depmod-check.log"
if grep -q 'unknown symbol' "$W/depmod-check.log"; then
  cat "$W/depmod-check.log" >&2
  exit 1
fi
for ko in "$M_ALL"/*.ko; do
  if "$TC/llvm-readelf" -r "$ko" | grep -E 'R_AARCH64_(ADR_GOT_PAGE|LD64_GOT)' > /dev/null; then
    echo "unsupported GOT relocation: $ko" >&2
    exit 1
  fi
done

# 6. Partition modules into ramdisk, system_dlkm, and vendor_dlkm with dependency-safe load orders
python3 - "$M_ALL" "$R/camellia/ramdisk-modules-boot.txt" "$R/camellia/vendor_dlkm-modules.txt" "$W/gki-names.txt" "$STAGE_OUT" "$REL" <<'PY'
import pathlib, shutil, sys

m_all = pathlib.Path(sys.argv[1])
ramdisk_req = [l.strip() for l in pathlib.Path(sys.argv[2]).read_text().splitlines() if l.strip() and not l.startswith('#')]
vendor_req = [l.strip() for l in pathlib.Path(sys.argv[3]).read_text().splitlines() if l.strip() and not l.startswith('#')]
gki_names = set(l.strip() for l in pathlib.Path(sys.argv[4]).read_text().splitlines() if l.strip())
stage_out = pathlib.Path(sys.argv[5])
krel = sys.argv[6]

# Connectivity drivers loaded on-demand by vendor/etc/init/init.{wmt,wlan,bt,gps,fmradio}_drv.rc
ON_DEMAND_CONNECTIVITY = {
    'wmt_drv.ko',
    'wmt_chrdev_wifi.ko',
    'wlan_drv_gen4m_6833.ko',
    'bt_drv_connac1x.ko',
    'gps_drv.ko',
    'fmradio_drv_mt6631_6635.ko',
}

dep = {}
for line in (m_all / 'modules.dep').read_text().splitlines():
    mod, deps = line.split(':', 1)
    dep[mod.strip()] = [d.strip() for d in deps.split() if d.strip()]

norm = lambda name: name.replace('-', '_')
byname = {norm(pathlib.Path(m).stem): m for m in dep}

pre = {}
for line in (m_all / 'modules.softdep').read_text().splitlines():
    words = line.split()
    if len(words) > 3 and words[0] == 'softdep' and 'pre:' in words:
        start = words.index('pre:') + 1
        end = words.index('post:') if 'post:' in words else len(words)
        pre.setdefault(norm(words[1]), []).extend(map(norm, words[start:end]))

for name in byname:
    if name.startswith(('panel_', 'camellia_')):
        pre.setdefault('mediatek_drm', []).append(name)
pre.setdefault('timer_mediatek', []).append('mtk_lpm_plat_v1_legacy')
# Ensure speaker amps always load before sound card
pre.setdefault('mt6833_mt6359p', []).extend(['camellia_aw87559', 'camellia_fs1815'])

early = '''clk-common clk-mt6833 clk-fmeter-mt6833 clk-mt6833-bus clk-mt6833-i2c
clk-mt6833-mmsys clk-mt6833-img clk-mt6833-cam clk-mt6833-vcodec clk-mt6833-mfgcfg
clk-mt6833-audiosys pinctrl-mtk-v2 pinctrl-mt6833 reset-ti-syscon mtk-scpsys-mt6833
mtk_wdt mtk-pmic-wrap spmi-mtk-pmif mtk-spmi-pmic mt6397 mt6359p-regulator
mt6315-regulator i2c-mt65xx mt6360-core mt6360-regulator mt635x-auxadc
nvmem_mtk-devinfo mtk_tinysys_ipi mtk-mbox mcupm sspm mtk-dvfsrc mtk-dvfsrc-start
ufs-mediatek-mod mtk-mmc'''.split()

# Build transitive dependency closure for ramdisk so first-stage mount is 100% self-contained
ramdisk_set = set()
def add_ramdisk(m):
    if m in ramdisk_set:
        return
    ramdisk_set.add(m)
    for d in dep.get(m, []):
        add_ramdisk(d)

for m in ramdisk_req:
    add_ramdisk(m)

# GKI in-tree modules not already pulled into ramdisk go to system_dlkm
sys_dlkm_set = {m for m in gki_names if m not in ramdisk_set and m in dep}

# Remaining requested vendor modules + their non-ramdisk/non-sys_dlkm deps go to vendor_dlkm
vendor_set = set()
def add_vendor(m):
    if m in ramdisk_set or m in sys_dlkm_set or m in vendor_set:
        return
    vendor_set.add(m)
    for d in dep.get(m, []):
        if d in gki_names and d not in ramdisk_set:
            sys_dlkm_set.add(d)
        else:
            add_vendor(d)

for m in vendor_req:
    add_vendor(m)

def topo_order(subset, exclude_from_load=set()):
    order, seen = [], set()
    def visit(m):
        if m in seen or m not in subset:
            return
        seen.add(m)
        for pname in pre.get(norm(pathlib.Path(m).stem), []):
            if pname in byname and byname[pname] in subset:
                visit(byname[pname])
        for d in dep.get(m, []):
            if d in subset:
                visit(d)
        order.append(m)
    for ename in early:
        if norm(ename) in byname and byname[norm(ename)] in subset:
            visit(byname[norm(ename)])
    for m in sorted(subset):
        visit(m)
    return [m for m in order if m not in exclude_from_load]

ramdisk_load = topo_order(ramdisk_set)
# system_dlkm loads essential GKI modules needed by vendor_dlkm (e.g. zram, cfg80211, rfkill, industrialio, v4l2-flash)
GKI_AUTOLOAD = {
    'zsmalloc.ko', 'zram.ko', 'rfkill.ko', 'cfg80211.ko',
    'kfifo_buf.ko', 'industrialio-triggered-buffer.ko', 'v4l2-flash-led-class.ko',
}
sys_dlkm_load = topo_order(sys_dlkm_set & GKI_AUTOLOAD)
vendor_load = topo_order(vendor_set, exclude_from_load=ON_DEMAND_CONNECTIVITY)

# Strict speaker-before-soundcard verification
for provider in ('camellia_aw87559.ko', 'camellia_fs1815.ko'):
    if vendor_load.index(provider) >= vendor_load.index('mt6833-mt6359p.ko'):
        sys.exit('ERROR: speaker provider ordered after sound card: ' + provider)

# Copy files into STAGE_OUT
for m in sorted(ramdisk_set):
    shutil.copy2(m_all / m, stage_out / 'ramdisk' / m)
(stage_out / 'modules.load.ramdisk').write_text('\n'.join(ramdisk_load) + '\n')

for m in sorted(sys_dlkm_set):
    shutil.copy2(m_all / m, stage_out / 'system_dlkm' / m)
(stage_out / 'modules.load.system_dlkm').write_text('\n'.join(sys_dlkm_load) + '\n')

for m in sorted(vendor_set):
    shutil.copy2(m_all / m, stage_out / 'vendor_dlkm' / m)
(stage_out / 'modules.load.vendor_dlkm').write_text('\n'.join(vendor_load) + '\n')

print(f'Staged ramdisk:     {len(ramdisk_set)} modules ({len(ramdisk_load)} in modules.load.ramdisk)')
print(f'Staged system_dlkm: {len(sys_dlkm_set)} modules ({len(sys_dlkm_load)} in modules.load.system_dlkm)')
print(f'Staged vendor_dlkm: {len(vendor_set)} modules ({len(vendor_load)} in modules.load.vendor_dlkm; {len(vendor_set & ON_DEMAND_CONNECTIVITY)} on-demand connectivity)')
PY

# Write build-info.json
python3 - "$STAGE_OUT" "$REL" "$R" <<'PY'
import json, pathlib, subprocess, sys
stage_out, release, root = sys.argv[1:]
info = {
    'kernel_release': release,
    'source_commit': subprocess.check_output(['git', '-C', root, 'rev-parse', 'HEAD'], text=True).strip(),
    'clang': 'r510928',
    'layout': 'ramdisk + system_dlkm + vendor_dlkm (native 6.6 mtk-vcu/mtk-vcodec)',
}
pathlib.Path(stage_out, 'build-info.json').write_text(json.dumps(info, indent=2) + '\n')
print(json.dumps(info, indent=2))
PY
