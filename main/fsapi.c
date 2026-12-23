#include "access.h"
#include "fsapi.h"
#include "esp_heap_caps.h"
#include "ota.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_system.h"

#define TAG "fsapi"
#define FS_ROOT "/fs_data"
#define FS_PART "littlefs"
#define PERSIST_ROOT "/persist" // XZG_PERSIST_BASE: readable here, never changed from the web (Zigbee data)
static bool under(const char *p, const char *root)
{
    size_t n = strlen(root);
    return !strncmp(p, root, n) && (p[n] == 0 || p[n] == '/');
}
#define FS_RESERVE (16 * 1024) // free space an upload must leave
#define PATH_MAX_LEN 200
#define IO_CHUNK 1024

#define HTTPD_409_CONFLICT ((httpd_err_code_t)-409) // not in the IDF enum: sent as a plain 409 below

static esp_err_t err_send(httpd_req_t *req, httpd_err_code_t code, const char *msg)
{
    if (code == HTTPD_409_CONFLICT)
    {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, msg);
    }
    return httpd_resp_send_err(req, code, msg);
}

// Reads ?path= (url-decoded) and checks it: absolute, below FS_ROOT, no ".." segment, no double slash.
static bool get_path(httpd_req_t *req, char *out)
{
    char q[PATH_MAX_LEN * 3 + 16];
    char raw[PATH_MAX_LEN * 3];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "path", raw, sizeof(raw)) != ESP_OK)
        return false;
    size_t n = 0;
    for (const char *p = raw; *p; p++)
    {
        char c = *p;
        if (c == '%' && p[1] && p[2])
        {
            char h[3] = {p[1], p[2], 0};
            char *e;
            long v = strtol(h, &e, 16);
            if (*e)
                return false;
            c = (char)v;
            p += 2;
        }
        else if (c == '+')
            c = ' ';
        if (c == 0 || n >= PATH_MAX_LEN)
            return false;
        out[n++] = c;
    }
    while (n > 1 && out[n - 1] == '/')
        n--;
    out[n] = 0;
    if (!under(out, FS_ROOT) && !under(out, PERSIST_ROOT))
        return false;
    if (strstr(out, "//") || strstr(out, "/../") || strstr(out, "/./"))
        return false;
    if (n >= 3 && (!strcmp(out + n - 3, "/..") || (n >= 2 && !strcmp(out + n - 2, "/."))))
        return false;
    return true;
}

static const char *mime_of(const char *p)
{
    const char *e = strrchr(p, '.');
    if (!e)
        return "application/octet-stream";
    static const struct { const char *x, *m; } t[] = {
        {".html", "text/html"}, {".css", "text/css"}, {".js", "text/javascript"}, {".json", "application/json"},
        {".txt", "text/plain"}, {".log", "text/plain"}, {".csv", "text/csv"}, {".svg", "image/svg+xml"},
        {".png", "image/png"}, {".ico", "image/x-icon"}, {".jpg", "image/jpeg"}, {".gz", "application/gzip"},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (!strcasecmp(e, t[i].x))
            return t[i].m;
    return "application/octet-stream";
}

static void json_str(char *out, size_t sz, const char *s) // escapes into out
{
    size_t n = 0;
    for (; *s && n + 7 < sz; s++)
    {
        unsigned char c = *s;
        if (c == '"' || c == '\\')
        {
            out[n++] = '\\';
            out[n++] = c;
        }
        else if (c < 0x20)
            n += snprintf(out + n, sz - n, "\\u%04x", c);
        else
            out[n++] = c;
    }
    out[n] = 0;
}

static esp_err_t list_get(httpd_req_t *req)
{
    char path[PATH_MAX_LEN + 1];
    if (!get_path(req, path))
        return err_send(req, HTTPD_400_BAD_REQUEST, "bad path");
    DIR *d = opendir(path);
    if (!d)
        return err_send(req, HTTPD_404_NOT_FOUND, "no such directory");
    size_t total = 0, used = 0;
    esp_littlefs_info(under(path, PERSIST_ROOT) ? "persist" : FS_PART, &total, &used);
    httpd_resp_set_type(req, "application/json");
    char buf[PATH_MAX_LEN * 2 + 128];
    char esc[PATH_MAX_LEN * 2];
    json_str(esc, sizeof(esc), path);
    snprintf(buf, sizeof(buf), "{\"path\":\"%s\",\"total\":%u,\"used\":%u,\"heap\":%u,\"items\":[", esc,
             (unsigned)total, (unsigned)used, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    esp_err_t r = httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    // two passes (dirs first) instead of buffering the listing
    bool first = true;
    for (int pass = 0; pass < 2 && r == ESP_OK; pass++)
    {
        rewinddir(d);
        struct dirent *e;
        while (r == ESP_OK && (e = readdir(d)) != NULL)
        {
            bool isdir = e->d_type == DT_DIR;
            if (isdir != (pass == 0))
                continue;
            size_t sz = 0;
            if (!isdir)
            {
                char full[PATH_MAX_LEN + 270];
                struct stat st;
                snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
                if (stat(full, &st) == 0)
                    sz = st.st_size;
            }
            json_str(esc, sizeof(esc), e->d_name);
            snprintf(buf, sizeof(buf), "%s{\"n\":\"%s\",\"d\":%d,\"s\":%u}", first ? "" : ",", esc, isdir, (unsigned)sz);
            first = false;
            r = httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
        }
    }
    closedir(d);
    if (r != ESP_OK)
    {
        httpd_resp_send_chunk(req, NULL, 0);
        return r;
    }
    httpd_resp_send_chunk(req, "]}", 2);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t file_get(httpd_req_t *req)
{
    char path[PATH_MAX_LEN + 1];
    if (!get_path(req, path))
        return err_send(req, HTTPD_400_BAD_REQUEST, "bad path");
    struct stat st;
    if (stat(path, &st) != 0 || S_ISDIR(st.st_mode))
        return err_send(req, HTTPD_404_NOT_FOUND, "no such file");
    FILE *f = fopen(path, "r");
    char *buf = f ? malloc(IO_CHUNK) : NULL;
    if (!buf)
    {
        if (f)
            fclose(f);
        return err_send(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
    }
    bool dl = false;
    char q[PATH_MAX_LEN * 3 + 16], v[4];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "dl", v, sizeof(v)) == ESP_OK)
        dl = v[0] == '1';
    const char *name = strrchr(path, '/') + 1;
    httpd_resp_set_type(req, mime_of(path));
    if (dl)
    {
        char h[PATH_MAX_LEN + 40];
        snprintf(h, sizeof(h), "attachment; filename=\"%s\"", name);
        httpd_resp_set_hdr(req, "Content-Disposition", h);
    }
    esp_err_t r = ESP_OK;
    size_t n;
    while (r == ESP_OK && (n = fread(buf, 1, IO_CHUNK, f)) > 0)
        r = httpd_resp_send_chunk(req, buf, n);
    fclose(f);
    free(buf);
    if (r != ESP_OK)
    {
        httpd_resp_send_chunk(req, NULL, 0);
        return r;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t put_post(httpd_req_t *req)
{
    char path[PATH_MAX_LEN + 1];
    if (!get_path(req, path) || !strcmp(path, FS_ROOT))
        return err_send(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (under(path, PERSIST_ROOT))
        return err_send(req, HTTPD_403_FORBIDDEN, "persist is read-only");
    if (ota_busy())
        return err_send(req, HTTPD_409_CONFLICT, "update running");
    size_t len = req->content_len;
    size_t total = 0, used = 0;
    esp_littlefs_info(FS_PART, &total, &used);
    // the old copy stays until the new one is complete, and LittleFS needs free blocks for its metadata: without them
    // even a delete can fail
    if (len == 0 || used + len + FS_RESERVE > total)
    {
        httpd_resp_set_hdr(req, "Connection", "close"); // the unread body must not be parsed as the next request
        return err_send(req, len ? HTTPD_413_CONTENT_TOO_LARGE : HTTPD_411_LENGTH_REQUIRED, len ? "not enough space" : "empty body");
    }
    char tmp[PATH_MAX_LEN + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    char *buf = f ? malloc(IO_CHUNK) : NULL;
    if (!buf)
    {
        if (f)
            fclose(f);
        return err_send(req, HTTPD_500_INTERNAL_SERVER_ERROR, "cannot create file");
    }
    size_t left = len;
    bool ok = true;
    while (left > 0 && ok)
    {
        int n = httpd_req_recv(req, buf, left < IO_CHUNK ? left : IO_CHUNK);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (n <= 0 || fwrite(buf, 1, n, f) != (size_t)n)
            ok = false;
        else
            left -= n;
    }
    free(buf);
    if (fclose(f) != 0)
        ok = false;
    if (ok)
    {
        unlink(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok)
    {
        unlink(tmp);
        ESP_LOGW(TAG, "upload to %s failed", path);
        return err_send(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed (disk full?)");
    }
    return httpd_resp_sendstr(req, "ok");
}

static esp_err_t del_post(httpd_req_t *req)
{
    char path[PATH_MAX_LEN + 1];
    if (!get_path(req, path) || !strcmp(path, FS_ROOT))
        return err_send(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (under(path, PERSIST_ROOT))
        return err_send(req, HTTPD_403_FORBIDDEN, "persist is read-only");
    if (ota_busy())
        return err_send(req, HTTPD_409_CONFLICT, "update running");
    struct stat st;
    if (stat(path, &st) != 0)
        return err_send(req, HTTPD_404_NOT_FOUND, "no such file");
    int r = S_ISDIR(st.st_mode) ? rmdir(path) : unlink(path);
    if (r != 0)
        return err_send(req, HTTPD_409_CONFLICT, errno == ENOTEMPTY ? "directory not empty" : "delete failed");
    return httpd_resp_sendstr(req, "ok");
}

static esp_err_t mkdir_post(httpd_req_t *req)
{
    char path[PATH_MAX_LEN + 1];
    if (!get_path(req, path) || !strcmp(path, FS_ROOT))
        return err_send(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (under(path, PERSIST_ROOT))
        return err_send(req, HTTPD_403_FORBIDDEN, "persist is read-only");
    if (ota_busy())
        return err_send(req, HTTPD_409_CONFLICT, "update running");
    if (mkdir(path, 0777) != 0)
        return err_send(req, HTTPD_409_CONFLICT, errno == EEXIST ? "already exists" : "mkdir failed");
    return httpd_resp_sendstr(req, "ok");
}

esp_err_t fsapi_register(httpd_handle_t server)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/fs/list", .method = HTTP_GET, .handler = list_get},
        {.uri = "/fs/get", .method = HTTP_GET, .handler = file_get},
        {.uri = "/fs/put", .method = HTTP_POST, .handler = put_post},
        {.uri = "/fs/del", .method = HTTP_POST, .handler = del_post},
        {.uri = "/fs/mkdir", .method = HTTP_POST, .handler = mkdir_post},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    {
        esp_err_t err = access_register(server, &uris[i]);
        if (err != ESP_OK)
            return err;
    }
    return ESP_OK;
}
