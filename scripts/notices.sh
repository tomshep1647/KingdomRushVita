#!/bin/bash
# notices.sh: the licence texts of the third-party code linked into eboot.bin, to stdout (THIRD_PARTY_NOTICES.txt).
# Taken from the sources we build (third_party/src, git-ignored) and the VitaSDK headers.
set -e
S=third_party/src
INC=${VITASDK:-$HOME/vitasdk}/arm-vita-eabi/include
sec() { printf '\n==============================================================================\n%s\n==============================================================================\n\n' "$1"; }
echo "Kingdom Rush for PS Vita (unofficial port): third-party software in eboot.bin"
echo "The port contains no game data. Kingdom Rush is (c) Ironhide Game Studio; you need your own copy."
sec "vitaGL (https://github.com/Rinnegatamante/vitaGL), GNU LGPL 3.0, linked statically. Relink kit: see README."
cat $S/vitaGL/COPYING.LESSER
sec "vitaShaRK (https://github.com/Rinnegatamante/vitaShaRK), GNU LGPL 3.0, linked statically. Copyright Rinnegatamante."
echo "Same licence text as vitaGL above (LGPL 3.0, which incorporates the GNU GPL 3.0 below)."
sec "GNU General Public License 3.0 (incorporated by the LGPL 3.0)"
cat $S/vitaGL/COPYING
sec "SceShaccCgExt (https://github.com/bythos14/SceShaccCgExt, bythos14), GNU LGPL 2.1, linked statically. Relink kit: see README."
cat /usr/share/common-licenses/LGPL-2.1
sec "LuaJIT 2.0.5 (https://luajit.org), MIT licence"
cat $S/luajit-2.0.5/COPYRIGHT
sec "math-neon (libmathneon), MIT licence"
sed -n '/The MIT License/,/SOFTWARE\./p' $INC/math_neon.h | sed 's/^[ *]*//'
sec "VisualOn AAC encoder (vo-aacenc), Apache License 2.0"
cat $S/vo-aacenc/NOTICE
sec "stb_image, stb_image_write, stb_truetype, stb_rect_pack, stb_vorbis (Sean Barrett), public domain / MIT"
echo "Used under the MIT licence option; see the end of each header in third_party/stb."
