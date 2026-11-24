#ifndef TIMESYNC_H
#define TIMESYNC_H

#include "config.h"

// SNTP + time zone + night mode scheduler.
void timesync_start(void);
void timesync_apply(void);               // after config change: servers, time zone, night mode
bool timesync_valid(void);               // wall clock was set by SNTP
void timesync_local_str(char *out, size_t n); // asctime-like "Tue Nov 24 12:05:04 2026" (UI clock)

size_t tz_count(void);
const char *tz_name(size_t i);
const char *tz_posix_for_zone(const char *name); // "Europe/Berlin" -> POSIX TZ; NULL if unknown

#endif // TIMESYNC_H
