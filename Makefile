# kingdom-rush-vita: LÖVE 0.10.2-compatible runtime (klove) for the owner's GOG Kingdom Rush, PC and PS Vita.
B        := build
-include local.mk
GAMEDIR  ?= $(error set GAMEDIR to the game folder, e.g. in the git-ignored local.mk: GAMEDIR := /mnt/c/.../Kingdom Rush)
GAMEEXE  := $(GAMEDIR)/Kingdom Rush.exe
GAME     := $(B)/game
NPROC    := $(shell nproc)

.PHONY: all extract test clean luajit luajit-pc luajit-vita loadtest
.DEFAULT_GOAL := all

all: luajit-pc $(B)/loadtest

$(B):
	mkdir -p $@

# ---- T1: the game zip appended to the fused exe -> build/game (read-only copy) ----
# unzip exits 1 on "extra bytes at beginning" (the exe stub in front of the zip): that is expected.
extract: $(GAME)/.extracted
$(GAME)/.extracted: | $(B)
	@test -f "$(GAMEEXE)" || { echo "missing $(GAMEEXE) (set GAMEDIR=...)"; exit 1; }
	@if [ -d $(GAME) ]; then chmod -R u+w $(GAME); rm -rf $(GAME); fi
	mkdir -p $(GAME)
	unzip -q -o "$(GAMEEXE)" -d $(GAME); rc=$$?; [ $$rc -le 1 ] || { echo "unzip failed ($$rc)"; exit $$rc; }
	@n=$$(find $(GAME) -type f | wc -l); echo "extracted $$n files into $(GAME)"
	touch $@
	chmod -R a-w $(GAME)

include mk/luajit.mk
include mk/voaac.mk
include mk/klove.mk
include mk/vita.mk

test: all
	@echo "== T1 extract present"; test -f $(GAME)/.extracted || { echo "run make extract"; exit 1; }
	@echo "== T2 LuaJIT load test (PC)"; $(B)/loadtest $(GAME)
	@$(MAKE) --no-print-directory test-klove
	@echo "== stick filter unit test"; cc -O1 -o $(B)/stick_test tests/stick_test.c src/kv/kv_stick.c -lm && $(B)/stick_test
	@echo "== ghost-touch filter unit test"; cc -O1 -Wall -o $(B)/touchfilter_test tests/touchfilter_test.c src/kv/kv_touchfilter.c -lm && $(B)/touchfilter_test
	@echo "== no %z in printf formats"; ! grep -rn '%z' src tests 2>/dev/null
	@echo "ALL TESTS PASSED"

clean:
	rm -rf $(B)/luajit-pc $(B)/luajit-vita $(B)/loadtest $(B)/obj $(B)/vita
