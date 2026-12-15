# Patched mDNS responder

`mdns.c` and the two headers are taken from ESP-IDF v4.4.7 (`components/mdns`,
Apache-2.0, Copyright Espressif Systems).

Only change: `_mdns_remove_scheduled_answer()` checks for an empty answer list.
Without the check the ESP32 restarts with a NULL pointer access
(`EXCVADDR 0x00000004`).

The object built from this file is linked instead of the one in the precompiled
`libmdns.a`. Remove this folder when the project moves to an SDK that contains
the fix.
