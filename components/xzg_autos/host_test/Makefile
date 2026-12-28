# Host tests for components/xzg_autos (A2). Local only, no CI.
#   make -C components/xzg_autos/host_test test
#   make ... test ENGINE_DIR=/path/to/other/components/xzg_autos   (test another checkout's engine, read-only)
#   make ... test FUZZ_SECS=60
#   make ... CJSON_DIR=/path/with/cJSON.c
# Build output goes to $(OUT) (default /tmp/xzg_autos_host_test), never into the source tree.

HERE       := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
COMP       := $(abspath $(HERE)/..)
ENGINE_DIR ?= $(COMP)
REPO       := $(abspath $(COMP)/../..)
OUT        ?= /tmp/xzg_autos_host_test
FUZZ_SECS  ?= 10

# cJSON: explicit CJSON_DIR, else managed_components of this or a sibling checkout, else $IDF_PATH
CJSON_CANDIDATES := $(CJSON_DIR) \
    $(REPO)/managed_components/espressif__cjson/cJSON \
    $(wildcard $(REPO)/../*/managed_components/espressif__cjson/cJSON) \
    $(IDF_PATH)/components/json/cJSON
CJSON := $(firstword $(foreach d,$(CJSON_CANDIDATES),$(if $(wildcard $(d)/cJSON.c),$(d))))

CC      ?= cc
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
CFLAGS  += -std=gnu11 -g -O1 -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers $(SAN) \
           -I$(ENGINE_DIR)/include -I$(ENGINE_DIR)/src -I$(CJSON) \
           -DEXAMPLE_JSON='"$(COMP)/schema/example.json"'
LDFLAGS += $(SAN) -lm

ENGINE_SRC := $(wildcard $(ENGINE_DIR)/src/*.c)
TESTS      := test_parse test_eval test_limits test_time test_fuzz
BINS       := $(addprefix $(OUT)/,$(TESTS))
ENV        := ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 UBSAN_OPTIONS=print_stacktrace=1

# detect_leaks is unsupported by Apple clang's ASan: drop it there
ifeq ($(shell uname -s),Darwin)
ENV := ASAN_OPTIONS=abort_on_error=0 UBSAN_OPTIONS=print_stacktrace=1
endif

.PHONY: all test clean check-cjson
all: check-cjson $(BINS)

check-cjson:
	@test -n "$(CJSON)" || { echo "cJSON not found: run an IDF build once (managed_components) or set CJSON_DIR / IDF_PATH"; exit 1; }

$(OUT)/libengine.a: $(ENGINE_SRC) $(CJSON)/cJSON.c | $(OUT)
	@rm -rf $(OUT)/obj && mkdir -p $(OUT)/obj
	cd $(OUT)/obj && $(CC) $(CFLAGS) -c $(ENGINE_SRC) && $(CC) $(CFLAGS) -Wno-deprecated-declarations -c $(CJSON)/cJSON.c
	ar rcs $@ $(OUT)/obj/*.o

$(OUT)/%: $(HERE)/%.c $(HERE)/harness.h $(OUT)/libengine.a
	$(CC) $(CFLAGS) -o $@ $< $(OUT)/libengine.a $(LDFLAGS)

$(OUT):
	mkdir -p $@

# every suite runs even if an earlier one fails; exit status = any failure
test: all
	@rc=0; for t in $(TESTS); do echo "== $$t"; \
	  $(ENV) FUZZ_SECS=$(FUZZ_SECS) $(OUT)/$$t || rc=1; done; \
	  echo; if [ $$rc = 0 ]; then echo "ALL HOST TESTS PASSED"; else echo "HOST TESTS FAILED"; fi; exit $$rc

clean:
	rm -rf $(OUT)
