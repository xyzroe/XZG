# Host unit tests / harness for components/xzg_zigbee (no IDF). `make test`, `make harness`.
C = ../../components/xzg_zigbee
CJ ?= $(firstword $(wildcard ../../managed_components/espressif__cjson/cJSON $(HOME)/xzg_development/XZG_esp-idf/managed_components/espressif__cjson/cJSON))
CFLAGS += -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -g -I$(C)/include -I$(C)/adapter -I$(C)/core -I$(C)/transport -I. -I$(CJ) -DZB_HOST=1
B = build
all: test
$(B):
	mkdir -p $(B)
$(B)/test_codec: test_codec.c $(C)/adapter/mt.c $(C)/core/zclf.c | $(B)
	$(CC) $(CFLAGS) -o $@ $^ -lm
test: $(B)/test_codec
	$(B)/test_codec
.PHONY: all test
