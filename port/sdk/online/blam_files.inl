// Public Halo 3 file shares. Never reuse the Live server connection, headers or credentials.
#include "blam_files.h"

static u64 blam_decimal(const char *value)
{
    if (!value || *value++ != '"') return 0;
    u64 result = 0;
    while (*value >= '0' && *value <= '9') {
        unsigned digit = *value++ - '0';
        if (result > (~(u64)0 - digit) / 10) return 0;
        result = result * 10 + digit;
    }
    return *value == '"' ? result : 0;
}

static int blam_parse(const char *json, blam_page *out, int related)
{
    const char *result = json_find_key(json, "result");
    if (!related && !result) return 0;
    const char *data = related ? json : json_find_key(result, "data");
    const char *list = data ? json_find_key(data, "data") : 0;
    const char *pages = data ? json_find_key(data, "totalPages") : 0;
    const char *total = data ? json_find_key(data, "total") : 0;
    if (!list || *list != '[') return 0;
    if (!related && (!pages || !total ||
        !json_read_uint(pages, &out->pages) || !json_read_uint(total, &out->total)))
        return 0;

    const char *p = skip_ws(list + 1);
    while (*p == '{' && out->count < BLAM_PAGE_SIZE) {
        blam_file *file = &out->files[out->count];
        const char *id = json_find_key(p, "id");
        const char *header = json_find_key(p, "header");
        if (!id || !header || !json_string_fits(id, sizeof(file->id)) ||
            !json_read_string(id, file->id, sizeof(file->id)) || str_len(file->id) != 36)
            return 0;
        // Only a UUID may be appended to the fixed browser URL.
        for (unsigned i = 0; i < 36; ++i) {
            char c = file->id[i];
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (c != '-') return 0;
            } else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
                return 0;
        }
        const char *name = json_find_key(header, "filename");
        if (!name || !json_read_string(name, file->name, sizeof(file->name)))
            return 0;
        const char *value = json_find_key(header, "author");
        if (value) json_read_string(value, file->author, sizeof(file->author));
        value = json_find_key(header, "description");
        if (value) json_read_string(value, file->description, sizeof(file->description));
        value = json_find_key(header, "date");
        if (value) json_read_string(value, file->date, sizeof(file->date));
        file->date[10] = 0;
        value = json_find_key(header, "size");
        if (value) json_read_uint(value, &file->size);
        value = json_find_key(header, "filetype");
        if (value) json_read_uint(value, &file->type);
        file->map = (unsigned)-1;
        value = json_find_key(header, "mapId");
        if (value) json_read_uint(value, &file->map);
        value = json_find_key(header, "gameEngineType");
        if (value) json_read_uint(value, &file->engine);
        value = json_find_key(header, "lengthSeconds");
        if (value) json_read_uint(value, &file->seconds);
        file->share = blam_decimal(json_find_key(p, "shareId"));
        file->unique = blam_decimal(json_find_key(header, "uniqueId"));
        value = json_find_key(p, "slotNumber");
        if (value) json_read_uint(value, &file->slot);
        ++out->count;
        p = skip_ws(json_skip_value(p));
        if (*p == ']') break;
        if (*p != ',') return 0;
        p = skip_ws(p + 1);
    }
    return *p == ']' || (related && out->count == BLAM_PAGE_SIZE);
}

static int blam_query(unsigned category, unsigned page, const char *search, const char *related, blam_page *out)
{
    static const char *const types[] = { "", "maps", "gametypes", "films", "screenshots" };
    static char raw[65536], json[65536];
    const char *host = related ? "halo3.blam.network" : "blam.network";
    u32 ip;
    live_connection conn = { LIVE_HOST_NO_SOCKET, 0 };
    if (category >= sizeof(types) / sizeof(types[0]) || !page ||
        live_host_resolve(host, &ip) != 0 || live_host_tcp_open(1, &conn.fd) != LIVE_HOST_OK)
        return 0;
    int status = live_host_tcp_connect(conn.fd, ip, 443);
    if (status == LIVE_HOST_IN_PROGRESS)
        status = live_host_tcp_wait_connect(conn.fd, LIVE_HTTP_TIMEOUT_MS);
    if (status != LIVE_HOST_OK || live_host_tls_connect(conn.fd, host, 0, LIVE_HTTP_TIMEOUT_MS, &conn.tls)) {
        connection_close(conn);
        return 0;
    }
    char head[768];
    sbuf b;
    sb_init(&b, head, sizeof(head));
    if (related) {
        sb_str(&b, "GET /halo3/fileshare/files/");
        sb_str(&b, related);
        sb_str(&b, "/related-files");
    } else {
        sb_str(&b, "GET /api/trpc/sunrise2.fileshareFiles?input=%7B%22page%22%3A");
        sb_u64(&b, page);
        sb_str(&b, "%2C%22pageSize%22%3A");
        sb_u64(&b, BLAM_PAGE_SIZE);
        if (category) {
            sb_str(&b, "%2C%22fileType%22%3A%22");
            sb_str(&b, types[category]);
            sb_str(&b, "%22");
        }
        if (*search) {
            sb_str(&b, "%2C%22search%22%3A%22");
            for (const u8 *p = (const u8 *)search; *p; ++p) {
                if (*p == '"' || *p == '\\') sb_str(&b, "%5C");
                sb_char(&b, '%');
                sb_hex_bytes(&b, p, 1);
            }
            sb_str(&b, "%22");
        }
        sb_str(&b, "%7D");
    }
    sb_str(&b, " HTTP/1.1\r\nHost: ");
    sb_str(&b, host);
    sb_str(&b, "\r\nAccept: application/json\r\nConnection: close\r\n\r\n");
    live_http_response response = {0};
    int sent;
    http_exchange(conn, "GET", head, b.len, 0, 0, raw, sizeof(raw), &response, &sent);
    connection_close(conn);
    if (response.status != 200) return 0;
    response_body(raw, &response, json, sizeof(json));
    __builtin_memset(out, 0, sizeof(*out));
    return blam_parse(json, out, related != 0);
}

int blam_fetch(unsigned category, unsigned page, const char *search, blam_page *out)
{
    return blam_query(category, page, search, 0, out);
}

#include "../kernel/forge_blf.h"
int PORT_MS_ABI port_blam_inflate(const u8 *src, unsigned length, u8 *dest, unsigned expected);

static u32 blam_be(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static int blam_tag(const u8 *p, const char *tag)
{
    return !__builtin_memcmp(p, tag, 4);
}

// The Xbox endpoint is HTTP/1.0. Treat all bytes as untrusted, including
// lengths, and bind the payload to the unique ID and file type listed via HTTPS.
static int blam_unpack(const blam_file *f, const u8 *raw, u32 length, blam_payload *out)
{
    if (length < 329 || !blam_tag(raw, "_blf") || blam_be(raw + 4) != 48 ||
        blam_be(raw + 8) != 0x10002 || raw[12] != 0xff || raw[13] != 0xfe ||
        !blam_tag(raw + 48, "chdr") || blam_be(raw + 52) != 264 || blam_be(raw + 56) != 0x90002 ||
        (((u64)blam_be(raw + 64) << 32) | blam_be(raw + 68)) != f->unique ||
        blam_be(raw + 248) != f->type || raw[252] > 1 ||
        blam_be(raw + 264) || blam_be(raw + 268) != f->size || raw[102] || raw[103] || raw[231] || raw[247])
        return 0;
    u8 *dest = out->data;
    __builtin_memcpy(dest, raw, 312);
    u32 pos = 312, used = 312;
    while (length - pos >= 12 && !blam_tag(raw + pos, "_eof")) {
        const u8 *chunk = raw + pos;
        u32 n = blam_be(chunk + 4);
        if (n < 12 || n > length - pos) return 0;
        int compressed = blam_tag(chunk, "_cmp");
        if (compressed && (n <= 17 || blam_be(chunk + 8) != 0x10001 || chunk[12])) return 0;
        u32 size = compressed ? blam_be(chunk + 13) : n;
        if (size < 12 || size > out->capacity - used - 24) return 0;
        if (compressed) {
            if (!port_blam_inflate(chunk + 17, n - 17, dest + used, size)) return 0;
        } else {
            __builtin_memcpy(dest + used, chunk, size);
        }
        if (blam_be(dest + used + 4) != size) return 0;
        used += size;
        pos += n;
    }
    if (used == 312 || length - pos < 17 || !blam_tag(raw + pos, "_eof") || blam_be(raw + pos + 4) != 17 ||
        blam_be(raw + pos + 8) != 0x10001 || raw[pos + 16] || blam_be(raw + pos + 12) != pos)
        return 0;
    __builtin_memcpy(dest + used, raw + pos, 17);
    for (unsigned i = 0; i < 4; ++i) dest[used + 12 + i] = (u8)(used >> (24 - 8 * i));
    out->size = used + 17;
    const u8 *body = dest + 312;
    if (f->type == 10) {
        if (used != PORT_FORGE_FOOTER || !port_forge_blf_decode(dest, out->size)) return 0;
        out->size = PORT_FORGE_NATIVE_SIZE;
        __builtin_memset(dest + used + 17, 0, out->size - used - 17);
    } else if (f->type <= 9) {
        if (used != 936 || !blam_tag(body, "mpvr") || blam_be(body + 4) != 624 ||
            blam_be(body + 8) != 0x30001 || blam_be(body + 12) != blam_be(dest + 292)) return 0;
        port_blam_native_header(dest, used, 0);
        out->size = 956;
        __builtin_memset(dest + used + 17, 0, out->size - used - 17);
    } else if (f->type == 13) {
        if (used < 700 || !blam_tag(body, "scnc") || blam_be(body + 4) != 368 ||
            blam_be(body + 8) != 0x20001 || !blam_tag(dest + 680, "scnd") ||
            blam_be(dest + 684) != used - 680 || blam_be(dest + 688) != 0x10001 ||
            blam_be(dest + 692) != used - 696 || blam_be(body + 12) != used - 696 ||
            dest[696] != 0xff || dest[697] != 0xd8 || dest[used-2] != 0xff || dest[used-1] != 0xd9)
            return 0;
        port_blam_native_header(dest, used, 1);
    } else {
        // Keep the original intact until a compatible replay stream has been found.
        if (used < 65548 || !blam_tag(body, "athr") || blam_be(body + 4) != 80 ||
            !blam_tag(dest + 392, "flmh") || blam_be(dest + 396) != 65132 ||
            !blam_tag(dest + 65524, "flmd") || blam_be(dest + 65528) != used - 65524) return 0;
    }
    return 1;
}

void blam_release(blam_payload *payload)
{
    if (payload->data) lan_host_pages_free(payload->data, payload->capacity);
    payload->data = 0;
}

int blam_download(const blam_file *file, blam_payload *out)
{
    *out = (blam_payload){0};
    if (!file->share || !file->unique || !file->size || !file->type || file->type > 13 ||
        file->size > blam_size_limit(file)) return 0;
    const char *host = "xbl.lsp.blam.network";
    char head[512];
    sbuf b;
    sb_init(&b, head, sizeof(head));
    sb_str(&b, "GET /gameapi/FilesStartDownload.ashx?userId=0000000000000000&shareId=");
    sb_hex64(&b, file->share);
    sb_str(&b, "&slot=");
    sb_u64(&b, file->slot);
    sb_str(&b, "&startPosition=0&serverId=");
    for (const char *p = file->id; *p; ++p)
        if (*p != '-') sb_char(&b, *p);
    sb_str(&b, " HTTP/1.0\r\nHost: xbl.lsp.blam.network:1000\r\nConnection: close\r\n\r\n");
    u32 ip;
    live_connection conn = { LIVE_HOST_NO_SOCKET, 0 };
    if (live_host_resolve(host, &ip) || live_host_tcp_open(1, &conn.fd) != LIVE_HOST_OK) return 0;
    int status = live_host_tcp_connect(conn.fd, ip, 1000);
    if (status == LIVE_HOST_IN_PROGRESS)
        status = live_host_tcp_wait_connect(conn.fd, LIVE_HTTP_TIMEOUT_MS);
    u32 limit = file->size + 65536;
    char *raw = 0;
    live_http_response response = {0};
    if (status == LIVE_HOST_OK && live_host_tcp_set_nonblocking(conn.fd, 0) == LIVE_HOST_OK) {
        raw = lan_host_pages_alloc(limit);
        int sent;
        if (raw) http_exchange(conn, "GET", head, b.len, 0, 0, raw, limit, &response, &sent);
    }
    connection_close(conn);
    int ok = 0;
    if (response.status == 200 && !response.chunked && response.received < limit - 1 &&
        response.received >= response.header) {
        out->capacity = file->size + 4096;
        out->data = lan_host_pages_alloc(out->capacity);
        if (out->data)
            ok = blam_unpack(file, (const u8 *)raw + response.header, response.received - response.header, out);
    }
    if (raw) lan_host_pages_free(raw, limit);
    if (!ok) blam_release(out);
    return ok;
}

#include "blam_films.inl"
