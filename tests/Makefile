# All paths relative to the repository root. Run make test or make sanitize.
HOST_CC ?= cc
OUT := build-tests/$(if $(SAN),sanitized,normal)
FLAGS := -std=c11 -Wall -Wextra -Werror -O2 -g -Isource
ifneq ($(SAN),)
FLAGS += -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie
endif
TERRAIN := source/terrain.c
WORLD := source/world.c source/formation.c source/naos.c $(TERRAIN)
DRIVE := source/drive.c $(WORLD)
NET := source/net_protocol.c
BINS := test_shared test_expedition_drive test_weather test_landmarks test_trip test_axles test_surface test_crawl test_convoy test_sound test_ride test_drops test_controls test_rocks terrain_test route_drive_test test_net test_game test_save test_guide test_photos
BINS += test_rally test_fleet test_mesas test_talus test_lines test_survey test_atlas test_mud test_ruts test_grounding test_parts
BINS += test_massif test_naos test_marble test_autosave test_profiles
BINS += test_format
BINS += test_tumble test_ranges
$(OUT)/test_ranges: $(WORLD)
$(OUT)/test_ranges $(OUT)/test_game: EXCLUDE := source/world.c
$(OUT)/test_tumble: $(WORLD)
$(OUT)/test_tumble: EXCLUDE := source/world.c
$(OUT)/test_format: source/format.c
BINS += test_achievements test_recovery test_photoworker test_biomes
BINS += test_rim
BINS += test_boulders test_cabins test_crossings
BINS += test_transfer test_motors test_account test_fuel
$(OUT)/test_transfer: source/transfer.c $(NET)
$(OUT)/test_motors: $(DRIVE) source/model.c
$(OUT)/test_account: $(DRIVE) source/account.c source/save.c source/trip.c source/landmarks.c
$(OUT)/test_fuel: $(DRIVE) source/account.c source/station.c source/landmarks.c source/rally.c source/convoy.c $(NET)
$(OUT)/test_crossings: $(DRIVE) source/landmarks.c source/rally.c source/save.c
$(OUT)/test_boulders: $(DRIVE) source/landmarks.c source/weather.c source/rally.c
$(OUT)/test_boulders: EXCLUDE := source/world.c
$(OUT)/test_rim: $(DRIVE) source/landmarks.c source/weather.c
$(OUT)/test_photoworker: EXCLUDE := source/photoworker.c
$(OUT)/test_photoworker: $(DRIVE) $(NET) source/profiles.c source/photoworker.c source/save.c source/photos.c tests/mock/worker/3ds.h
$(OUT)/test_photoworker: FLAGS += -Itests/mock/worker -pthread
$(OUT)/test_biomes: $(DRIVE) source/landmarks.c source/weather.c
$(OUT)/test_recovery: $(DRIVE) source/rally.c source/landmarks.c
$(OUT)/test_achievements: $(DRIVE) source/model.c source/trip.c source/achievements.c source/save.c
$(OUT)/test_profiles: $(DRIVE) source/rally.c source/landmarks.c source/profiles.c source/save.c source/survey.c source/photos.c
$(OUT)/test_autosave: $(DRIVE) source/profiles.c source/autosave.c source/save.c source/survey.c tests/mock/worker/3ds.h
$(OUT)/test_autosave: FLAGS += -Itests/mock/worker -pthread
$(OUT)/test_marble: $(DRIVE) source/rally.c source/save.c source/landmarks.c
$(OUT)/test_naos: source/naos.c $(TERRAIN)
ifneq ($(wildcard $(DEVKITPRO)/libctru/include/3ds/services/uds.h),)
BINS += test_uds
else
$(info SDK headers unavailable. To include the UDS transport suite, set DEVKITPRO.)
endif
.PHONY: check
check: $(addprefix $(OUT)/,$(BINS))
	@set -e; for test in $^; do echo "-- $$test"; "$$test"; done
$(OUT)/test_grounding: $(DRIVE) source/model.c
# The fault harness includes save.c under its own file-operation wrappers.
$(OUT)/test_parts: $(WORLD) source/save.c
$(OUT)/test_parts: EXCLUDE := source/save.c
$(OUT)/test_atlas: $(DRIVE) source/atlas.c source/survey.c
$(OUT)/test_cabins: $(DRIVE) source/atlas.c source/survey.c source/rally.c source/landmarks.c source/save.c
$(OUT)/test_mud: $(DRIVE)
$(OUT)/test_ruts: $(DRIVE) source/ruts.c
$(OUT)/test_survey: source/survey.c
$(OUT)/test_mesas $(OUT)/test_talus $(OUT)/test_lines: $(DRIVE) source/landmarks.c source/weather.c
$(OUT)/test_axles $(OUT)/test_crawl: $(DRIVE)
$(OUT)/test_surface: $(WORLD)
$(OUT)/test_weather: source/weather.c $(TERRAIN)
$(OUT)/test_landmarks: $(DRIVE) source/landmarks.c
$(OUT)/test_trip: $(DRIVE) source/save.c source/trip.c source/model.c
$(OUT)/test_shared: $(DRIVE) $(NET) source/trip.c source/convoy.c
$(OUT)/test_expedition_drive: $(DRIVE) source/trip.c source/landmarks.c source/weather.c
$(OUT)/terrain_test: $(TERRAIN)
$(OUT)/route_drive_test: $(DRIVE)
$(OUT)/test_rocks: $(DRIVE)
$(OUT)/test_ride: source/drive.c source/world.c source/formation.c source/naos.c source/model.c
$(OUT)/test_drops: $(DRIVE)
$(OUT)/test_game: $(DRIVE) source/model.c
$(OUT)/test_save: $(WORLD) source/save.c
$(OUT)/test_guide: $(WORLD) source/save.c source/photos.c
$(OUT)/test_photos: source/photos.c
$(OUT)/test_rally: $(DRIVE)
$(OUT)/test_rally $(OUT)/test_axles $(OUT)/test_game $(OUT)/test_mud $(OUT)/test_drops: source/landmarks.c source/rally.c
$(OUT)/test_fleet: $(DRIVE) $(NET) source/convoy.c
$(OUT)/test_convoy: $(DRIVE) $(NET) source/convoy.c source/model.c
$(OUT)/test_net: $(NET)
$(OUT)/test_uds: $(NET) source/transfer.c source/net.c tests/mock/3ds.h
$(OUT)/test_uds: EXCLUDE := source/net.c
$(OUT)/test_uds: FLAGS += -Itests/mock -isystem "$(DEVKITPRO)/libctru/include"
$(OUT)/%: tests/%.c $(wildcard source/*.h) source/species.def tests/Makefile
	@mkdir -p $(OUT)
	$(HOST_CC) $(FLAGS) $(filter-out $(EXCLUDE),$(filter %.c,$^)) -lm -o $@
