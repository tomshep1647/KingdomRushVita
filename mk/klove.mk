# ---- T3: klove, the LÖVE 0.10.2-compatible runtime ----
KV_COMMON := kv_core kv_stick kv_touchfilter kv_fs kv_event kv_input kv_gfx kv_image kv_font kv_batch kv_audio kv_thread kv_misc kv_utf8 kv_dxt kv_aac kv_gcinfo kv_bench kv_setup kv_main
KV_PC_SRC := $(addprefix src/kv/,$(addsuffix .c,$(KV_COMMON) kv_plat_sdl))
KV_PC_OBJ := $(patsubst src/kv/%.c,$(B)/obj-pc/%.o,$(KV_PC_SRC))
KV_HDR    := $(wildcard src/kv/*.h)
KV_CFLAGS := -O2 -g -Wall -Wno-unused-function -I$(LJ_INC) -Ithird_party/stb $(VOAAC_INC) $(shell sdl2-config --cflags)
KV_LIBS   := $(LJ_PC_LIB) $(VOAAC_PC_LIB) $(shell sdl2-config --libs) -lGL -lm -lpthread -ldl

.PHONY: klove test-klove shots api-scan
klove: $(B)/klove

$(B)/obj-pc/%.o: src/kv/%.c $(KV_HDR) $(LJ_PC_LIB) | $(VOAAC_PC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(KV_CFLAGS) -c $< -o $@

$(B)/klove: $(KV_PC_OBJ) $(LJ_PC_LIB) $(VOAAC_PC_LIB)
	$(CC) -o $@ $(KV_PC_OBJ) $(KV_LIBS)

# klove on LuaJIT 2.1 (runs $(GAME21), the converted bytecode)
KV_PC21_OBJ := $(patsubst src/kv/%.c,$(B)/obj-pc21/%.o,$(KV_PC_SRC))
klove21: $(B)/klove21 $(GAME21)/.converted
$(B)/obj-pc21/%.o: src/kv/%.c $(KV_HDR) $(LJ21_PC_LIB) | $(VOAAC_PC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(subst -I$(LJ_INC),-I$(B)/luajit21-pc/src,$(KV_CFLAGS)) -c $< -o $@
$(B)/klove21: $(KV_PC21_OBJ) $(LJ21_PC_LIB)
	$(CC) -o $@ $(KV_PC21_OBJ) $(subst $(LJ_PC_LIB),$(LJ21_PC_LIB),$(KV_LIBS))

# Boot the game on PC for 25 s and save screenshots (needs a display; WSLg gives DISPLAY=:0)
shots: $(B)/klove $(GAME)/.extracted
	@mkdir -p $(B)/shots
	DISPLAY=$${DISPLAY:-:0} KV_NOAUDIO=$${KV_NOAUDIO:-} $(B)/klove $(GAME) --quit-after $${SECS:-25} --shots $(B)/shots \
	  --shot-every $${EVERY:-5} $${SCRIPT:+--script $$SCRIPT} --log $(B)/klove.log

test-klove: $(B)/klove

# Which love.* functions the game's bytecode references (static scan, tools/love_api_scan.lua) -> build/love_api.txt
api-scan: $(LJ_PC_LIB)
	LUA_PATH="$(B)/luajit-pc/src/?.lua;tools/?.lua;;" $(B)/luajit-pc/src/luajit tools/love_api_scan.lua $(GAME) > $(B)/love_api.txt
	@wc -l $(B)/love_api.txt
