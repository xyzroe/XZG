#pragma once
// Tiny OS abstraction so that driver + core logic also run on a host (host_test harness).
// ESP implementation: core/zb_port_esp.c; host: host_test/port_posix.c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct zb_sem zb_sem_t;     // binary semaphore
typedef struct zb_mutex zb_mutex_t;
typedef struct zb_queue zb_queue_t;

uint32_t zb_ms(void);               // monotonic ms
uint32_t zb_unix(void);             // wall clock seconds (0 if unknown)
void zb_sleep(uint32_t ms);
uint32_t zb_rand(void);
zb_sem_t *zb_sem_new(void);
bool zb_sem_take(zb_sem_t *s, uint32_t ms);
void zb_sem_give(zb_sem_t *s);
void zb_sem_reset(zb_sem_t *s);     // drop a stale give
zb_mutex_t *zb_mutex_new(void);
void zb_mutex_lock(zb_mutex_t *m);
void zb_mutex_unlock(zb_mutex_t *m);
zb_queue_t *zb_queue_new(size_t item, size_t depth);
bool zb_queue_send(zb_queue_t *q, const void *item, uint32_t ms);
bool zb_queue_recv(zb_queue_t *q, void *item, uint32_t ms);
bool zb_task(const char *name, void (*fn)(void *), void *arg, uint32_t stack, int prio);
void zb_task_exit(void);          // call at the end of a task function
void *zb_malloc(size_t n);          // PSRAM on ESP
void *zb_calloc(size_t n, size_t s);
void zb_free(void *p);
// Small persistent key/value blobs (NVS on ESP, files on host)
bool zb_kv_get(const char *key, void *buf, size_t len);
bool zb_kv_set(const char *key, const void *buf, size_t len);
const char *zb_fs_root(void);       // directory of the device DB / library cache (xzg_zigbee_config_t.fs_root)
void zb_port_set_root(const char *r);

void zb_log(char lvl, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define ZB_LOGE(t, ...) zb_log('E', t, __VA_ARGS__)
#define ZB_LOGW(t, ...) zb_log('W', t, __VA_ARGS__)
#define ZB_LOGI(t, ...) zb_log('I', t, __VA_ARGS__)
#define ZB_LOGD(t, ...) zb_log('D', t, __VA_ARGS__)
