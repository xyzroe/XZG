// POSIX implementation of core/zb_port.h for host tests and the TCP harness
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "zb_port.h"

struct zb_sem { pthread_mutex_t m; pthread_cond_t c; int v; };
struct zb_mutex { pthread_mutex_t m; };
struct zb_queue { pthread_mutex_t m; pthread_cond_t c; size_t item, depth, head, n; uint8_t *buf; };

static char s_root[256] = "/tmp/zbhost";
void zb_port_set_root(const char *r) { snprintf(s_root, sizeof(s_root), "%s", r); mkdir(s_root, 0755); }
const char *zb_fs_root(void) { return s_root; }

uint32_t zb_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
uint32_t zb_unix(void) { return (uint32_t)time(NULL); }
void zb_sleep(uint32_t ms) { usleep(ms * 1000); }
uint32_t zb_rand(void) { return arc4random(); }

static void abstime(struct timespec *ts, uint32_t ms)
{
    struct timeval tv; gettimeofday(&tv, NULL);
    uint64_t ns = (uint64_t)tv.tv_usec * 1000 + (uint64_t)ms * 1000000;
    ts->tv_sec = tv.tv_sec + ns / 1000000000; ts->tv_nsec = ns % 1000000000;
}
zb_sem_t *zb_sem_new(void) { zb_sem_t *s = calloc(1, sizeof(*s)); pthread_mutex_init(&s->m, NULL); pthread_cond_init(&s->c, NULL); return s; }
bool zb_sem_take(zb_sem_t *s, uint32_t ms)
{
    struct timespec ts; abstime(&ts, ms);
    pthread_mutex_lock(&s->m);
    while (!s->v) if (pthread_cond_timedwait(&s->c, &s->m, &ts)) break;
    bool ok = s->v; s->v = 0;
    pthread_mutex_unlock(&s->m);
    return ok;
}
void zb_sem_give(zb_sem_t *s) { pthread_mutex_lock(&s->m); s->v = 1; pthread_cond_signal(&s->c); pthread_mutex_unlock(&s->m); }
void zb_sem_reset(zb_sem_t *s) { pthread_mutex_lock(&s->m); s->v = 0; pthread_mutex_unlock(&s->m); }
zb_mutex_t *zb_mutex_new(void)
{
    zb_mutex_t *m = calloc(1, sizeof(*m)); pthread_mutexattr_t a; pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&m->m, &a); return m;
}
void zb_mutex_lock(zb_mutex_t *m) { pthread_mutex_lock(&m->m); }
void zb_mutex_unlock(zb_mutex_t *m) { pthread_mutex_unlock(&m->m); }
zb_queue_t *zb_queue_new(size_t item, size_t depth)
{
    zb_queue_t *q = calloc(1, sizeof(*q)); q->item = item; q->depth = depth; q->buf = calloc(depth, item);
    pthread_mutex_init(&q->m, NULL); pthread_cond_init(&q->c, NULL); return q;
}
bool zb_queue_send(zb_queue_t *q, const void *item, uint32_t ms)
{
    (void)ms; pthread_mutex_lock(&q->m);
    bool ok = q->n < q->depth;
    if (ok) { memcpy(q->buf + ((q->head + q->n) % q->depth) * q->item, item, q->item); q->n++; pthread_cond_signal(&q->c); }
    pthread_mutex_unlock(&q->m); return ok;
}
bool zb_queue_recv(zb_queue_t *q, void *item, uint32_t ms)
{
    struct timespec ts; abstime(&ts, ms);
    pthread_mutex_lock(&q->m);
    while (!q->n) if (pthread_cond_timedwait(&q->c, &q->m, &ts)) break;
    bool ok = q->n > 0;
    if (ok) { memcpy(item, q->buf + q->head * q->item, q->item); q->head = (q->head + 1) % q->depth; q->n--; }
    pthread_mutex_unlock(&q->m); return ok;
}
struct targ { void (*fn)(void *); void *arg; };
static void *tramp(void *p) { struct targ t = *(struct targ *)p; free(p); t.fn(t.arg); return NULL; }
bool zb_task(const char *name, void (*fn)(void *), void *arg, uint32_t stack, int prio)
{
    (void)name; (void)stack; (void)prio;
    pthread_t th; struct targ *t = malloc(sizeof(*t)); t->fn = fn; t->arg = arg;
    if (pthread_create(&th, NULL, tramp, t)) return false;
    pthread_detach(th); return true;
}
void zb_task_exit(void) { pthread_exit(NULL); }
void *zb_malloc(size_t n) { return malloc(n); }
void *zb_calloc(size_t n, size_t s) { return calloc(n, s); }
void zb_free(void *p) { free(p); }
bool zb_kv_get(const char *key, void *buf, size_t len)
{
    char p[300]; snprintf(p, sizeof(p), "%s/%s.kv", s_root, key);
    FILE *f = fopen(p, "rb"); if (!f) return false;
    size_t r = fread(buf, 1, len, f); fclose(f); return r == len;
}
bool zb_kv_set(const char *key, const void *buf, size_t len)
{
    char p[300]; snprintf(p, sizeof(p), "%s/%s.kv", s_root, key);
    FILE *f = fopen(p, "wb"); if (!f) return false;
    size_t w = fwrite(buf, 1, len, f); fclose(f); return w == len;
}
int zb_log_level = 'I';
void zb_log(char lvl, const char *tag, const char *fmt, ...)
{
    if (lvl == 'D' && zb_log_level != 'D') return;
    struct timeval tv; gettimeofday(&tv, NULL);
    char b[400]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
    fprintf(stderr, "%c (%ld.%03d) %s: %s\n", lvl, (long)tv.tv_sec % 100000, (int)(tv.tv_usec / 1000), tag, b);
}
