# SPDX-License-Identifier: BSD-2-Clause
# Build a chosen subset of one Blueberry Pie tool repository (Apple's shell_cmds, file_cmds,
# text_cmds…) from its debian/tools.mk (TOOLS, <tool>_SRCS, _DIR, _FLAGS, _LIBS), with the
# compile flags of pietoolchain's tools.mk (BSD-2-Clause, (c) 2026 The Blueberry Pie OS
# Authors). Only tools that link nothing beyond libSystem and need no yacc/lex are allowed.
#
#   make -f tools.mk S=<repo checkout> OBJ=<obj dir> WANT="tool ..."
# Output: $(OBJ)/root/<_DIR>/<tool>
TC      ?= /usr/lib/pietoolchain/toolchain
SDK     ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

.DEFAULT_GOAL := all
TOOLS :=
include $(S)/debian/tools.mk

CFLAGS  := -arch arm64 -mcpu=cortex-a72+nocrypto -isysroot $(SDK) -mmacosx-version-min=26.5 \
           -DTARGET_OS_EXCLAVECORE=0 -DTARGET_OS_EXCLAVEKIT=0 -Os -g -fno-common -fstack-protector-strong \
           -isystem $(SDK)/usr/local/include -Wno-deprecated-non-prototype
LDFLAGS := -arch arm64 -isysroot $(SDK) -mmacosx-version-min=26.5 -Wl,-adhoc_codesign

# M8d: libraries a tool may link besides libSystem, taken from PORTS_ROOT (our from-source
# builds of Blueberry Pie's ports, build/ports.sh, unpacked) and never from the SDK's copies.
ALLOWED_LIBS ?=
PORTS_ROOT   ?=
ifneq ($(strip $(ALLOWED_LIBS)),)
CFLAGS  += -I$(PORTS_ROOT)/usr/include
LDFLAGS += -L$(PORTS_ROOT)/usr/lib -Wl,-search_paths_first
endif

$(foreach t,$(WANT),$(if $(filter $(t),$(TOOLS)),,$(error $(t) is not a tool of $(S))))
$(foreach t,$(WANT),$(if $(filter-out $(ALLOWED_LIBS),$($(t)_LIBS)),$(error $(t) links $(filter-out $(ALLOWED_LIBS),$($(t)_LIBS)): not allowed)))
$(foreach t,$(WANT),$(if $(filter %.y %.l %.cc %.cpp,$($(t)_SRCS)),$(error $(t) needs yacc/lex/C++)))

define tool_rules
$(1)_OBJS := $$(patsubst %.c,$(OBJ)/$(1)/%.o,$$($(1)_SRCS))
$(OBJ)/$(1)/%.o: $(S)/%.c
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS) $$($(1)_FLAGS) -c $$< -o $$@
$(OBJ)/root/$$($(1)_DIR)/$(1): $$($(1)_OBJS)
	@mkdir -p $$(dir $$@)
	$(CC) $(LDFLAGS) $$^ $$($(1)_LIBS) -o $$@
endef
$(foreach t,$(WANT),$(eval $(call tool_rules,$(t))))

all: $(foreach t,$(WANT),$(OBJ)/root/$($(t)_DIR)/$(t))

.PHONY: all
