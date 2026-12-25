// Joins an MQTT message that esp-mqtt delivers in pieces (longer than its 1 KB receive buffer). One message at a time;
// the buffer exists only while a message arrives. No IDF calls: host test tools/test/mqtt_join_test.c
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define MQTT_JOIN_MAX 8192

typedef struct
{
    char topic[128];
    char *buf; // NUL-terminated when done
    int total, got;
    bool active, retained;
} mqtt_join_t;

typedef enum
{
    MQTT_JOIN_NONE,     // not a piece of the current message
    MQTT_JOIN_MORE,     // taken, more to come
    MQTT_JOIN_DONE,     // topic / buf / total are complete: use them, then mqtt_join_reset()
    MQTT_JOIN_TOO_LONG, // first piece of a message that is too long (or no memory): the rest is swallowed
} mqtt_join_res_t;

static inline void mqtt_join_reset(mqtt_join_t *j)
{
    free(j->buf);
    j->buf = NULL;
    j->active = false;
}

// First piece (offset 0) of a message that the caller wants
static inline mqtt_join_res_t mqtt_join_begin(mqtt_join_t *j, const char *topic, int tlen, const char *data, int dlen, int total, bool retained)
{
    mqtt_join_reset(j);
    if (tlen <= 0 || tlen >= (int)sizeof(j->topic) || dlen < 0 || dlen > total)
        return MQTT_JOIN_NONE;
    memcpy(j->topic, topic, tlen);
    j->topic[tlen] = 0;
    j->total = total;
    j->got = dlen;
    j->retained = retained;
    j->active = dlen < total;
    if (total > MQTT_JOIN_MAX || !(j->buf = malloc(total + 1)))
        return MQTT_JOIN_TOO_LONG;
    if (dlen)
        memcpy(j->buf, data, dlen);
    j->buf[total] = 0;
    return j->active ? MQTT_JOIN_MORE : MQTT_JOIN_DONE;
}

// Every later piece (offset > 0, no topic)
static inline mqtt_join_res_t mqtt_join_add(mqtt_join_t *j, const char *data, int dlen, int offset, int total)
{
    if (!j->active)
        return MQTT_JOIN_NONE;
    if (offset != j->got || total != j->total || dlen <= 0 || dlen > total - offset)
    {
        mqtt_join_reset(j); // a piece is missing: the message is lost
        return MQTT_JOIN_NONE;
    }
    if (j->buf)
        memcpy(j->buf + offset, data, dlen);
    j->got += dlen;
    j->active = j->got < total;
    return j->active || !j->buf ? MQTT_JOIN_MORE : MQTT_JOIN_DONE;
}
