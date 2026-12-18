/* Links: href / src made absolute against the page URL, written as .NET's System.Uri writes them.
 *
 * Resolution follows RFC 3986 the way the Go port does it (net/url: Parse + ResolveReference), byte for byte: URLs are
 * handled as byte strings, so percent-escapes of non-ASCII text work as in Go. */
#include "internal.h"

#include <stdio.h>

struct fhp_url {
    fhp_str scheme;
    fhp_str opaque;
    int has_user;
    fhp_str user; /* the userinfo as written back (escaped) */
    fhp_str host;
    fhp_str path;     /* decoded */
    fhp_str raw_path; /* the path as written, when it differs from the default escaping of path */
    int force_query;
    fhp_str raw_query;
    fhp_str fragment; /* decoded */
    fhp_str raw_fragment;
    int has_fragment; /* a '#', even with nothing after it (System.Uri keeps "page#", net/url drops the '#') */
};

enum mode { M_PATH, M_HOST, M_USER_PASSWORD, M_FRAGMENT };

FHP_INLINE int is_alnum(unsigned char c) { return fhp_is_alpha_ascii(c) || fhp_is_digit(c); }

static int should_escape(unsigned char c, enum mode mode) {
    if (is_alnum(c)) return 0;
    if (mode == M_HOST) {
        switch (c) {
        case '!': case '$': case '&': case '\'': case '(': case ')': case '*': case '+': case ',': case ';':
        case '=': case ':': case '[': case ']': case '<': case '>': case '"':
            return 0;
        default:
            break;
        }
    }
    switch (c) {
    case '-': case '_': case '.': case '~':
        return 0;
    case '$': case '&': case '+': case ',': case '/': case ':': case ';': case '=': case '?': case '@':
        switch (mode) {
        case M_PATH:
            return c == '?';
        case M_USER_PASSWORD:
            return c == '@' || c == '/' || c == '?' || c == ':';
        case M_FRAGMENT:
            return 0;
        default:
            break;
        }
        break;
    default:
        break;
    }
    return !(mode == M_FRAGMENT && (c == '!' || c == '(' || c == ')' || c == '*' || c == '#' || c == '\\'));
}

static unsigned char unhex(unsigned char c) {
    if (c >= '0' && c <= '9') return (unsigned char)(c - '0');
    if (c >= 'a' && c <= 'f') return (unsigned char)(c - 'a' + 10);
    return (unsigned char)(c - 'A' + 10);
}

/* 0, or -1 on an invalid escape. */
static int unescape(fhp_arena *a, fhp_str s, enum mode mode, fhp_str *out) {
    size_t n = 0, i = 0;
    fhp_buf b;
    while (i < s.len) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c == '%') {
            n++;
            if (i + 2 >= s.len || !fhp_is_hex((unsigned char)s.ptr[i + 1]) || !fhp_is_hex((unsigned char)s.ptr[i + 2]))
                return -1;
            /* in the host, %-encoding is only for non-ASCII bytes (and %25) */
            if (mode == M_HOST && unhex((unsigned char)s.ptr[i + 1]) < 8 && memcmp(s.ptr + i, "%25", 3) != 0) return -1;
            i += 3;
        } else {
            if (mode == M_HOST && c < 0x80 && should_escape(c, mode)) return -1;
            i++;
        }
    }
    if (n == 0) {
        *out = s;
        return 0;
    }
    fhp_buf_init(&b, a, s.len);
    for (i = 0; i < s.len;) {
        if (s.ptr[i] == '%') {
            fhp_buf_addc(&b, (char)(unhex((unsigned char)s.ptr[i + 1]) << 4 | unhex((unsigned char)s.ptr[i + 2])));
            i += 3;
        } else {
            fhp_buf_addc(&b, s.ptr[i]);
            i++;
        }
    }
    *out = fhp_buf_str(&b);
    return 0;
}

static const char upper_hex[] = "0123456789ABCDEF";

static fhp_str escape(fhp_arena *a, fhp_str s, enum mode mode) {
    fhp_buf b;
    size_t i;
    fhp_buf_init(&b, a, s.len + 8);
    for (i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (should_escape(c, mode)) {
            char e[3];
            e[0] = '%';
            e[1] = upper_hex[c >> 4];
            e[2] = upper_hex[c & 15];
            fhp_buf_add(&b, e, 3);
        } else {
            fhp_buf_addc(&b, (char)c);
        }
    }
    return fhp_buf_str(&b);
}

static int valid_encoded(fhp_str s, enum mode mode) {
    size_t i;
    /* System.Uri writes a path as it was written where net/url escapes it anew: a space, a quote, a control character
       or non-ASCII text in it do not make "(", "%2F" and the like of the source change ("/a b/c(d)" stays as it is,
       a raw line break stays raw) */
    if (mode == M_PATH) return 1;
    for (i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        /* the same for a fragment: spaces, control characters and non-ASCII text stay as written */
        if (mode == M_FRAGMENT && (c <= ' ' || c >= 0x7f)) continue;
        switch (c) {
        case '!': case '$': case '&': case '\'': case '(': case ')': case '*': case '+': case ',': case ';':
        case '=': case ':': case '@': case '[': case ']': case '%':
            continue;
        default:
            if (should_escape(c, mode)) return 0;
        }
    }
    return 1;
}

static int get_scheme(fhp_str raw, fhp_str *scheme, fhp_str *rest) {
    size_t i;
    for (i = 0; i < raw.len; i++) {
        unsigned char c = (unsigned char)raw.ptr[i];
        if (fhp_is_alpha_ascii(c)) continue;
        if (fhp_is_digit(c) || c == '+' || c == '-' || c == '.') {
            if (i == 0) break;
            continue;
        }
        if (c == ':') {
            if (i == 0) return -1; /* missing protocol scheme */
            *scheme = fhp_s(raw.ptr, i);
            *rest = fhp_s(raw.ptr + i + 1, raw.len - i - 1);
            return 0;
        }
        break;
    }
    *scheme = FHP_EMPTY;
    *rest = raw;
    return 0;
}

static int set_path(fhp_arena *a, fhp_url *u, fhp_str p) {
    fhp_str path;
    if (unescape(a, p, M_PATH, &path) != 0) return -1;
    u->path = path;
    u->raw_path = fhp_str_eq(escape(a, path, M_PATH), p) ? FHP_EMPTY : p;
    return 0;
}

static fhp_str escaped_path(fhp_arena *a, const fhp_url *u) {
    if (u->raw_path.len && valid_encoded(u->raw_path, M_PATH)) {
        fhp_str p;
        if (unescape(a, u->raw_path, M_PATH, &p) == 0 && fhp_str_eq(p, u->path)) return u->raw_path;
    }
    if (u->path.len == 1 && u->path.ptr[0] == '*') return u->path;
    return escape(a, u->path, M_PATH);
}

static fhp_str escaped_fragment(fhp_arena *a, const fhp_url *u) {
    if (u->raw_fragment.len && valid_encoded(u->raw_fragment, M_FRAGMENT)) {
        fhp_str f;
        if (unescape(a, u->raw_fragment, M_FRAGMENT, &f) == 0 && fhp_str_eq(f, u->fragment)) return u->raw_fragment;
    }
    return escape(a, u->fragment, M_FRAGMENT);
}

static int valid_optional_port(fhp_str port) {
    size_t i;
    if (port.len == 0) return 1;
    if (port.ptr[0] != ':') return 0;
    for (i = 1; i < port.len; i++)
        if (!fhp_is_digit((unsigned char)port.ptr[i])) return 0;
    return 1;
}

static ptrdiff_t last_index(fhp_str s, char c) {
    size_t i = s.len;
    while (i > 0) {
        i--;
        if (s.ptr[i] == c) return (ptrdiff_t)i;
    }
    return -1;
}

static ptrdiff_t first_index(fhp_str s, char c) {
    const char *p = s.len ? (const char *)fhp_memchr(s.ptr, c, s.len) : NULL;
    return p ? p - s.ptr : -1;
}

FHP_INLINE fhp_str tail(fhp_str s, size_t from) { return fhp_s(s.ptr + from, s.len - from); }
FHP_INLINE fhp_str head(fhp_str s, size_t to) { return fhp_s(s.ptr, to); }

static int parse_host(fhp_arena *a, fhp_str host, fhp_str *out) {
    if (host.len && host.ptr[0] == '[') {
        ptrdiff_t i = last_index(host, ']');
        if (i < 0) return -1;
        if (!valid_optional_port(tail(host, (size_t)i + 1))) return -1;
    } else {
        ptrdiff_t i = last_index(host, ':');
        if (i >= 0 && !valid_optional_port(tail(host, (size_t)i))) return -1;
    }
    return unescape(a, host, M_HOST, out);
}

static int valid_userinfo(fhp_str s) {
    size_t i;
    for (i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (is_alnum(c) || (c && strchr("-._:~!$&'()*+,;=%@", c))) continue;
        return 0;
    }
    return 1;
}

static int parse_authority(fhp_arena *a, fhp_url *u, fhp_str authority) {
    ptrdiff_t at = last_index(authority, '@');
    fhp_str userinfo;
    ptrdiff_t colon;
    if (parse_host(a, at < 0 ? authority : tail(authority, (size_t)at + 1), &u->host) != 0) return -1;
    if (at < 0) return 0;
    userinfo = head(authority, (size_t)at);
    if (!valid_userinfo(userinfo)) return -1;
    colon = first_index(userinfo, ':');
    u->has_user = 1;
    if (colon < 0) {
        fhp_str name;
        if (unescape(a, userinfo, M_USER_PASSWORD, &name) != 0) return -1;
        u->user = escape(a, name, M_USER_PASSWORD);
    } else {
        fhp_str name, password;
        fhp_buf b;
        if (unescape(a, head(userinfo, (size_t)colon), M_USER_PASSWORD, &name) != 0) return -1;
        if (unescape(a, tail(userinfo, (size_t)colon + 1), M_USER_PASSWORD, &password) != 0) return -1;
        fhp_buf_init(&b, a, userinfo.len + 8);
        fhp_buf_adds(&b, escape(a, name, M_USER_PASSWORD));
        fhp_buf_addc(&b, ':');
        fhp_buf_adds(&b, escape(a, password, M_USER_PASSWORD));
        u->user = fhp_buf_str(&b);
    }
    return 0;
}

static int parse_no_fragment(fhp_arena *a, fhp_str raw, fhp_url *u) {
    fhp_str scheme, rest;
    ptrdiff_t q;
    /* Unlike net/url, control characters are no error: System.Uri keeps them in a relative link ("jav\tascript:x"
       is a path on the page's site). */
    memset(u, 0, sizeof *u);
    u->scheme = u->opaque = u->user = u->host = u->path = u->raw_path = FHP_EMPTY;
    u->raw_query = u->fragment = u->raw_fragment = FHP_EMPTY;
    if (raw.len == 1 && raw.ptr[0] == '*') {
        u->path = raw;
        return 0;
    }
    if (get_scheme(raw, &scheme, &rest) != 0) return -1;
    u->scheme = fhp_to_lower(a, scheme);

    q = first_index(rest, '?');
    if (q >= 0 && (size_t)q == rest.len - 1) {
        u->force_query = 1;
        rest.len--;
    } else if (q >= 0) {
        u->raw_query = tail(rest, (size_t)q + 1);
        rest = head(rest, (size_t)q);
    }

    if (!(rest.len && rest.ptr[0] == '/') && u->scheme.len) {
        /* rootless paths are opaque (RFC 3986) */
        u->opaque = rest;
        return 0;
    }
    /* A relative-path reference with a ':' in its first segment is an error for net/url; for System.Uri it is a path
       when what is before the ':' is no scheme ("java script:x", "1a:b"). */

    if ((u->scheme.len || !(rest.len >= 3 && memcmp(rest.ptr, "///", 3) == 0)) && rest.len >= 2 &&
        memcmp(rest.ptr, "//", 2) == 0) {
        fhp_str authority = tail(rest, 2);
        ptrdiff_t slash = first_index(authority, '/');
        rest = FHP_EMPTY;
        if (slash >= 0) {
            rest = tail(authority, (size_t)slash);
            authority = head(authority, (size_t)slash);
        }
        if (parse_authority(a, u, authority) != 0) return -1;
    }
    return set_path(a, u, rest);
}

/* net/url Parse on bytes. */
static int parse_url(fhp_arena *a, fhp_str raw, fhp_url *u) {
    ptrdiff_t hash = first_index(raw, '#');
    if (parse_no_fragment(a, hash < 0 ? raw : head(raw, (size_t)hash), u) != 0) return -1;
    if (hash >= 0) {
        fhp_str frag = tail(raw, (size_t)hash + 1);
        u->has_fragment = 1;
        if (unescape(a, frag, M_FRAGMENT, &u->fragment) != 0) return -1;
        u->raw_fragment = fhp_str_eq(escape(a, u->fragment, M_FRAGMENT), frag) ? FHP_EMPTY : frag;
    }
    return 0;
}

static fhp_str resolve_path(fhp_arena *a, fhp_str base, fhp_str r) {
    fhp_buf full, dst;
    fhp_str remaining, elem = FHP_EMPTY;
    int first = 1, found = 1;
    fhp_buf_init(&full, a, base.len + r.len + 1);
    if (r.len == 0) {
        fhp_buf_adds(&full, base);
    } else if (r.ptr[0] != '/') {
        ptrdiff_t i = last_index(base, '/');
        fhp_buf_add(&full, base.ptr, i < 0 ? 0 : (size_t)i + 1);
        fhp_buf_adds(&full, r);
    } else {
        fhp_buf_adds(&full, r);
    }
    if (full.len == 0) return FHP_EMPTY;

    fhp_buf_init(&dst, a, full.len + 2);
    fhp_buf_addc(&dst, '/');
    remaining = fhp_buf_str(&full);
    while (found) {
        ptrdiff_t slash = first_index(remaining, '/');
        found = slash >= 0;
        if (found) {
            elem = head(remaining, (size_t)slash);
            remaining = tail(remaining, (size_t)slash + 1);
        } else {
            elem = remaining;
            remaining = FHP_EMPTY;
        }
        if (elem.len == 1 && elem.ptr[0] == '.') {
            first = 0;
            continue;
        }
        if (elem.len == 2 && elem.ptr[0] == '.' && elem.ptr[1] == '.') {
            fhp_str s = fhp_s(dst.p + 1, dst.len - 1);
            ptrdiff_t index = last_index(s, '/');
            if (index < 0) {
                dst.len = 1;
                first = 1;
            } else {
                /* "/" + s[..index] */
                dst.len = 1 + (size_t)index;
            }
        } else {
            if (!first) fhp_buf_addc(&dst, '/');
            fhp_buf_adds(&dst, elem);
            first = 0;
        }
    }
    if ((elem.len == 1 && elem.ptr[0] == '.') || (elem.len == 2 && elem.ptr[0] == '.' && elem.ptr[1] == '.'))
        fhp_buf_addc(&dst, '/');
    if (dst.len > 1 && dst.p[1] == '/') return fhp_s(dst.p + 1, dst.len - 1);
    return fhp_buf_str(&dst);
}

/* net/url ResolveReference. */
static void resolve_reference(fhp_arena *a, const fhp_url *base, const fhp_url *r, fhp_url *url) {
    *url = *r;
    if (r->scheme.len == 0) url->scheme = base->scheme;
    if (r->scheme.len || r->host.len || r->has_user) {
        fhp_str p = resolve_path(a, escaped_path(a, r), FHP_EMPTY);
        set_path(a, url, p); /* as net/url: on an error the path stays as it was */
        return;
    }
    if (r->opaque.len) {
        url->has_user = 0;
        url->user = url->host = url->path = FHP_EMPTY;
        return;
    }
    if (r->path.len == 0 && !r->force_query && r->raw_query.len == 0) {
        url->raw_query = base->raw_query;
        if (r->fragment.len == 0 && !r->has_fragment) {
            /* "" keeps the fragment of the page; "#" has an empty one of its own, as System.Uri reads it */
            url->fragment = base->fragment;
            url->raw_fragment = base->raw_fragment;
            url->has_fragment = base->has_fragment;
        }
    }
    if (r->path.len == 0 && base->opaque.len) {
        url->opaque = base->opaque;
        url->has_user = 0;
        url->user = url->host = url->path = FHP_EMPTY;
        return;
    }
    url->host = base->host;
    url->has_user = base->has_user;
    url->user = base->user;
    set_path(a, url, resolve_path(a, escaped_path(a, base), escaped_path(a, r)));
}

static const char *default_port(fhp_str scheme) {
#define IS(w) (scheme.len == sizeof(w) - 1 && memcmp(scheme.ptr, w, scheme.len) == 0)
    if (IS("http") || IS("ws")) return "80";
    if (IS("https") || IS("wss")) return "443";
    if (IS("ftp")) return "21";
#undef IS
    return "";
}

static void split_host_port(fhp_str host_port, fhp_str *host, fhp_str *port) {
    ptrdiff_t colon = last_index(host_port, ':');
    *host = host_port;
    *port = FHP_EMPTY;
    if (colon >= 0 && valid_optional_port(tail(host_port, (size_t)colon))) {
        *port = tail(host_port, (size_t)colon + 1);
        *host = head(host_port, (size_t)colon);
    }
    if (host->len >= 2 && host->ptr[0] == '[' && host->ptr[host->len - 1] == ']') *host = fhp_s(host->ptr + 1, host->len - 2);
}

/* A host System.Uri reads as an IPv4 address ("1" is 0.0.0.1, "127.1" 127.0.0.1, "0x7f.1" and "0177.1" too):
   1 to 4 parts, decimal, octal (a leading 0) or hex (0x), the last one filling the bytes left. Writes the address
   into out (16 bytes) and gives its length, or 0. */
static size_t ipv4(fhp_str host, char *out) {
    uint64_t parts[4];
    size_t n = 0, i = 0, len;
    uint32_t value;
    if (host.len == 0) return 0;
    while (i <= host.len) {
        size_t start = i;
        uint64_t v = 0;
        int base = 10, digits = 0;
        if (n == 4) return 0;
        if (i + 1 < host.len && host.ptr[i] == '0' && (host.ptr[i + 1] == 'x' || host.ptr[i + 1] == 'X')) {
            base = 16;
            i += 2;
            start = i;
        } else if (i < host.len && host.ptr[i] == '0') {
            base = 8;
        }
        for (; i < host.len && host.ptr[i] != '.'; i++) {
            unsigned char c = (unsigned char)host.ptr[i];
            int d;
            if (fhp_is_digit(c))
                d = c - '0';
            else if (base == 16 && fhp_is_hex(c))
                d = (c | 0x20) - 'a' + 10;
            else
                return 0;
            if (d >= base) return 0;
            v = v * (uint64_t)base + (uint64_t)d;
            if (v > 0xFFFFFFFFull) return 0;
            digits++;
        }
        if (i == start || (base == 16 && !digits)) return 0; /* an empty part, "0x" */
        parts[n++] = v;
        if (i == host.len) break;
        i++; /* '.' */
        if (i == host.len) return 0; /* "1." is a name */
    }
    for (i = 0; i + 1 < n; i++)
        if (parts[i] > 255) return 0;
    if (parts[n - 1] > (n == 1 ? 0xFFFFFFFFull : (1ull << (8 * (5 - n))) - 1)) return 0;
    value = 0;
    for (i = 0; i + 1 < n; i++) value |= (uint32_t)parts[i] << (24 - 8 * i);
    value |= (uint32_t)parts[n - 1];
    len = (size_t)sprintf(out, "%u.%u.%u.%u", (unsigned)(value >> 24), (unsigned)(value >> 16 & 255),
                          (unsigned)(value >> 8 & 255), (unsigned)(value & 255));
    return len;
}

/* U+FFFD and the noncharacters: System.Uri writes them escaped. */
FHP_INLINE int kept_escaped(uint32_t cp) { return cp == 0xFFFD || (cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE; }

/* Raw text: U+FFFD and the noncharacters escaped. */
static void add_raw(fhp_buf *out, const char *s, size_t len) {
    size_t i = 0, run = 0;
    while (i < len) {
        size_t size;
        uint32_t cp;
        if ((unsigned char)s[i] < 0xEF) {
            i++;
            continue;
        }
        cp = fhp_utf8_decode(s + i, len - i, &size);
        if (kept_escaped(cp) && fhp_utf8_valid_prefix(s + i, size) == size) {
            size_t k;
            fhp_buf_add(out, s + run, i - run);
            for (k = 0; k < size; k++) {
                unsigned char c = (unsigned char)s[i + k];
                char e[3];
                e[0] = '%';
                e[1] = upper_hex[c >> 4];
                e[2] = upper_hex[c & 15];
                fhp_buf_add(out, e, 3);
            }
            run = i + size;
        }
        i += size;
    }
    fhp_buf_add(out, s + run, len - run);
}

/* Decodes %XX escapes except those of reserved and control characters; escaped bytes of non-ASCII text are decoded
   when they form valid UTF-8 (but for U+FFFD and the noncharacters, kept as written). */
static void unescape_for_display(fhp_arena *a, fhp_str s, fhp_buf *out) {
    size_t i = 0, run = 0;
#define ESCAPED(j) ((j) + 2 < s.len && s.ptr[j] == '%' && fhp_is_hex((unsigned char)s.ptr[(j) + 1]) && \
                    fhp_is_hex((unsigned char)s.ptr[(j) + 2]))
#define VALUE(j) ((unsigned char)(unhex((unsigned char)s.ptr[(j) + 1]) << 4 | unhex((unsigned char)s.ptr[(j) + 2])))
    if (first_index(s, '%') < 0) {
        add_raw(out, s.ptr, s.len);
        return;
    }
    while (i < s.len) {
        unsigned char c;
        if (!ESCAPED(i)) {
            i++;
            continue;
        }
        add_raw(out, s.ptr + run, i - run);
        c = VALUE(i);
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7f || strchr("%/?#[]@:!$&'()*+,;=\\", c))
                fhp_buf_add(out, s.ptr + i, 3);
            else
                fhp_buf_addc(out, (char)c);
            i += 3;
        } else {
            /* a run of escaped bytes >= 0x80: decoded together when it is valid UTF-8 */
            size_t j = i;
            fhp_buf bytes;
            fhp_buf_init(&bytes, a, 16);
            while (ESCAPED(j)) {
                unsigned char v = VALUE(j);
                if (v < 0x80) break;
                fhp_buf_addc(&bytes, (char)v);
                j += 3;
            }
            if (fhp_utf8_valid_prefix(bytes.p, bytes.len) == bytes.len) {
                size_t k = 0, from = i;
                while (k < bytes.len) {
                    size_t size;
                    uint32_t cp = fhp_utf8_decode(bytes.p + k, bytes.len - k, &size);
                    if (kept_escaped(cp))
                        fhp_buf_add(out, s.ptr + from, size * 3);
                    else
                        fhp_buf_add(out, bytes.p + k, size);
                    k += size;
                    from += size * 3;
                }
            } else {
                fhp_buf_add(out, s.ptr + i, j - i);
            }
            i = j;
        }
        run = i;
    }
    add_raw(out, s.ptr + run, s.len - run);
#undef ESCAPED
#undef VALUE
}

/* Writes a resolved URL as the .NET version does (System.Uri.ToString): the scheme and host in lower case, no default
   port, an empty path as "/", and percent-escapes decoded except those of the characters that delimit URL parts
   ("%2F" stays) and of control characters; non-ASCII text is written as is. */
static fhp_str display_string(fhp_arena *out, fhp_arena *tmp, const fhp_url *u) {
    fhp_buf b;
    fhp_str scheme = fhp_to_lower(tmp, u->scheme);
    fhp_buf_init(&b, out, 64);
    fhp_buf_adds(&b, scheme);
    fhp_buf_addc(&b, ':');
    if (u->opaque.len) {
        fhp_buf_adds(&b, u->opaque);
    } else {
        fhp_str path;
        if (u->host.len || u->has_user) {
            fhp_str host, port;
            fhp_buf_add(&b, "//", 2);
            if (u->has_user) {
                fhp_buf_adds(&b, u->user);
                fhp_buf_addc(&b, '@');
            }
            split_host_port(u->host, &host, &port);
            if (u->host.ptr[0] == '[') fhp_buf_addc(&b, '['); /* IPv6 */
            {
                char address[16];
                size_t n = u->host.ptr[0] == '[' ? 0 : ipv4(host, address);
                if (n)
                    fhp_buf_add(&b, address, n);
                else
                    fhp_buf_adds(&b, fhp_to_lower(tmp, host));
            }
            if (u->host.ptr[0] == '[') fhp_buf_addc(&b, ']');
            if (port.len && !fhp_str_eq(port, fhp_cs(default_port(scheme)))) {
                fhp_buf_addc(&b, ':');
                fhp_buf_adds(&b, port);
            }
        }
        path = escaped_path(tmp, u);
        if (path.len == 0 && u->host.len) path = fhp_s("/", 1);
        unescape_for_display(tmp, path, &b);
    }
    if (u->raw_query.len || u->force_query) {
        fhp_buf_addc(&b, '?');
        unescape_for_display(tmp, u->raw_query, &b);
    }
    if (u->fragment.len || u->has_fragment) {
        fhp_buf_addc(&b, '#');
        unescape_for_display(tmp, escaped_fragment(tmp, u), &b);
    }
    return fhp_buf_str(&b);
}

/* Parses a page URL with its own scheme and host; NULL for anything else. */
fhp_url *fhp_absolute_url(fhp_arena *a, fhp_str s) {
    fhp_url *u;
    if (s.len == 0) return NULL;
    u = (fhp_url *)fhp_alloc(a, sizeof(fhp_url));
    if (!u || parse_url(a, s, u) != 0) return NULL;
    if (u->scheme.len == 0 ||
        (u->host.len == 0 && u->opaque.len == 0 && !fhp_equal_fold(u->scheme, fhp_s("file", 4))))
        return NULL;
    return u;
}

/* The raw attribute value with its character references decoded and made absolute against the page. Percent-escapes
   are part of the URL and are kept. An empty link gives the page URL. */
fhp_str fhp_correct_link(fhp_arena *out, fhp_str raw, fhp_str page_url, const fhp_url *base) {
    fhp_str link;
    if (raw.len == 0) return fhp_s(fhp_strndup(out, page_url.ptr, page_url.len), page_url.len);
    link = fhp_decode(out, raw, 1);
    if (!base) return link;
    return fhp_resolve_link(out, link, base);
}

/* Whether System.Uri takes the authority of a "//host/path" link: a host of letters, digits, '-', '_', '.' and
   non-ASCII text without an empty label ("a..b", ".a"), or an IPv6 address in brackets; any other one makes the link
   stay as written. */
static int valid_authority(fhp_str authority) {
    ptrdiff_t at = last_index(authority, '@');
    fhp_str host = at < 0 ? authority : tail(authority, (size_t)at + 1);
    size_t i, end;
    if (host.len && host.ptr[0] == '[') { /* an IPv6 address: hex digits, ':' (one at least) and '.' */
        int colon = 0;
        for (i = 1; i < host.len && host.ptr[i] != ']'; i++) {
            unsigned char c = (unsigned char)host.ptr[i];
            if (c == ':')
                colon = 1;
            else if (!fhp_is_hex(c) && c != '.')
                return 0;
        }
        return colon;
    }
    end = host.len;
    for (i = 0; i < host.len; i++) {
        if (host.ptr[i] == ':') {
            end = i;
            break;
        }
    }
    if (end == 0 || host.ptr[0] == '.') return 0;
    for (i = 0; i < end; i++) {
        unsigned char c = (unsigned char)host.ptr[i];
        if (c == '.' && i + 1 < end && host.ptr[i + 1] == '.') return 0;
        if (!(c >= 0x80 || is_alnum(c) || c == '-' || c == '_' || c == '.' || c == '%')) return 0;
    }
    return 1;
}

/* The relative link as System.Uri reads it, written so that the net/url rules below give its result: a '%' that starts
   no escape is "%25", backslashes in the path are slashes and "%2E" a dot (so "a\\..\\b" and ".%2E/x" are dot
   segments), "https:x" with the scheme of the page is "x", "x:" and ":x" are paths. *as_is: the link stays as written
   ("//" or "///x": no host). */
static fhp_str prepare_relative(fhp_arena *a, fhp_str t, const fhp_url *base, int *as_is) {
    fhp_buf b;
    size_t i, path_end, start = 0, scheme_end = 0, authority_end = 0;
    int dot_prefix = 0, path_prefix = 0;
    *as_is = 0;
    if (t.len >= 2 && t.ptr[0] == '/' && t.ptr[1] == '/' &&
        (t.len == 2 || t.ptr[2] == '/' || t.ptr[2] == '?' || t.ptr[2] == '#')) {
        *as_is = 1;
        return t;
    }
    /* a scheme: a letter, then letters, digits, '+', '-', '.', then ':' */
    if (t.len && fhp_is_alpha_ascii((unsigned char)t.ptr[0])) {
        for (i = 1; i < t.len; i++) {
            unsigned char c = (unsigned char)t.ptr[i];
            if (c == ':') {
                scheme_end = i;
                break;
            }
            if (!(fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '+' || c == '-' || c == '.')) break;
        }
    }
    if (t.len && t.ptr[0] == ':') {
        path_prefix = 1; /* ":x" is a path */
    } else if (scheme_end) {
        fhp_str rest = fhp_s(t.ptr + scheme_end + 1, t.len - scheme_end - 1);
        if (base->scheme.len == scheme_end && fhp_eq_ignore_ascii_case(t.ptr, base->scheme.ptr, scheme_end)) {
            /* "https:x" on an https page: "x"; "https:" the page; "https://x" and "https:\\x" are absolute */
            if (rest.len >= 2 && (rest.ptr[0] == '/' || rest.ptr[0] == '\\') && (rest.ptr[1] == '/' || rest.ptr[1] == '\\'))
                return t;
            start = scheme_end + 1;
            if (rest.len && (rest.ptr[0] == '?' || rest.ptr[0] == '#')) path_prefix = 1;
        } else if (rest.len == 0 && scheme_end == 1) {
            path_prefix = 1; /* "x:" (one letter: a drive for System.Uri) is a path */
        }
    }
    for (path_end = start; path_end < t.len && t.ptr[path_end] != '?' && t.ptr[path_end] != '#'; path_end++) {
    }
    /* "\/x" is "//x"; the host of "//host/x" is left as written */
    if (path_end - start >= 2 && (t.ptr[start] == '/' || t.ptr[start] == '\\') && t.ptr[start + 1] == '/') {
        for (authority_end = start + 2; authority_end < path_end && t.ptr[authority_end] != '/'; authority_end++) {
        }
        if (!valid_authority(fhp_s(t.ptr + start + 2, authority_end - start - 2))) {
            *as_is = 1;
            return t;
        }
    } else if (path_end - start >= 2 && t.ptr[start] == '/' && t.ptr[start + 1] == '\\') {
        dot_prefix = 1; /* "/\\x": a path that starts with "//", not a host */
    } else if (path_end - start >= 2 && t.ptr[start] == '\\' && t.ptr[start + 1] == '\\') {
        dot_prefix = 1; /* (System.Uri on Windows reads "\\\\host\\share" as a file share) */
    }
    fhp_buf_init(&b, a, t.len + 16);
    if (path_prefix) fhp_buf_add(&b, "./", 2);
    if (dot_prefix) fhp_buf_add(&b, "/.", 2);
    for (i = start; i < t.len; i++) {
        char c = t.ptr[i];
        if (i < authority_end) {
            fhp_buf_addc(&b, i < start + 2 ? '/' : c);
        } else if (c == '%') {
            if (i + 2 >= t.len || !fhp_is_hex((unsigned char)t.ptr[i + 1]) || !fhp_is_hex((unsigned char)t.ptr[i + 2])) {
                fhp_buf_add(&b, "%25", 3);
            } else if (i < path_end && t.ptr[i + 1] == '2' && (t.ptr[i + 2] == 'E' || t.ptr[i + 2] == 'e')) {
                fhp_buf_addc(&b, '.');
                i += 2;
            } else {
                fhp_buf_addc(&b, '%');
            }
        } else if (c == '\\' && i < path_end) {
            fhp_buf_addc(&b, '/');
        } else {
            fhp_buf_addc(&b, c);
        }
    }
    return fhp_buf_str(&b);
}

/* A decoded link made absolute against the page (base not NULL): a link with its own scheme, or one that is no URL,
   is returned as it is. */
fhp_str fhp_resolve_link(fhp_arena *out, fhp_str link, const fhp_url *base) {
    fhp_str result, prepared;
    fhp_url r, u;
    fhp_arena *tmp;
    fhp_mark m;
    int as_is;
    tmp = fhp_scratch();
    m = fhp_arena_mark(tmp);
    prepared = prepare_relative(tmp, fhp_trim(link), base, &as_is);
    /* a link with its own scheme ("https://...", "mailto:...", "file:...") is absolute: "/path" and "//host/path"
       are relative */
    if (as_is || parse_url(tmp, prepared, &r) != 0 || r.scheme.len) {
        fhp_arena_release(tmp, m);
        return link;
    }
    resolve_reference(tmp, base, &r, &u);
    result = display_string(out, tmp, &u);
    if (out != tmp) fhp_arena_release(tmp, m);
    return result;
}

static fhp_str link_from(const fhp_doc *doc, fhp_node n, const char *attr, const char *base_url, fhp_arena *a) {
    fhp_arena *out;
    fhp_str raw;
    if (!fhp_valid(doc, n)) return FHP_EMPTY;
    out = fhp_result_arena(doc, a);
    raw = fhp_attr_raw_s(doc, n, fhp_cs(attr));
    if (!base_url) return fhp_correct_link(out, raw, doc->url, doc->base);
    {
        fhp_arena *tmp = fhp_scratch();
        fhp_mark m = fhp_arena_mark(tmp);
        fhp_str page = fhp_cs(base_url);
        fhp_url *base = fhp_absolute_url(tmp, page);
        fhp_str result = fhp_correct_link(out, raw, page, base);
        if (out != tmp) fhp_arena_release(tmp, m);
        return result;
    }
}

fhp_str fhp_href(const fhp_doc *doc, fhp_node n, fhp_arena *a) { return link_from(doc, n, "href", NULL, a); }
fhp_str fhp_src(const fhp_doc *doc, fhp_node n, fhp_arena *a) { return link_from(doc, n, "src", NULL, a); }
fhp_str fhp_href_from(const fhp_doc *doc, fhp_node n, const char *base_url, fhp_arena *a) {
    return link_from(doc, n, "href", base_url ? base_url : "", a);
}
fhp_str fhp_src_from(const fhp_doc *doc, fhp_node n, const char *base_url, fhp_arena *a) {
    return link_from(doc, n, "src", base_url ? base_url : "", a);
}

static fhp_str href_after_scheme(const fhp_doc *doc, fhp_node n, const char *scheme, fhp_arena *a) {
    fhp_str href;
    size_t sl = strlen(scheme);
    ptrdiff_t colon;
    if (!fhp_valid(doc, n)) return FHP_EMPTY;
    href = fhp_trim(fhp_decode(fhp_result_arena(doc, a), fhp_attr_raw_s(doc, n, fhp_s("href", 4)), 1));
    if (href.len < sl || !fhp_eq_ignore_ascii_case(href.ptr, scheme, sl)) return FHP_EMPTY;
    colon = first_index(href, ':');
    return colon < 0 ? FHP_EMPTY : tail(href, (size_t)colon + 1);
}

fhp_str fhp_href_mail_to(const fhp_doc *doc, fhp_node n, fhp_arena *a) { return href_after_scheme(doc, n, "mailto", a); }
fhp_str fhp_href_telephone(const fhp_doc *doc, fhp_node n, fhp_arena *a) { return href_after_scheme(doc, n, "tel", a); }
