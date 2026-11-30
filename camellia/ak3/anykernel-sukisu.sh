### AnyKernel3 Ramdisk Mod Script
## osm0sis @ xda-developers

### AnyKernel setup
# global properties
properties() { '
kernel.string=6.6.30-4k-g24cc801b33e0
do.devicecheck=1
do.modules=0
do.systemless=0
do.cleanup=1
do.cleanuponabort=1
device.name1=camellia
device.name2=camellian
supported.versions=
supported.patchlevels=
supported.vendorpatchlevels=
'; } # end properties


### AnyKernel install
## boot files attributes
boot_attributes() {
set_perm_recursive 0 0 755 644 $RAMDISK/*;
set_perm_recursive 0 0 750 750 $RAMDISK/init* $RAMDISK/sbin;
} # end attributes

# boot shell variables
BLOCK=boot;
IS_SLOT_DEVICE=1;
RAMDISK_COMPRESSION=auto;
PATCH_VBMETA_FLAG=auto;

# import functions/variables and setup patching - see for reference (DO NOT REMOVE)
. tools/ak3-core.sh;

# SukiSU-Ultra only: no volume-key selection required.
VARIANT=sukisu;
ui_print "Flashing SukiSU-Ultra...";
# the chosen kernel and DTB go where write_boot looks for them
cp -f $AKHOME/$VARIANT/Image.gz $AKHOME/$VARIANT/dtb $AKHOME/;

# boot install: keeps the ROM's own ramdisk, header and patch level
dump_boot;

# first-stage modules and touch firmware: ours replace any lib/modules in the ROM's ramdisk
rm -rf $RAMDISK/lib/modules;
mkdir -p $RAMDISK/lib;
cp -af $AKHOME/$VARIANT/lib/* $RAMDISK/lib/;

# 4.14 searched /system/vendor/firmware built in; 6.6 needs the path on the cmdline
patch_cmdline firmware_class.path firmware_class.path=/vendor/firmware;
patch_cmdline log_buf_len log_buf_len=2M;

write_boot;
## end boot install
