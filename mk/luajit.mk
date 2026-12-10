# ---- T2: LuaJIT 2.0.5 for PC (x86_64) and PS Vita (PSP2) ----
# Source: tag v2.0.5 from SonicMastr/LuaJIT-Vita (a fork that carries upstream's tags; upstream's GitHub mirror has no 2.0.5 tag),
# plus our backport of that fork's PSP2 port (made for 2.1) in patches/luajit-2.0.5-psp2.patch. Unpacked into
# third_party/src (git-ignored) and built out of tree in build/luajit-{pc,vita}.
LJREF    := third_party/src/luajit-vita-ref
LJSRC    := third_party/src/luajit-2.0.5
LJPATCH  := patches/luajit-2.0.5-psp2.patch
VITASDK  ?= $(HOME)/vitasdk
VITACROSS := $(VITASDK)/bin/arm-vita-eabi-
VITA_ARCH := -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mthumb
SYSROOT32 := third_party/src/sysroot32

LJ_PC_LIB   := $(B)/luajit-pc/src/libluajit.a
LJ_VITA_LIB := $(B)/luajit-vita/src/libluajit.a
LJ_INC      := $(B)/luajit-pc/src

$(LJREF):
	git clone -q https://github.com/SonicMastr/LuaJIT-Vita.git $@

$(LJSRC)/.patched: $(LJPATCH) | $(LJREF)
	rm -rf $(LJSRC)
	git -C $(LJREF) archive --prefix=luajit-2.0.5/ v2.0.5 | tar -x -C third_party/src
	cd $(LJSRC) && git init -q && git add -A && git -c user.name=base -c user.email=base@localhost commit -qm v2.0.5
	cd $(LJSRC) && patch -p1 --no-backup-if-mismatch < $(CURDIR)/$(LJPATCH)
	touch $@

# i386 libc + libgcc for the 32-bit host tools (minilua, buildvm) of the 32-bit Vita target.
# apt-get download only fetches the .deb files (no root, nothing installed); tools/hostcc32.sh uses them.
$(SYSROOT32)/.ok:
	mkdir -p $(SYSROOT32)/debs
	cd $(SYSROOT32)/debs && apt-get download libc6-dev-i386 libc6-i386 lib32gcc-15-dev lib32gcc-s1
	for d in $(SYSROOT32)/debs/*.deb; do dpkg-deb -x $$d $(SYSROOT32); done
	touch $@

.PHONY: luajit-patch
luajit: luajit-pc luajit-vita
luajit-pc: $(LJ_PC_LIB)
luajit-vita: $(LJ_VITA_LIB)

$(LJ_PC_LIB): $(LJSRC)/.patched
	rm -rf $(B)/luajit-pc && mkdir -p $(B) && cp -r $(LJSRC) $(B)/luajit-pc
	$(MAKE) -C $(B)/luajit-pc/src -j$(NPROC) BUILDMODE=static libluajit.a luajit

$(LJ_VITA_LIB): $(LJSRC)/.patched $(SYSROOT32)/.ok
	rm -rf $(B)/luajit-vita && mkdir -p $(B) && cp -r $(LJSRC) $(B)/luajit-vita
	$(MAKE) -C $(B)/luajit-vita/src -j$(NPROC) libluajit.a \
	  HOST_CC="$(CURDIR)/tools/hostcc32.sh" CROSS=$(VITACROSS) TARGET_SYS=PSP2 \
	  TARGET_CFLAGS="$(VITA_ARCH) -O2"

# Regenerate the patch after editing $(LJSRC) (a git checkout of the pristine tag plus our edits).
luajit-patch:
	cd $(LJSRC) && git diff > $(CURDIR)/$(LJPATCH)

# ---- LuaJIT 2.1 (T8): the fork's own v2.1 branch (its PSP2 port is native there), pinned to the commit we tested.
# 2.0 traces abort on pairs/next, string.format, CAT, unpack, coroutines (983 aborts vs 440 traces in a PC battle);
# 2.1 compiles most of them. The game's 2.0 bytecode is converted by tools/lj20to21.py into $(GAME21).
# PC: GC64 off, so the converted dumps (no FR2, like the 32-bit Vita's) load.
LJ21REV  := c329ddd1
LJ21SRC  := third_party/src/luajit-2.1
LJ21_PC_LIB   := $(B)/luajit21-pc/src/libluajit.a
LJ21_VITA_LIB := $(B)/luajit21-vita/src/libluajit.a
GAME21   := $(B)/game21

$(LJ21SRC)/.ok: | $(LJREF)
	rm -rf $(LJ21SRC)
	git -C $(LJREF) archive --prefix=luajit-2.1/ $(LJ21REV) | tar -x -C third_party/src
	# no dlopen on the Vita (the fork's HEAD wants a VitaSDK libdl we don't use; ffi.load is not needed by the game)
	sed -i 's/#define LJ_TARGET_DLOPEN\t(LJ_TARGET_POSIX || LJ_TARGET_PSP2)/#define LJ_TARGET_DLOPEN\tLJ_TARGET_POSIX/' $(LJ21SRC)/src/lj_arch.h
	grep -q 'define LJ_TARGET_DLOPEN.LJ_TARGET_POSIX$$' $(LJ21SRC)/src/lj_arch.h
	touch $@

$(LJ21_PC_LIB): $(LJ21SRC)/.ok
	rm -rf $(B)/luajit21-pc && mkdir -p $(B) && cp -r $(LJ21SRC) $(B)/luajit21-pc
	$(MAKE) -C $(B)/luajit21-pc/src -j$(NPROC) BUILDMODE=static XCFLAGS=-DLUAJIT_DISABLE_GC64 libluajit.a luajit

$(LJ21_VITA_LIB): $(LJ21SRC)/.ok $(SYSROOT32)/.ok
	rm -rf $(B)/luajit21-vita && mkdir -p $(B) && cp -r $(LJ21SRC) $(B)/luajit21-vita
	$(MAKE) -C $(B)/luajit21-vita/src -j$(NPROC) libluajit.a \
	  HOST_CC="$(CURDIR)/tools/hostcc32.sh" CROSS=$(VITACROSS) TARGET_SYS=PSP2 \
	  TARGET_CFLAGS="$(VITA_ARCH) -O2"

$(GAME21)/.converted: $(GAME)/.extracted tools/lj20to21.py
	rm -rf $(GAME21)
	python3 -I tools/lj20to21.py --tree $(GAME) $(GAME21)
	rm -f $(GAME21)/.extracted
	touch $@

luajit21: $(LJ21_PC_LIB) $(LJ21_VITA_LIB) $(GAME21)/.converted
$(B)/loadtest21: tests/loadtest.c $(LJ21_PC_LIB) | $(B)
	$(CC) -O2 -Wall -Wextra -Wno-format-truncation -std=c99 -I$(B)/luajit21-pc/src tests/loadtest.c $(LJ21_PC_LIB) -o $@ -lm -ldl

# Load-all test: every .lua under build/game through luaL_loadbuffer (PC).
$(B)/loadtest: tests/loadtest.c $(LJ_PC_LIB) | $(B)
	$(CC) -O2 -Wall -Wextra -Wno-format-truncation -std=c99 -I$(LJ_INC) tests/loadtest.c $(LJ_PC_LIB) -o $@ -lm -ldl
