# The DRAGON BALL FighterZ mod library's unit tests (dm/mods/dbfz): make -C dm/mods/dbfz/tests run. They need no game profile and no host: the library sees the
# host only through dm/host/dm_mod.h's table, which t_dbfz.c fills (Linux and macOS). Build output goes to build/ (not committed)
B = build
SAN ?=
CLANG = clang $(SAN)
CFLAGS = -O1 -g -Wall -Wextra -Wno-unused-function -D_GNU_SOURCE -I../../../host
.DEFAULT_GOAL := run
HDR = ../dbfz.h ../../../host/dm_mod.h
$(B):
	mkdir -p $(B)
$(B)/t_dbfz: t_dbfz.c ../dbfz_aspect.c ../mod_dbfz.c $(HDR) | $(B)
	$(CLANG) $(CFLAGS) -o $@ t_dbfz.c -lm
# The shape is read once per run (as on a phone): one run per shape, and one for main's other builds
run: $(B)/t_dbfz
	@for a in 4:3 21:9 1:1 16:9 none other-build; do $(B)/t_dbfz $$a >/dev/null || exit 1; done; echo "t_dbfz: ok"
clean:
	rm -rf $(B)
.PHONY: run clean
