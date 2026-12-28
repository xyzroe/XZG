# xzg_autos - automations v1 rule engine (pure C; host-testable, see host_test/). Contract: include/, SCHEMA.md.
# Body owned by A1 (add sources here); the include dir, requirements and the XZG_AUTOS_ZB define are contract (A0).
idf_component_register(
    SRCS src/autos_rule.c src/autos_eval.c src/autos_limits.c src/autos_time.c src/autos_sun.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS src
    PRIV_REQUIRES espressif__cjson
)
# Zigbee blocks only when the local coordinator is built (tools/build_variant.sh <variant>-minimal sets XZG_NO_COORDINATOR=1)
if(NOT "$ENV{XZG_NO_COORDINATOR}" STREQUAL "1")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE XZG_AUTOS_ZB=1)
else()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE XZG_AUTOS_ZB=0)
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror=implicit-function-declaration -Wno-format-truncation)
