# ---- vo-aacenc (VisualOn AAC-LC encoder, Apache 2.0; https://github.com/mstorsjo/vo-aacenc) ----
# For the tester package's on-device setup: the game's Ogg music -> AAC for the Vita's hardware decoder (kv_aac.c),
# as tools/mkaac.py does with ffmpeg on the PC. Fetched into third_party/src (not in git), built as plain C.
VOAAC_DIR := third_party/src/vo-aacenc
VOAAC_SRC := common/cmnMemory.c aacenc/basic_op/basicop2.c aacenc/basic_op/oper_32b.c \
  $(addprefix aacenc/src/,aac_rom.c aacenc.c aacenc_core.c adj_thr.c band_nrg.c bit_cnt.c bitbuffer.c bitenc.c \
  block_switch.c channel_map.c dyn_bits.c grp_data.c interface.c line_pe.c memalign.c ms_stereo.c pre_echo_control.c \
  psy_configuration.c psy_main.c qc_main.c quantize.c sf_estim.c spreading.c stat_bits.c tns.c transform.c)
VOAAC_INC := -I$(VOAAC_DIR) -I$(VOAAC_DIR)/aacenc/inc -I$(VOAAC_DIR)/aacenc/basic_op -I$(VOAAC_DIR)/common/include -D__unused=
VOAAC_PC_LIB   := $(B)/voaac-pc/libvoaac.a
VOAAC_VITA_LIB := $(B)/voaac-vita/libvoaac.a

$(VOAAC_DIR)/.git:
	git clone -q --depth 1 https://github.com/mstorsjo/vo-aacenc.git $(VOAAC_DIR)

$(B)/voaac-pc/%.o: $(VOAAC_DIR)/.git
	@mkdir -p $(dir $@)
	$(CC) -O2 -w $(VOAAC_INC) -c $(VOAAC_DIR)/$*.c -o $@
$(VOAAC_PC_LIB): $(addprefix $(B)/voaac-pc/,$(VOAAC_SRC:.c=.o))
	$(AR) rcs $@ $^

$(B)/voaac-vita/%.o: $(VOAAC_DIR)/.git
	@mkdir -p $(dir $@)
	$(VITACROSS)gcc $(VITA_ARCH) -O2 -w $(VOAAC_INC) -c $(VOAAC_DIR)/$*.c -o $@
$(VOAAC_VITA_LIB): $(addprefix $(B)/voaac-vita/,$(VOAAC_SRC:.c=.o))
	$(VITACROSS)ar rcs $@ $^
