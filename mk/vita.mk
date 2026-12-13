# ---- Vita build: klove + LuaJIT (PSP2) + vitaGL -> build/vita/kingdomrush.vpk ----
# The VPK holds only our eboot.bin and param.sfo. The game's data is never packed: it is copied from the owner's
# extracted GOG files (build/game) to ux0:data/kingdomrush/game on the owner's own Vita by `make vita-data`.
VITA_TITLE_ID := KRVT00001
VITA_TITLE    := Kingdom Rush (klove)
# Version: VERSION file (MAJOR.MINOR[.PATCH]), shown in the log and the setup screen, and as param.sfo APP_VER
# MM.mp with mp = MINOR*10 + PATCH (0.1 shipped as 00.01; 0.1.1 is 00.11, 0.2 00.20: always increasing from here).
KV_VERSION    := $(shell cat VERSION)
KV_APP_VER    := $(shell echo $(KV_VERSION) | awk -F. '{ printf "%02d.%02d", $$1, $$2 * 10 + $$3 }')
VGL_DIR       := third_party/src/vitaGL
VGL_LIB       := $(VGL_DIR)/libvitaGL.a
VGL_FLAGS     := LOG_ERRORS=1 HAVE_SHADER_CACHE=1 NO_SPLASHSCREEN=1 HAVE_SHARK_LOG=1
VCC           := $(VITACROSS)gcc
KV_VITA_SRC   := $(addprefix src/kv/,$(addsuffix .c,$(KV_COMMON) kv_plat_vita))
KV_VITA_OBJ   := $(patsubst src/kv/%.c,$(B)/obj-vita/%.o,$(KV_VITA_SRC))
KV_VITA_CFLAGS := $(VITA_ARCH) -O2 -g -Wall -Wno-unused-function -ffast-math -I$(LJ_INC) -Ithird_party/stb -I$(VGL_DIR)/source $(VOAAC_INC) \
  -DKV_VERSION='"$(KV_VERSION)"' \
  -ffile-prefix-map=$(CURDIR)=. -ffile-prefix-map=$(VITASDK)=/vitasdk
# (the prefix maps keep the build machine's folder names out of the debug info: the relink kit ships these objects)
KV_VITA_LIBS  := $(LJ_VITA_LIB) $(VOAAC_VITA_LIB) $(VGL_LIB) -lvitashark -lSceShaccCgExt -lmathneon -ltaihen_stub -lSceShaccCg_stub \
  -lSceKernelDmacMgr_stub -lSceGxm_stub -lSceDisplay_stub -lSceAppMgr_stub -lSceCommonDialog_stub -lSceCtrl_stub \
  -lSceTouch_stub -lSceAudio_stub -lSceAudiodec_stub -lScePower_stub -lSceSysmodule_stub -lSceLibKernel_stub -lpthread -lm -lc

.PHONY: vita vita-data vita-overlay vitagl
vita: $(B)/vita/kingdomrush.vpk
vitagl: $(VGL_LIB)

$(VGL_DIR)/.git:
	git clone -q https://github.com/Rinnegatamante/vitaGL.git $(VGL_DIR)
$(VGL_LIB): | $(VGL_DIR)/.git
	PATH="$(VITASDK)/bin:$$PATH" $(MAKE) -C $(VGL_DIR) $(VGL_FLAGS)

$(B)/obj-vita/%.o: src/kv/%.c $(KV_HDR) $(VGL_LIB) $(LJ_VITA_LIB) | $(VOAAC_VITA_LIB)
	@mkdir -p $(dir $@)
	$(VCC) $(KV_VITA_CFLAGS) -c $< -o $@

$(B)/vita/eboot.elf: $(KV_VITA_OBJ) $(LJ_VITA_LIB) $(VGL_LIB) $(VOAAC_VITA_LIB)
	@mkdir -p $(dir $@)
	VITASDK=$(VITASDK) bash scripts/vita_link.sh $@ $(VITACROSS)g++ $(VITA_ARCH) -Wl,-q -o $@ $(KV_VITA_OBJ) $(KV_VITA_LIBS) -lstdc++   # vitaGL's GLSL preprocessor is C++

$(B)/vita/kingdomrush.vpk: $(B)/vita/eboot.elf
	cd $(B)/vita && $(VITASDK)/bin/vita-elf-create eboot.elf eboot.velf >/dev/null
	cd $(B)/vita && $(VITASDK)/bin/vita-make-fself -s -c eboot.velf eboot.bin
	cd $(B)/vita && $(VITASDK)/bin/vita-mksfoex -s TITLE_ID=$(VITA_TITLE_ID) -s APP_VER=$(KV_APP_VER) -d ATTRIBUTE2=12 "$(VITA_TITLE)" param.sfo
	cd $(B)/vita && $(VITASDK)/bin/vita-pack-vpk -s param.sfo -b eboot.bin kingdomrush.vpk
	@ls -la $@

# The same on LuaJIT 2.1, as a second app (KRVT00002) so the 2.0 one stays installed for comparison. It shares
# ux0:data/kingdomrush (game zip, save, overlay) and reads the converted bytecode from ux0:data/kingdomrush/overlay21,
# staged in build/vita-data/overlay21 (only the .lua files of $(GAME21); game data: never in git).
.PHONY: vita21 vita21-overlay
vita21: $(B)/vita21/kingdomrush21.vpk
KV_VITA21_OBJ := $(patsubst src/kv/%.c,$(B)/obj-vita21/%.o,$(KV_VITA_SRC))
$(B)/obj-vita21/%.o: src/kv/%.c $(KV_HDR) $(VGL_LIB) $(LJ21_VITA_LIB) | $(VOAAC_VITA_LIB)
	@mkdir -p $(dir $@)
	$(VCC) $(subst -I$(LJ_INC),-I$(B)/luajit21-vita/src,$(KV_VITA_CFLAGS)) -c $< -o $@
$(B)/vita21/eboot.elf: $(KV_VITA21_OBJ) $(LJ21_VITA_LIB) $(VGL_LIB)
	@mkdir -p $(dir $@)
	VITASDK=$(VITASDK) bash scripts/vita_link.sh $@ $(VITACROSS)g++ $(VITA_ARCH) -Wl,-q -o $@ $(KV_VITA21_OBJ) $(subst $(LJ_VITA_LIB),$(LJ21_VITA_LIB),$(KV_VITA_LIBS)) -lstdc++
$(B)/vita21/kingdomrush21.vpk: $(B)/vita21/eboot.elf
	cd $(B)/vita21 && $(VITASDK)/bin/vita-elf-create eboot.elf eboot.velf >/dev/null
	cd $(B)/vita21 && $(VITASDK)/bin/vita-make-fself -s -c eboot.velf eboot.bin
	cd $(B)/vita21 && $(VITASDK)/bin/vita-mksfoex -s TITLE_ID=KRVT00002 -d ATTRIBUTE2=12 "Kingdom Rush (LuaJIT 2.1)" param.sfo
	cd $(B)/vita21 && $(VITASDK)/bin/vita-pack-vpk -s param.sfo -b eboot.bin kingdomrush21.vpk
	@ls -la $@
# The 2.1 eboot under the main app's title id (KRVT00001): the owner's overclock is set per app (KRVT00002 ran at
# 333/111 MHz on 2026-12-09), so 2.1 is measured and played as the main app. Installed with scripts/vita_run_boot21main.json.
.PHONY: vita21-main
vita21-main: $(B)/vita21main/kingdomrush.vpk
$(B)/vita21main/kingdomrush.vpk: $(B)/vita21/kingdomrush21.vpk
	@mkdir -p $(dir $@)
	cp $(B)/vita21/eboot.bin $(B)/vita21main/eboot.bin
	cd $(B)/vita21main && $(VITASDK)/bin/vita-mksfoex -s TITLE_ID=$(VITA_TITLE_ID) -d ATTRIBUTE2=12 "$(VITA_TITLE)" param.sfo
	cd $(B)/vita21main && $(VITASDK)/bin/vita-pack-vpk -s param.sfo -b eboot.bin kingdomrush.vpk
	@ls -la $@
# The tester package as testers get it, installed beside the owner's app to try the first-launch setup on the owner's
# Vita: title KRVT00003, data folder ux0:data/KingdomRushVita (was kingdomrush_tester) (the exe is copied there; the owner's data is not used).
# Only kv_main.c differs (KV_ROOT_DIR); the rest are the normal objects.
# Safe app. (Neither a safe nor an unsafe app can write its own ux0:app/<id>/sce_sys, Vita 2026-12-10: the setup
# builds an installable app folder with the tester's LiveArea art instead, see kv_setup.c.)
TESTER_FSELF_FLAGS ?= -s
.PHONY: vita-tester
vita-tester: $(B)/vita-tester/KingdomRushVita.vpk
$(B)/obj-vita-tester/kv_main.o: src/kv/kv_main.c $(KV_HDR) $(VGL_LIB) $(LJ_VITA_LIB) | $(VOAAC_VITA_LIB)
	@mkdir -p $(dir $@)
	$(VCC) $(KV_VITA_CFLAGS) -DKV_ROOT_DIR='"ux0:data/KingdomRushVita"' -DKV_ROOT_OLD_DIR='"ux0:data/kingdomrush_tester"' -c $< -o $@
KV_VITA_TESTER_OBJ := $(filter-out $(B)/obj-vita/kv_main.o,$(KV_VITA_OBJ)) $(B)/obj-vita-tester/kv_main.o
$(B)/vita-tester/eboot.elf: $(KV_VITA_TESTER_OBJ) $(LJ_VITA_LIB) $(VGL_LIB) $(VOAAC_VITA_LIB)
	@mkdir -p $(dir $@)
	VITASDK=$(VITASDK) bash scripts/vita_link.sh $@ $(VITACROSS)g++ $(VITA_ARCH) -Wl,-q -o $@ $(KV_VITA_TESTER_OBJ) $(KV_VITA_LIBS) -lstdc++
$(B)/vita-tester/KingdomRushVita.vpk: $(B)/vita-tester/eboot.elf
	cd $(B)/vita-tester && $(VITASDK)/bin/vita-elf-create eboot.elf eboot.velf >/dev/null
	cd $(B)/vita-tester && $(VITASDK)/bin/vita-make-fself $(TESTER_FSELF_FLAGS) -c eboot.velf eboot.bin
	cd $(B)/vita-tester && $(VITASDK)/bin/vita-mksfoex -s TITLE_ID=KRVT00003 -s APP_VER=$(KV_APP_VER) -d ATTRIBUTE2=12 "Kingdom Rush Vita" param.sfo
	cd $(B)/vita-tester && $(VITASDK)/bin/vita-pack-vpk -s param.sfo -b eboot.bin KingdomRushVita.vpk
	@ls -la $@

# Third-party licence texts for the shipped eboot (from the sources we build, plus VitaSDK headers).
$(B)/THIRD_PARTY_NOTICES.txt: scripts/notices.sh
	bash scripts/notices.sh > $@

# LGPL-3.0 relink kit for vitaGL / vitaShaRK (docs/RELINK.md): our objects + the other static libs + link script.
.PHONY: relink-kit
relink-kit: $(B)/vita-tester/KingdomRushVita.vpk $(B)/THIRD_PARTY_NOTICES.txt
	@rm -rf $(B)/relink && mkdir -p $(B)/relink/obj $(B)/relink/lib
	cp $(KV_VITA_TESTER_OBJ) $(B)/relink/obj/
	cp $(LJ_VITA_LIB) $(B)/relink/lib/libluajit.a
	cp $(VOAAC_VITA_LIB) $(B)/relink/lib/libvo-aacenc.a
	cp docs/RELINK.md VERSION LICENSE $(B)/THIRD_PARTY_NOTICES.txt scripts/vita_link.sh $(B)/relink/
	printf 'vitaGL commit %s\nbuild flags: %s\n' "$$(git -C $(VGL_DIR) log -1 --format=%H)" "$(VGL_FLAGS)" > $(B)/relink/vitagl.txt
	sed -e 's|@OBJS@|$(notdir $(KV_VITA_TESTER_OBJ))|' -e 's|@LIBS@|$(filter -l%,$(KV_VITA_LIBS))|' \
	    -e 's|@APP_VER@|$(KV_APP_VER)|' -e 's|@ARCH@|$(VITA_ARCH)|' scripts/relink.sh.in > $(B)/relink/relink.sh
	chmod +x $(B)/relink/relink.sh
	tar -C $(B) -czf $(B)/KingdomRushVita_relink_$(KV_VERSION).tar.gz relink
	@ls -la $(B)/KingdomRushVita_relink_$(KV_VERSION).tar.gz

# What testers get: the VPK, README (install guide), CHANGELOG and the licence notices. No game data: checked below.
.PHONY: tester-package
tester-package: $(B)/vita-tester/KingdomRushVita.vpk README.md CHANGELOG.md LICENSE $(B)/THIRD_PARTY_NOTICES.txt
	@rm -rf $(B)/tester-package && mkdir -p $(B)/tester-package
	cp $(B)/vita-tester/KingdomRushVita.vpk README.md CHANGELOG.md LICENSE $(B)/THIRD_PARTY_NOTICES.txt $(B)/tester-package/
	cd $(B)/tester-package && zip -q -X KingdomRushVita_$(KV_VERSION).zip KingdomRushVita.vpk README.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.txt
	@unzip -l $(B)/tester-package/KingdomRushVita_$(KV_VERSION).zip
	@! unzip -l $(B)/vita-tester/KingdomRushVita.vpk | grep -i -E '\.(png|jpg|ogg|ttf|otf|lua)$$' || { echo "game-like files in the tester VPK"; exit 1; }

# The owner's personal VPK: the normal app (KRVT00001) plus LiveArea art made from the owner's own game copy
# (tools/livearea_personal.py -> build/livearea_personal, game art: never in git, never shared). Pillow runs on the
# Windows side (no pip in WSL); the art is made once and reused.
.PHONY: vita-personal
vita-personal: $(B)/vita-personal/kingdomrush.vpk
$(B)/vita-personal/kingdomrush.vpk: $(B)/vita/kingdomrush.vpk
	@test -f $(B)/livearea_personal/sce_sys/icon0.png || { echo "run tools/livearea_personal.py build/game build/livearea_personal first"; exit 1; }
	@mkdir -p $(dir $@)
	cd $(B)/vita && $(VITASDK)/bin/vita-pack-vpk -s param.sfo -b eboot.bin \
	  -a ../livearea_personal/sce_sys/icon0.png=sce_sys/icon0.png -a ../livearea_personal/sce_sys/pic0.png=sce_sys/pic0.png \
	  -a ../livearea_personal/sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png \
	  -a ../livearea_personal/sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png \
	  -a ../livearea_personal/sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml \
	  ../vita-personal/kingdomrush.vpk
	@ls -la $@

vita21-overlay: $(GAME21)/.converted
	rm -rf $(B)/vita-data/overlay21 && mkdir -p $(B)/vita-data/overlay21
	cd $(GAME21) && find . -name '*.lua' | xargs cp --parents -t $(CURDIR)/$(B)/vita-data/overlay21
	# like the Vita zip: no Full HD image set but the launcher's (an overlay file the zip lacks would appear to the game)
	find $(B)/vita-data/overlay21/_assets/kr1-desktop/images/fullhd -mindepth 1 -maxdepth 1 ! -name 'screen_settings*' -exec rm -rf {} +
	@find $(B)/vita-data/overlay21 -name '*.lua' | wc -l | sed 's/$$/ converted .lua files/'; du -sh $(B)/vita-data/overlay21

$(B)/tools/mkdxt: tools/mkdxt.c src/kv/kv_dxt.c src/kv/kv_dxt.h
	@mkdir -p $(dir $@)
	cc -O2 -Wall -Wextra -Wno-unused-function -Ithird_party/stb tools/mkdxt.c src/kv/kv_dxt.c -o $@ -lm

# Game data for the owner's Vita: everything but the Full HD image set (the Vita uses the "ipad" set), plus a
# settings file for 960x544 at 30 FPS. Staged in build/vita-data (git-ignored), uploaded by scripts/vita_data_upload.sh.
# T5: the "ipad" atlases become DXT5 (DDS bytes under the same .png names, tools/mkdxt.c): a quarter of the GPU memory,
# and no PNG decode in RAM. The per-file quality (PSNR) goes to build/vita-data/dxt.txt.
DXT_DIR := _assets/kr1-desktop/images/ipad
vita-data: $(GAME)/.extracted tools/mkzip.py $(B)/tools/mkdxt
	rm -rf $(B)/vita-data && mkdir -p $(B)/vita-data/save/kingdom_rush $(B)/vita-data/dxt
	cd $(GAME) && ls $(DXT_DIR)/*.png | xargs -P $$(nproc) -n 8 $(CURDIR)/$(B)/tools/mkdxt . $(CURDIR)/$(B)/vita-data/dxt \
	  > $(CURDIR)/$(B)/vita-data/dxt.txt
	@awk '{n++; s+=$$NF=="dB"?0:0} END {print "dxt5:", n, "images"}' $(B)/vita-data/dxt.txt
	@sort -t' ' -k11 -n $(B)/vita-data/dxt.txt | head -3 | sed 's/^/  lowest psnr: /'
	python3 -I tools/mkzip.py $(GAME) $(B)/vita-data/game.zip --exclude _assets/kr1-desktop/images/fullhd --exclude .extracted \
	  --keep _assets/kr1-desktop/images/fullhd/screen_settings --overlay $(B)/vita-data/dxt   # the launcher always uses its Full HD art
	cp tests/vita_settings.lua $(B)/vita-data/save/kingdom_rush/settings.lua
	$(MAKE) --no-print-directory vita-overlay
	@du -sh $(B)/vita-data/*

# Data updates as loose files in build/vita-data/overlay (uploaded to ux0:data/kingdomrush/overlay/, they replace the
# zip's files of the same path). Music: Ogg Vorbis -> KVAA (hardware AAC, tools/mkaac.py) for the 1 ms audio budget.
MUSIC_DIR := _assets/kr1-desktop/sounds/files
vita-overlay: $(GAME)/.extracted tools/mkaac.py
	rm -rf $(B)/vita-data/overlay && mkdir -p $(B)/vita-data/overlay
	cd $(GAME) && { ls $(MUSIC_DIR)/Music*.ogg; find $(MUSIC_DIR) -name '*.ogg' -size +300k; } | sort -u \
	  | xargs -P $$(nproc) -n 2 python3 -I $(CURDIR)/tools/mkaac.py . $(CURDIR)/$(B)/vita-data/overlay > $(CURDIR)/$(B)/vita-data/aac.txt
	@wc -l < $(B)/vita-data/aac.txt | sed 's/^/music to AAC: /'; du -sh $(B)/vita-data/overlay
