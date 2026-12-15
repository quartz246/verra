# Verra brain: same source, three targets.
#   make linux            -> build/linux/{vr_brain,vr_robot}
#   make qnx              -> build/qnx-x86_64/...   (needs: source ~/qnx800/qnxsdp-env.sh)
#   make qnx-aarch64le    -> build/qnx-aarch64le/... (Raspberry Pi 4)
SRC_B = src/vr_brain.c src/vr_plan.c src/vr_ipc.c
SRC_R = src/vr_robot.c src/vr_robot_core.c src/vr_ipc.c
SRC_N = internal/bench/vr_bench.c src/vr_ipc.c   # internal only (not in the public tree): make bench
HDR   = src/vr_ipc.h src/vr_plan.h src/vr_robot_core.h ../common/verra.h
CFLAGS_COMMON = -O2 -Wall -Wextra -std=gnu11

all: linux

linux: build/linux/vr_brain build/linux/vr_robot build/linux/check_map build/linux/vr_brain_fast
build/linux/vr_brain_fast: $(SRC_B) src/vr_robot_core.c $(HDR) ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -DVR_FAST -o $@.tmp $(SRC_B) src/vr_robot_core.c -lpthread -lm && mv -f $@.tmp $@
build/linux/vr_ramp: internal/bench/vr_ramp.c ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -o $@.tmp internal/bench/vr_ramp.c && mv -f $@.tmp $@
build/linux/vr_bench: $(SRC_N) $(HDR) ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -o $@.tmp $(SRC_N) -lpthread -lm && mv -f $@.tmp $@
build/linux/check_map: tools/check_map.c src/vr_plan.c src/vr_plan.h ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -o $@.tmp tools/check_map.c src/vr_plan.c && mv -f $@.tmp $@
build/linux/vr_brain: $(SRC_B) $(HDR) ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -o $@.tmp $(SRC_B) -lpthread -lm && mv -f $@.tmp $@
build/linux/vr_robot: $(SRC_R) $(HDR) ; mkdir -p $(@D); gcc $(CFLAGS_COMMON) -o $@.tmp $(SRC_R) -lpthread -lm && mv -f $@.tmp $@

qnx: build/qnx-x86_64/vr_brain build/qnx-x86_64/vr_robot
build/qnx-x86_64/vr_ramp: internal/bench/vr_ramp.c ; mkdir -p $(@D); qcc -Vgcc_ntox86_64 $(CFLAGS_COMMON) -o $@.tmp internal/bench/vr_ramp.c -lsocket && mv -f $@.tmp $@
build/qnx-x86_64/vr_bench: $(SRC_N) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntox86_64 $(CFLAGS_COMMON) -o $@.tmp $(SRC_N) -lm && mv -f $@.tmp $@
build/qnx-x86_64/vr_brain: $(SRC_B) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntox86_64 $(CFLAGS_COMMON) -o $@.tmp $(SRC_B) -lm -lsocket && mv -f $@.tmp $@
build/qnx-x86_64/vr_robot: $(SRC_R) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntox86_64 $(CFLAGS_COMMON) -o $@.tmp $(SRC_R) -lm && mv -f $@.tmp $@

qnx-aarch64le: build/qnx-aarch64le/vr_brain build/qnx-aarch64le/vr_robot
build/qnx-aarch64le/vr_bench: $(SRC_N) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntoaarch64le $(CFLAGS_COMMON) -o $@.tmp $(SRC_N) -lm && mv -f $@.tmp $@
build/qnx-aarch64le/vr_brain: $(SRC_B) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntoaarch64le $(CFLAGS_COMMON) -o $@.tmp $(SRC_B) -lm -lsocket && mv -f $@.tmp $@
build/qnx-aarch64le/vr_robot: $(SRC_R) $(HDR) ; mkdir -p $(@D); qcc -Vgcc_ntoaarch64le $(CFLAGS_COMMON) -o $@.tmp $(SRC_R) -lm && mv -f $@.tmp $@

clean: ; rm -rf build
.PHONY: all linux qnx qnx-aarch64le clean
bench: build/linux/vr_bench build/qnx-x86_64/vr_bench build/linux/vr_ramp build/qnx-x86_64/vr_ramp   # internal tools (load generator, IPC bench)
.PHONY: bench

# unit test: every telemetry kind at its worst case fits one datagram
test: build/linux/vr_brain
	bash tools/telemetry_selftest.sh
.PHONY: test
