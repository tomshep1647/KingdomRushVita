#!/bin/bash
# vita_link.sh OUT.elf LINK-COMMAND...: link, then make sure there is room after the code segment for the import
# data vita-elf-create appends there. When the code ends a little before the next 4 KB page (where the linker starts
# the data segment), vita-elf-create fails: "Cannot allocate N bytes for SCE data at end of segment 0; segment 1
# overlaps" (2026-12-10, after new kernel imports). Then: relink with the data segment moved at least 16 KB on.
set -e
out=$1; shift
cmd=("$@")
"${cmd[@]}"
READELF=${VITASDK:-$HOME/vitasdk}/bin/arm-vita-eabi-readelf
read -r cv cs dv ds <<<"$("$READELF" -lW "$out" | awk '$1=="LOAD"{printf "%s %s ", $3, $6}')"
code_end=$(( cv + cs ))
gap=$(( dv - code_end ))
if [ $gap -lt 16384 ]; then
  new=$(( (code_end + 16384 + 4095) / 4096 * 4096 ))
  printf 'vita_link: %d bytes between code and data; data segment moved to 0x%x\n' $gap $new
  "${cmd[@]}" -Wl,--section-start=.init_array=$(printf '0x%x' $new)
  read -r cv cs dv ds <<<"$("$READELF" -lW "$out" | awk '$1=="LOAD"{printf "%s %s ", $3, $6}')"
  printf 'vita_link: now %d bytes\n' $(( dv - cv - cs ))
fi
