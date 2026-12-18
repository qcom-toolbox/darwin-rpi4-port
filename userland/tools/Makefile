# SPDX-License-Identifier: BSD-2-Clause
# M8c base tools: libSystem-only subsets of Apple's shell_cmds, file_cmds and text_cmds
# (Blueberry Pie ports, pinned). Build in Ubuntu-26.04:  make -C userland/tools
# Output tree: obj/root/{bin,usr/bin,...}. Tools that need prebuilt ports (ls: libutil+curses,
# tail/du: libutil, wc/df: libxo, grep: bz2/lzma/z) wait for M8d.
BUILD ?= /root/build

SHELL_CMDS_COMMIT := 1a96a6fa76a3ec16333ab917443f76faf3e0c494
FILE_CMDS_COMMIT  := 6a87df50d2eda509e42b331e7e70bdfb74e43860
TEXT_CMDS_COMMIT  := a11b2099c424209f312fcc18f46fc189650ed385

SHELL_CMDS_WANT := uname sleep env pwd echo date hostname printenv true false yes basename dirname which kill
FILE_CMDS_WANT  := mkdir rm cp mv ln chmod chown touch stat
TEXT_CMDS_WANT  := cat head uniq tr cut sed

# M8d: tools that link Blueberry Pie's ports, built from source by build/ports.sh and unpacked
# into out/ports-root (never the SDK's downloaded copies).
PORTS_ROOT ?= $(abspath $(CURDIR)/../../out/ports-root)
PORT_LIBS  := -lutil -lcurses -lxo -lz -lbz2 -llzma
FILE_CMDS_PORTS_WANT := ls du df
TEXT_CMDS_PORTS_WANT := tail wc grep

OBJ := $(CURDIR)/obj

all: shell_cmds file_cmds text_cmds ports-tools

ports-tools: fetch-file_cmds fetch-text_cmds
	[ -d $(PORTS_ROOT)/usr/lib ] || { echo "no $(PORTS_ROOT) (build/ports.sh, then build/ports-root.sh)" >&2; exit 1; }
	$(MAKE) -f $(CURDIR)/tools.mk S=$(BUILD)/file_cmds OBJ=$(OBJ) WANT="$(FILE_CMDS_PORTS_WANT)" ALLOWED_LIBS="$(PORT_LIBS)" PORTS_ROOT=$(PORTS_ROOT)
	$(MAKE) -f $(CURDIR)/tools.mk S=$(BUILD)/text_cmds OBJ=$(OBJ) WANT="$(TEXT_CMDS_PORTS_WANT)" ALLOWED_LIBS="$(PORT_LIBS)" PORTS_ROOT=$(PORTS_ROOT)

fetch-%:
	[ -d $(BUILD)/$*/.git ] || git clone -q https://github.com/blueberrypieos/$* $(BUILD)/$*
	git -C $(BUILD)/$* checkout -q $($(shell echo $* | tr a-z A-Z)_COMMIT)
	test "$$(git -C $(BUILD)/$* rev-parse HEAD)" = $($(shell echo $* | tr a-z A-Z)_COMMIT)

shell_cmds file_cmds text_cmds: %: fetch-%
	$(MAKE) -f $(CURDIR)/tools.mk S=$(BUILD)/$* OBJ=$(OBJ) WANT="$($(shell echo $* | tr a-z A-Z)_WANT)"

clean:
	rm -rf $(OBJ)

.PHONY: all clean shell_cmds file_cmds text_cmds ports-tools
