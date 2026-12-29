#!/bin/bash
TC="${CLANG_BIN:?set CLANG_BIN to the bin/ of Android clang r510928 (CLANG_VERSION in build.config.constants)}"
export PATH="$TC:$PATH"
JOBS="${JOBS:-$(nproc)}"
[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || { echo "JOBS must be a positive integer" >&2; exit 1; }
R="$(cd "$(dirname "$0")/.." && pwd)"
K=$R; DM=$R/kernel_device_modules-6.6
O="${OUT:-$R/out}/kernel"
A=(-C "$K" O="$O" ARCH=arm64 LLVM=1 LLVM_IAS=1 KCONFIG_EXT_PREFIX="kernel_device_modules-6.6/")
if [ "${USE_CCACHE:-0}" = 1 ]; then
  command -v ccache >/dev/null || { echo "ccache not found" >&2; exit 1; }
  A+=("CC=ccache clang")
fi
SUKISU="${SUKISU:-1}"
SUKISU_COMMIT="${SUKISU_COMMIT:-645ef9860b9b7f900bb5d1b27e224f2c311d39c0}"
if [ "$1" != mtk-only ]; then
if [ "$SUKISU" = 1 ]; then
  if [ ! -f "$K/KernelSU/kernel/Kbuild" ]; then
    rm -rf "$K/KernelSU"
    mkdir -p "$K/KernelSU"
    git -C "$K/KernelSU" init -q
    git -C "$K/KernelSU" remote add origin https://github.com/SukiSU-Ultra/SukiSU-Ultra.git
    git -C "$K/KernelSU" fetch --depth=1 origin "$SUKISU_COMMIT"
    git -C "$K/KernelSU" checkout -q --detach FETCH_HEAD
  fi
  [ -f "$K/KernelSU/kernel/Kbuild" ] || { echo "SukiSU-Ultra checkout missing kernel/Kbuild" >&2; exit 1; }
  ln -sfn ../KernelSU/kernel "$K/drivers/kernelsu"
  grep -qxF 'obj-$(CONFIG_KSU) += kernelsu/' "$K/drivers/Makefile" || printf '\nobj-$(CONFIG_KSU) += kernelsu/\n' >> "$K/drivers/Makefile"
  grep -qxF 'source "drivers/kernelsu/Kconfig"' "$K/drivers/Kconfig" || printf '\nsource "drivers/kernelsu/Kconfig"\n' >> "$K/drivers/Kconfig"
fi
mkdir -p "$O"; : > "$O/.config"
( cd "$O" && make "${A[@]}" gki_defconfig > config.log 2>&1 && \
  bash "$K/scripts/kconfig/merge_config.sh" -m .config "$DM/arch/arm64/configs/mgk_64_k66_defconfig" \
     "$DM/kernel/configs/mt6833_overlay.config" "$DM/kernel/configs/sign.config" "$DM/kernel/configs/userdebug.config" >> config.log 2>&1 )
"$K/scripts/config" --file "$O/.config" -d WERROR -d DEBUG_INFO -d DEBUG_INFO_DWARF5 -d DEBUG_INFO_COMPRESSED_ZSTD -e DEBUG_INFO_NONE -d DEBUG_INFO_BTF -d MMC_DW -d MODULE_SIG_FORCE -d TRIM_UNUSED_KSYMS -d DEBUG_DRIVER -d LOCALVERSION_AUTO -d MODULE_SCMVERSION -e MODULE_FORCE_LOAD --set-str MICROTRUST_TEE_VERSION 400 --set-str MODULE_SIG_KEY certs/signing_key.pem -d MTK_CROSS_SCHEDULER -d CSA37F71_SENSOR_NDT -d CHARGER_MT6379 -m MTK_IMGSENSOR_ISP6S_MON -e MACH_CAMERA_MT6833 --set-str CUSTOM_KERNEL_IMGSENSOR "ov48b_qtech_main_mipi_raw ov48b_aac_main_mipi_raw ov8856_ofilm_front_mipi_raw ov8856_aac_front_mipi_raw gc02m1b_qtech_depth_mipi_mono gc02m1b_aac_depth_mipi_mono hi259h_qtech_macro_mipi_raw hi259h_aac_macro_mipi_raw ov02b10_aac_macro_mipi_raw" -d DEVICE_MODULES_CHARGER_MT6370 -m CUSTOM_KERNEL_SENSORHUB -d CAMERA_PMIC_ENABLE -d MTK_LENS -d SND_SOC_SIA91XX_V3_1_0 -d DEVICE_MODULES_SND_SOC_MT6991 -m DRM_PANEL_CAMELLIA -m NFC_ST21NFC \
  -d MTK_APUSYS_SUPPORT -d TRUSTY -d MTK_WLA -d MTK_TINYSYS_VCP_SUPPORT \
  -d MTK_LPM_MT6983 -d MTK_LPM_MT6985 -d MTK_LPM_MT6886 -d MTK_LPM_MT6897 \
  -d DEVICE_MODULES_STMMAC_ETH -d DEVICE_MODULES_DWMAC_MEDIATEK -d DEVICE_MODULES_SGMII_PWR -d DEVICE_MODULES_MAXLINEAR_GPHY -d DEVICE_MODULES_REALTEK_PHY \
  -d TOUCHSCREEN_MT6985_ALPHA_SUPPORT -d TOUCHSCREEN_BOTAI_MULTI_TOUCH -d TOUCHSCREEN_GT9XX -d TOUCHSCREEN_GOODIX_BRL -d TOUCHSCREEN_ILITEK_TOUCH -d TOUCHSCREEN_SYNAPTICS_DSX_CORE_96789 -d TOUCHSCREEN_SYNAPTICS_DSX_CORE_96851 -d TOUCHSCREEN_FOCALTECH_TOUCH -d TOUCHSCREEN_NT36xxx_HOSTDL_SPI \
  -d SND_SOC_MT6885 -d SND_SOC_MT6885_MT6359P -d SND_SOC_MT6886 -d SND_SOC_MT6886_MT6368 -d SND_SOC_MT6897 -d SND_SOC_MT6899 -d SND_SOC_MT6899_MT6368 -d SND_SOC_MT6985 -d SND_SOC_MT6989 -d SND_SOC_MT6991 -d SND_SOC_MT6991_MT6681 \
  -d MTK_DCM_MT6897 -d MTK_DCM_MT6899 -d MTK_DCM_MT6985 -d MTK_DCM_MT6989 -d MTK_DCM_MT6991 \
  -d SDCARD_FS -e WQ_POWER_EFFICIENT_DEFAULT --set-val CONSOLE_LOGLEVEL_DEFAULT 4 \
  -d DEBUG_OBJECTS -d DEBUG_OBJECTS_TIMERS -d DEBUG_PREEMPT -d DEBUG_ATOMIC_SLEEP -d DEBUG_KMEMLEAK -d PAGE_OWNER \
  -d KASAN -d KASAN_HW_TAGS -d KASAN_VMALLOC -d MTK_KASAN_DEBUG \
  -d UBSAN -d UBSAN_TRAP -d UBSAN_BOUNDS -d UBSAN_SANITIZE_ALL \
  -d MTK_PANIC_ON_WARN -d TRUSTY_BUG_ON_WARN \
  -d SLUB_DEBUG -e SLAB_FREELIST_HARDENED \
  -d SCHEDSTATS -d SCHED_DEBUG -d DYNAMIC_DEBUG -d PRINTK_INDEX -d LOG_TOO_MUCH_WARNING \
  -d MTK_CLKMGR_FTRACE -d MTK_IRQ_MONITOR_DEBUG -d MTK_DISP_LOGGER -d MTK_DISP_DEBUG -d MTK_MMPROFILE_DEBUG \
  -d MTK_UFS_DEBUG_BUILD -d MTK_BLOCK_IO_DEBUG_BUILD -d MTK_F2FS_DEBUG -d MTK_ECCCI_DEBUG_LOG -d MTK_PRINTK_DEBUG \
  -d MTK_SERIAL_8250_DEBUG_LOG -d MTK_LOAD_TRACKER_DEBUG -d MTK_VM_DEBUG -d MTK_MTE_DEBUG -d MTK_MET_DEBUG \
  -d MTK_GPU_DIAGNOSIS_DEBUG -d MTK_MDP_DEBUG -d MTK_MML_DEBUG -d MTK_CMDQ_DEBUG -d MTK_SMI_DEBUG \
  -d MTK_VCODEC_DEBUG -d MTK_PINCTRL_DEBUG -d MTK_RTNL_LOCK_DEBUG -d MTK_DEBUG_FORK_OOM -d MTK_AOL_DEBUG \
  -d MTK_CCU_DEBUG -d MTK_USB_OFFLOAD_DEBUG -d CONN_PWR_DEBUG -d MTK_LASTBUS_DEBUG \
  -d TEST_MTK_TRUSTED_MEMORY -d VIDEO_MTK_ISP_CAMSYS_DUBUG -d MTK_DUMP_CLK_REFCNT_BY_DEVICE -d MTK_AEE_UT
for sym in $(grep -oE '^CONFIG_(DRM_PANEL_[A-Z0-9_]+|COMMON_CLK_MT6(886|897|899|983|985|989|991)[A-Z0-9_]*|DEVAPC_MT6(761|768|781|853|877|879|886|893|895|897|899|983|985|989|991))=' "$O/.config" \
    | sed 's/^CONFIG_//; s/=$//' \
    | grep -vE '^DRM_PANEL_(CAMELLIA|BRIDGE|ORIENTATION_QUIRKS)$'); do
  "$K/scripts/config" --file "$O/.config" -d "$sym"
done
make "${A[@]}" olddefconfig >> "$O/config.log" 2>&1
"$K/scripts/config" --file "$O/.config" -d SDCARD_FS -e PSTORE -e PSTORE_RAM -e PSTORE_CONSOLE -e PSTORE_PMSG -d PSTORE_FTRACE \
  -e SERIAL_8250 -e SERIAL_8250_CONSOLE -e SERIAL_8250_MT6577 -e SERIAL_EARLYCON \
  --set-str CMDLINE "stack_depot_disable=on cgroup_disable=pressure kasan.stacktrace=off bootconfig mem_sleep_default=s2idle"
"$K/scripts/config" --file "$O/.config" -e FB -e FB_DEVICE -e DRM_FBDEV_EMULATION -d FRAMEBUFFER_CONSOLE
"$K/scripts/config" --file "$O/.config" -d ZRAM_DEF_COMP_LZORLE -e ZRAM_DEF_COMP_LZ4 --set-str ZRAM_DEF_COMP lz4
"$K/scripts/config" --file "$O/.config" -m DEVICE_MODULES_VIDEO_MEDIATEK_VCODEC -m VIDEO_MEDIATEK_VCU -e VIDEO_MEDIATEK_VCODEC_V1 -d VIDEO_MEDIATEK_VCODEC_V2
if [ "${SUKISU:-0}" = 1 ]; then
  "$K/scripts/config" --file "$O/.config" -e KSU -d KPM
fi
if [ -n "${LOCALVERSION_SUFFIX:-}" ]; then
  "$K/scripts/config" --file "$O/.config" --set-str LOCALVERSION "$LOCALVERSION_SUFFIX"
fi
make "${A[@]}" olddefconfig >> "$O/config.log" 2>&1
fi
# Use one release value for the Image and every external-module invocation.
if [ "$1" = mtk-only ]; then
  KREL="$(<"$O/include/config/kernel.release")"
else
  KREL="$(make "${A[@]}" --no-print-directory -s kernelrelease)"
fi
[[ "$KREL" =~ ^[[:alnum:].+_-]+$ && ${#KREL} -le 64 ]] || { echo "invalid kernel release: $KREL" >&2; exit 1; }
A+=("KERNELRELEASE=$KREL")
printf '%s\n' "$KREL" > "$O/kernel.release.lock"
echo "Building kernel release: $KREL"
start=$(date +%s)
[ "$1" = mtk-only ] || make "${A[@]}" -k -j"$JOBS" Image modules > "$O/build-kernel.log" 2>&1; echo "kernel exit $?" >> "$O/build-kernel.log"
REL=kernel_device_modules-6.6
mkdir -p "$O/$REL" "$O/vendor"
for d in "$REL" vendor; do [ -L "$O/../$d" ] || ln -s "kernel/$d" "$O/../$d"; done
MTK=(DEVICE_MODULES_REL_DIR="$REL" DEVICE_MODULES_PATH="$DM" DEVCIE_MODULES_INCLUDE="-I$DM/include")
[ "$1" = mtk-only ] || true
make "${A[@]}" "${MTK[@]}" -k -j"$JOBS" M="$REL" modules > "$O/build-mtk.log" 2>&1; rc=$?; echo "mtk exit $rc" >> "$O/build-mtk.log"
make "${A[@]}" "${MTK[@]}" -k -j"$JOBS" M=vendor/mediatek/kernel_modules/gpu BUILD_RULE=OOT \
  CONFIG_MALI_MEMORY_GROUP_MANAGER=y CONFIG_MALI_PROTECTED_MEMORY_ALLOCATOR=y CONFIG_DMA_SHARED_BUFFER_TEST_EXPORTER=y \
  KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers" modules > "$O/build-gpu.log" 2>&1 || rc=$?
CN=vendor/mediatek/kernel_modules/connectivity; CO="$O/../vendor/mediatek/kernel_modules/connectivity"
conn() { local d=$1; shift; make "${A[@]}" "${MTK[@]}" TOP="$R" -j"$JOBS" M=$CN/$d "$@" modules > "$O/build-conn-${d//\//_}.log" 2>&1 || rc=$?; }
conn common KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers"
conn wlan/adaptor/build/connac1x KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers $CO/common/Module.symvers"
conn wlan/core/gen4m MODULE_NAME=wlan_drv_gen4m_6833 SEGMENT=SP \
  KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers $CO/common/Module.symvers $CO/wlan/adaptor/build/connac1x/Module.symvers"
conn bt/mt66xx/wmt BT_PLATFORM=connac1x LOG_TAG="[BT_Drv][wmt]" KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers $CO/common/Module.symvers"
conn gps/gps_stp MODULE_NAME=gps_drv KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers $CO/common/Module.symvers"
conn fmradio/Build/mt6631_6635 KCFLAGS=-DMT6631_FM KBUILD_EXTRA_SYMBOLS="$O/$REL/Module.symvers $CO/common/Module.symvers"
echo "total $(( $(date +%s) - start ))s" >> "$O/build-mtk.log"
if [ "$1" != mtk-only ] && ! grep -q "^kernel exit 0$" "$O/build-kernel.log"; then grep -m5 "error:" "$O/build-kernel.log" >&2; echo "kernel build failed" >&2; exit 1; fi
if [ "$rc" != 0 ]; then grep -m5 "error:" "$O/build-mtk.log" "$O/build-gpu.log" >&2; echo "mtk module build failed" >&2; exit 1; fi
