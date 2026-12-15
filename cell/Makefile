# Verra cell. Linux build (development) and QNX 8.0 build from the same source.
#   make            -> build/linux/{vr_cell,fake_brain,libgrasp.so}
#   make qnx        -> build/qnx-x86_64/vr_cell   (needs: source ~/qnx800/qnxsdp-env.sh)
#   make qnx-arm    -> build/qnx-aarch64le/vr_cell (Pi 4)
SRC  = src/vr_cell.c src/arm.c src/grasp.c src/ipc.c src/net.c src/skill_ipc.c src/servo_out.c
HDR  = src/*.h ../common/verra.h ../common/verra_skill.h
CFLAGS = -O2 -Wall -Wextra -std=gnu11

all: build/linux/vr_cell build/linux/fake_brain build/linux/libgrasp.so build/linux/burn

build/linux/vr_cell: $(SRC) $(HDR)
	@mkdir -p $(@D); gcc $(CFLAGS) -o $@ $(SRC) -lpthread -lm
build/linux/burn: tools/burn.c
	@mkdir -p $(@D); gcc $(CFLAGS) -o $@ tools/burn.c -lpthread
build/linux/fake_brain: tools/fake_brain.c src/ipc.c $(HDR)
	@mkdir -p $(@D); gcc $(CFLAGS) -o $@ tools/fake_brain.c src/ipc.c
build/linux/libgrasp.so: src/grasp.c src/grasp.h src/grasp_net_weights.h
	@mkdir -p $(@D); gcc $(CFLAGS) -shared -fPIC -o $@ src/grasp.c -lm

qnx: build/qnx-x86_64/vr_cell build/qnx-x86_64/fake_brain build/qnx-x86_64/burn
build/qnx-x86_64/burn: tools/burn.c
	@mkdir -p $(@D); qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -std=gnu11 -o $@ tools/burn.c
build/qnx-x86_64/vr_cell: $(SRC) $(HDR)
	@mkdir -p $(@D); qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -std=gnu11 -o $@.tmp $(SRC) -lm -lsocket && mv -f $@.tmp $@
build/qnx-x86_64/fake_brain: tools/fake_brain.c src/ipc.c $(HDR)
	@mkdir -p $(@D); qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -std=gnu11 -o $@ tools/fake_brain.c src/ipc.c -lsocket
qnx-arm: $(SRC) $(HDR) tools/fake_brain.c tools/burn.c
	@mkdir -p build/qnx-aarch64le/skills
	qcc -Vgcc_ntoaarch64le -O2 -Wall -Wextra -std=gnu11 -o build/qnx-aarch64le/vr_cell $(SRC) -lm -lsocket
	qcc -Vgcc_ntoaarch64le -O2 -Wall -Wextra -std=gnu11 -o build/qnx-aarch64le/fake_brain tools/fake_brain.c src/ipc.c -lsocket
	qcc -Vgcc_ntoaarch64le -O2 -Wall -Wextra -std=gnu11 -o build/qnx-aarch64le/burn tools/burn.c
	for s in ../skills/shaft_v2.c skills/bad_sleep.c skills/bad_crash.c skills/bad_range.c; do \
	  qcc -Vgcc_ntoaarch64le -O2 -Wall -Wextra -Werror -std=gnu11 -I../common -o build/qnx-aarch64le/skills/$$(basename $$s .c) $(SKILLSRC) $$s -lm -lsocket || exit 1; done

clean:
	rm -rf build
.PHONY: all qnx qnx-arm clean

# one skill = one process:  make skill SKILL=skills/hose_coil_v1.c [TARGET=qnx]
# skills include "verra_skill.h" (found in ../common); warnings are errors for skills
SKILLSRC = src/vr_skill.c src/skill_ipc.c src/ipc.c src/vs_lib.c
SKILLNAME = $(basename $(notdir $(SKILL)))
skill:
	@test -n "$(SKILL)" || (echo "make skill SKILL=skills/x.c"; exit 2)
ifeq ($(TARGET),qnx)
	@mkdir -p build/qnx-x86_64/skills; qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -Werror -std=gnu11 -I../common -o build/qnx-x86_64/skills/$(SKILLNAME).tmp $(SKILLSRC) $(SKILL) -lm -lsocket && mv -f build/qnx-x86_64/skills/$(SKILLNAME).tmp build/qnx-x86_64/skills/$(SKILLNAME)
else ifeq ($(TARGET),qnx-arm)
	@mkdir -p build/qnx-aarch64le/skills; qcc -Vgcc_ntoaarch64le -O2 -Wall -Wextra -Werror -std=gnu11 -I../common -o build/qnx-aarch64le/skills/$(SKILLNAME).tmp $(SKILLSRC) $(SKILL) -lm -lsocket && mv -f build/qnx-aarch64le/skills/$(SKILLNAME).tmp build/qnx-aarch64le/skills/$(SKILLNAME)
else
	@mkdir -p build/linux/skills; gcc $(CFLAGS) -Werror -I../common -o build/linux/skills/$(SKILLNAME) $(SKILLSRC) $(SKILL) -lm
endif
.PHONY: skill

# vr_cell with the grasp net trained on two-camera fused frames (net/grasp_net_weights_two.h); camera A/B only
build/linux/vr_cell_two: $(SRC) $(HDR) net/grasp_net_weights_two.h
	@mkdir -p $(@D); gcc $(CFLAGS) -I net -DGRN_WEIGHTS='"grasp_net_weights_two.h"' -o $@ $(SRC) -lpthread -lm
