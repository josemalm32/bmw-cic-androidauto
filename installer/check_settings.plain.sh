#!/bin/ksh
# Read-only check of the settings that decide whether AAPlugin can be installed
# and then loaded. Writes nothing on the CIC. The USB installer runs this and
# leaves the report on the stick as AASETTINGS.TXT.
#
# Each line is:
#   SETTING <name> value=<value> need=<install|menu|connect|later> install_can_change=<yes|no> who=<who>
USB=${1:-/fs/usb0}
DIR=${AAP_CHECK_DIR:-/mnt/hbdebug/aap}
TARGET=${AAP_CHECK_TARGET:-/mnt/EFS_RO/Hmi/data/ro/Plugins/AAP}
PAY="$USB/AAP"

have() { [ -f "$1" ] && echo yes || echo no; }

echo "SETTINGS_CHECK"
echo "SETTING stick_payload value=$(have "$PAY/AAPlugin.so") need=install install_can_change=no who=car_owner_copies_usb_folder"
echo "SETTING head_unit_certificate value=$(have "$USB/AAHU.CRT") need=connect install_can_change=no who=car_owner_adds_AAHU.CRT_and_AAHU.KEY"
if [ -f "$DIR/hu.crt" ] && [ -f "$DIR/hu.key" ]; then
 echo "SETTING installed_certificate value=yes need=connect install_can_change=yes who=usb_installer_copies_certificate_from_stick"
else
 echo "SETTING installed_certificate value=no need=connect install_can_change=yes who=usb_installer_copies_certificate_from_stick"
fi
echo "SETTING plugin_files value=$(have "$TARGET/AAPlugin.so") need=menu install_can_change=yes who=usb_installer"
echo "SETTING hdd_runtime value=$(have "$DIR/libcicaa.so") need=connect install_can_change=yes who=usb_installer"

if [ -f "$DIR/hmi_profile.txt" ]; then
 read HP < "$DIR/hmi_profile.txt"
 echo "SETTING hmi_profile value=$HP need=connect install_can_change=no who=dump_flash_then_hmi_profile.py"
else
 echo "SETTING hmi_profile value=missing need=connect install_can_change=no who=plugin_writes_this_after_first_load"
fi

CT=${AAP_CHECK_CODINGTOOL:-}
[ -z "$CT" ] && [ -x /opt/bin/codingtool ] && CT=/opt/bin/codingtool
[ -z "$CT" ] && [ -x /mnt/EFS_RO/opt/bin/codingtool ] && CT=/mnt/EFS_RO/opt/bin/codingtool
RH=tool_missing
if [ -n "$CT" ]; then
 LINE=$("$CT" get gHMI fREMOTE_HMI 2>/dev/null)
 echo "REMOTE_HMI_RAW $LINE"
 case "$LINE" in
  *vNICHT_AKTIV*|*NICHT_AKTIV*) RH=nicht_aktiv;;
  *vRESTRICTED*|*RESTRICTED*) RH=restricted;;
  *vAKTIV*) RH=aktiv;;
  *) RH=unknown;;
 esac
fi
echo "SETTING REMOTE_HMI value=$RH need=menu install_can_change=no who=coding_app"
echo "WHO REMOTE_HMI E-series: NCS Expert or a coding app over K+DCAN, module CIC or HU_CIC"
echo "WHO REMOTE_HMI F-series: E-Sys or BimmerCode expert over ENET, module HU_CIC"
echo "WHO REMOTE_HMI usb_installer: reads codingtool, does not write coding"
echo "WHO REMOTE_HMI wanted: aktiv. nicht_aktiv hides the Multimedia entry. restricted is left unchanged."
echo "SETTING A4A value=not_required need=later install_can_change=no who=not_required_for_this_plugin"
echo "SETTING TERMINAL_UI value=not_required need=later install_can_change=no who=not_required_for_this_plugin"
echo "SETTING SVS value=not_required_for_install need=later install_can_change=no who=coding_app_only_if_microphone_logs_require_it"
echo "SETTING MIC_OVER_MOST value=leave_factory need=later install_can_change=no who=do_not_change_for_install"

if [ "$RH" = aktiv ] && [ -f "$TARGET/AAPlugin.so" ]; then
 echo "RESULT menu_ready"
elif [ ! -f "$TARGET/AAPlugin.so" ]; then
 echo "RESULT install_plugin_files"
elif [ "$RH" = nicht_aktiv ]; then
 echo "RESULT code_REMOTE_HMI_aktiv"
elif [ "$RH" = restricted ]; then
 echo "RESULT REMOTE_HMI_restricted"
else
 echo "RESULT read_REMOTE_HMI_with_coding_app"
fi
echo "SETTINGS_CHECK_DONE"
