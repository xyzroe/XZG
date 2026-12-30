// Web UI language on the device (docs/I18N.md): pure helpers, host test tools/test/i18n_dev_test.c
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define I18N_LANG_MAX 4         // "en", "uk" ... + NUL (systemCfg.lang)
#define I18N_FILE_MAX 400000    // bytes as downloaded, the largest language is ~130 kB (~95 kB stored)
#define I18N_DEPTH_MAX 16

// languages of the web UI (websrc/json/<code>.json); "en" is built into the FS
static const char *const i18n_langs[] = {"en", "uk", "zh", "es", "pt", "ru", "fr", "de", "ja", "tr", "it", "pl", "cz", "hu"};

static inline bool i18n_lang_ok(const char *l)
{
    if (!l) return false;
    for (size_t i = 0; i < sizeof(i18n_langs) / sizeof(i18n_langs[0]); i++)
        if (!strcmp(l, i18n_langs[i])) return true;
    return false;
}

// retry delay after n failed downloads: 30 s, 1, 2, 4 ... min, at most 1 h
static inline uint32_t i18n_backoff_s(unsigned n)
{
    uint32_t s = 30;
    while (n-- > 1 && s < 3600) s *= 2;
    return s > 3600 ? 3600 : s;
}

// Streaming JSON syntax check (fed in chunks, no tree in RAM): one top-level object, strings with valid escapes,
// no control characters in strings, balanced brackets up to I18N_DEPTH_MAX, literals and numbers in value places only.
// The browser cleans the texts (functions.js i18nSanitize); this only keeps a cut or garbage file out of the FS.
typedef struct
{
    uint8_t st;          // 0 value expected, 1 after value, 2 in string, 3 escape, 4..7 \u hex digits, 8 bare token, 9 done, 10 error
    uint8_t depth;
    bool key;            // the string being read is an object key
    uint8_t want;        // bit0: key or '}' (after '{'), bit1: ':', bit2: key only (after ',')
    char stack[I18N_DEPTH_MAX];
} i18n_jv_t;

static inline void i18n_jv_init(i18n_jv_t *v) { memset(v, 0, sizeof(*v)); }

static inline bool i18n_jv_close_value(i18n_jv_t *v)
{
    v->st = v->depth ? 1 : 9;
    return true;
}

static inline bool i18n_jv_feed(i18n_jv_t *v, const char *p, size_t n)
{
    for (size_t i = 0; i < n && v->st != 10; i++)
    {
        unsigned char c = (unsigned char)p[i];
        switch (v->st)
        {
        case 2:
            if (c == '"') { if (v->key) { v->key = false; v->want = 2; v->st = 1; } else i18n_jv_close_value(v); }
            else if (c == '\\') v->st = 3;
            else if (c < 0x20) v->st = 10;
            break;
        case 3:
            if (c == 'u') v->st = 4;
            else v->st = strchr("\"\\/bfnrt", c) && c ? 2 : 10;
            break;
        case 4: case 5: case 6: case 7:
            if (!((c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f'))) v->st = 10;
            else v->st = v->st == 7 ? 2 : v->st + 1;
            break;
        case 8: // inside true/false/null/number
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'E') break;
            i18n_jv_close_value(v);
            /* fall through */
        default:
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
            if (v->st == 9) { v->st = 10; break; } // data after the top-level object
            if (v->want & 2) { v->st = c == ':' ? 0 : 10; v->want = 0; break; }
            if (v->want & 5) // key, or '}' right after '{'
            {
                if (c == '"') { v->key = true; v->st = 2; v->want = 0; }
                else if (c == '}' && (v->want & 1) && v->stack[v->depth - 1] == '{') { v->depth--; v->want = 0; i18n_jv_close_value(v); }
                else v->st = 10;
                break;
            }
            if (v->st == 1)
            {
                char top = v->stack[v->depth - 1];
                if (c == ',') { v->st = 0; v->want = top == '{' ? 4 : 0; }
                else if ((c == '}' && top == '{') || (c == ']' && top == '[')) { v->depth--; i18n_jv_close_value(v); }
                else v->st = 10;
                break;
            }
            // st 0: a value
            if ((c == '{' || c == '[') && (v->depth || c == '{'))
            {
                if (v->depth >= I18N_DEPTH_MAX) { v->st = 10; break; }
                v->stack[v->depth++] = (char)c;
                v->want = c == '{' ? 1 : 0;
                v->st = 0;
            }
            else if (!v->depth) v->st = 10; // the top level is an object
            else if (c == '"') { v->key = false; v->st = 2; }
            else if (c == ']' && v->stack[v->depth - 1] == '[') { v->depth--; i18n_jv_close_value(v); } // empty array (also "[1,]": tolerated)
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') v->st = 8;
            else v->st = 10;
        }
    }
    return v->st != 10;
}

static inline bool i18n_jv_done(const i18n_jv_t *v) { return v->st == 9; }

// Whitespace outside strings is dropped before the file is written: the sources are pretty-printed (uk.json 130 kB,
// 95 kB without it) and the old and the new language file are on the FS at once while the new one is written.
// Safe because the raw stream is checked by i18n_jv_feed (between two tokens of valid JSON whitespace means nothing).
// out may be in; returns the bytes put out. Same rule: tools/test/i18n_fs_fit_test.py
typedef struct
{
    uint8_t st; // 0 outside strings, 1 in a string, 2 after a backslash in a string
} i18n_min_t;

static inline size_t i18n_min_feed(i18n_min_t *m, const char *in, size_t n, char *out)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++)
    {
        char c = in[i];
        if (m->st == 0)
        {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            if (c == '"') m->st = 1;
        }
        else if (m->st == 1)
        {
            if (c == '\\') m->st = 2;
            else if (c == '"') m->st = 0;
        }
        else
            m->st = 1;
        out[k++] = c;
    }
    return k;
}
