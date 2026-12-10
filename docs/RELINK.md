# Relinking the tester app against your own vitaGL / vitaShaRK / SceShaccCgExt (LGPL)

The tester app (`kingdomrush_tester.vpk`, eboot.bin) is statically linked with **vitaGL** and **vitaShaRK** (GNU Lesser
General Public License 3.0) and **SceShaccCgExt** (GNU LGPL 2.1, https://github.com/bythos14/SceShaccCgExt; rebuild
it and install it into your VitaSDK to relink with a modified copy). As the LGPL requires, this kit lets you rebuild eboot.bin with a modified
version of those libraries. It contains the port's own object files for this exact release and the other libraries
it links, plus the link script. It contains no game data.

## What is in the kit (`kingdomrush_relink_<version>.tar.gz`)

- `obj/*.o`: the port's object files (our code; the stb headers it includes are public domain / MIT).
- `lib/libluajit.a` (LuaJIT 2.0.5 with our PSP2 patch, MIT), `lib/libvo-aacenc.a` (VisualOn AAC encoder, Apache 2.0).
- `relink.sh`: the link command used for the release, and the steps that turn the ELF into a VPK.
- `VERSION`, and the vitaGL commit and build flags used for the release (`vitagl.txt`).

## Steps

1. Install VitaSDK (https://vitasdk.org). Its package manager provides libmathneon (MIT), libSceShaccCgExt and the
   system stubs; vitaShaRK comes with VitaSDK too, or build your modified copy from
   https://github.com/Rinnegatamante/vitaShaRK.
2. Build vitaGL (modified or not) from https://github.com/Rinnegatamante/vitaGL with the flags in `vitagl.txt`.
3. `VITASDK=~/vitasdk VGL_LIB=/path/to/libvitaGL.a ./relink.sh` writes `kingdomrush_tester.vpk`.

The source of the port itself is not part of this kit (the LGPL does not require it); the object files are enough to
relink.
