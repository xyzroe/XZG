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
$(B)/test_ezsp: test_ezsp.c $(C)/adapter/ash.c | $(B)
	$(CC) $(CFLAGS) -I../../main -I../../main/utils -o $@ $^
$(B)/test_network: test_network.c $(C)/core/network.c | $(B)
	$(CC) $(CFLAGS) -Istub -I$(C)/src -o $@ $^
$(B)/test_trace: test_trace.c $(C)/core/zb_trace.c | $(B)
	$(CC) $(CFLAGS) -Ihost -o $@ $^
$(B)/test_attrs: test_attrs.c $(C)/src/zb_attrs.c $(C)/core/zclf.c $(CJ)/cJSON.c | $(B)
	$(CC) $(CFLAGS) -I$(C)/src -o $@ $^ -lm
$(B)/test_avail: test_avail.c $(C)/src/zb_avail.c $(CJ)/cJSON.c | $(B)
	$(CC) $(CFLAGS) -I$(C)/src -o $@ $^ -lm
# groups: core/groups.c + devdb + discovery builders against stubbed core calls (the test answers the ZCL requests)
GJ ?= $(firstword $(wildcard $(CJ)/cJSON.c $(HOME)/xzg_development/XZG_esp-idf/managed_components/espressif__cjson/cJSON/cJSON.c))
GSAN = -fsanitize=address,undefined
$(B)/cjson_g.o: $(GJ) | $(B)
	$(CC) $(CFLAGS) -w $(GSAN) -c -o $@ $<
$(B)/test_groups: test_groups.c $(C)/core/groups.c $(C)/core/devdb.c $(C)/core/zclf.c $(C)/library/zb_fmt.c $(C)/mqtt/disc_ha.c \
        $(C)/mqtt/disc_homed.c $(C)/mqtt/zb_mqtt.c $(C)/zcl/zcl.c $(wildcard $(C)/handlers/*.c) port_posix.c $(B)/cjson_g.o | $(B)
	$(CC) $(HCFLAGS) $(GSAN) -DZB_GROUP_REQ_TIMEOUT_MS=60 -DZB_GROUP_RESTORE_DELAY_MS=40 -DZB_GROUP_TICK_MS=20 -o $@ $^ -lm
$(B)/test_power: test_power.c | $(B)
	$(CC) $(CFLAGS) -o $@ $^
test: $(B)/test_codec $(B)/test_trace $(B)/test_attrs $(B)/test_power $(B)/test_avail $(B)/test_network $(B)/test_ezsp $(B)/test_groups
	$(B)/test_ezsp
	$(B)/test_network
	$(B)/test_codec
	$(B)/test_trace
	$(B)/test_attrs
	$(B)/test_power
	$(B)/test_avail
	$(B)/test_groups
.PHONY: all test

CORE = $(C)/adapter/mt.c $(C)/adapter/zstack.c $(C)/adapter/ash.c $(C)/adapter/ezsp.c $(C)/transport/zb_tcp.c $(C)/core/zclf.c $(C)/core/zdo.c $(C)/core/devdb.c $(C)/core/groups.c \
       $(C)/core/interview.c $(C)/core/network.c $(C)/core/zb_trace.c $(C)/src/zb_core.c $(C)/library/libclient.c $(C)/library/zb_fmt.c $(C)/library/zb_lru.c $(C)/src/zb_glue.c $(C)/src/zb_diag.c $(C)/src/zb_attrs.c $(C)/src/zb_avail.c \
       $(C)/zcl/zcl.c $(wildcard $(C)/handlers/*.c) $(C)/mqtt/zb_mqtt.c $(C)/mqtt/disc_ha.c $(C)/mqtt/disc_homed.c port_posix.c $(CJ)/cJSON.c
HCFLAGS = $(CFLAGS) -Ihost -I$(C)/src -I$(C)/zcl -I$(C)/handlers -I../../main -pthread
$(B)/harness: harness.c $(CORE) | $(B)
	$(CC) $(HCFLAGS) -o $@ $^ -lm
harness: $(B)/harness
.PHONY: harness

$(B)/test_libclient: test_libclient.c $(C)/library/libclient.c $(C)/library/zb_fmt.c $(C)/library/zb_lru.c port_posix.c $(CJ)/cJSON.c | $(B)
	$(CC) $(HCFLAGS) -o $@ $^ -lm
libclient: $(B)/test_libclient
.PHONY: libclient
