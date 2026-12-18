/* JSON: a reader that accepts and rejects what System.Text.Json's Utf8JsonReader does with the options JsonLd() of
 * z3l.FastHtmlParser uses (comments skipped, trailing commas allowed, nesting up to 64, several values one after
 * another), values that keep the text of numbers, the order of the members and the members given twice; and .NET's
 * decimal, as JsonElement.TryGetDecimal and decimal.TryParse read it and decimal.ToString() writes it. */
#include "internal.h"

#include <stdio.h>

#define MAX_DEPTH 64

typedef struct reader {
    const char *s;
    size_t len, p;
    fhp_arena *a;      /* the values */
    fhp_arena *tmp;    /* the stack of the members of the open containers */
    fhp_json *vals;    /* the stack: values... */
    fhp_str *names;    /* ...and the names of the members (objects) */
    size_t top, cap;
    const char *error; /* what is wrong, at error_at */
    size_t error_at;
} reader;

static int fail(reader *r, const char *what) {
    if (!r->error) {
        r->error = what;
        r->error_at = r->p;
    }
    return -1;
}

static int push(reader *r, const fhp_json *v, fhp_str name) {
    if (r->top == r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 64;
        fhp_json *vals = (fhp_json *)fhp_realloc(r->tmp, r->vals, r->cap * sizeof(fhp_json), cap * sizeof(fhp_json));
        fhp_str *names;
        if (!vals) return fail(r, "out of memory");
        r->vals = vals;
        names = (fhp_str *)fhp_realloc(r->tmp, r->names, r->cap * sizeof(fhp_str), cap * sizeof(fhp_str));
        if (!names) return fail(r, "out of memory");
        r->names = names;
        r->cap = cap;
    }
    r->vals[r->top] = *v;
    r->names[r->top] = name;
    r->top++;
    return 0;
}

FHP_INLINE int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

static void skip_ws(reader *r) {
    while (r->p < r->len && is_ws(r->s[r->p])) r->p++;
}

/* Whitespace and comments. A line comment ends at LF or CR; U+2028 and U+2029 in it are an error, as in .NET. */
static int skip_ws_comments(reader *r) {
    for (;;) {
        skip_ws(r);
        if (r->p >= r->len || r->s[r->p] != '/') return 0;
        if (r->p + 1 >= r->len) return fail(r, "unexpected end of a comment");
        if (r->s[r->p + 1] == '/') {
            size_t i = r->p + 2;
            for (; i < r->len && r->s[i] != '\n' && r->s[i] != '\r'; i++) {
                if ((unsigned char)r->s[i] == 0xE2 && i + 2 < r->len && (unsigned char)r->s[i + 1] == 0x80 &&
                    ((unsigned char)r->s[i + 2] == 0xA8 || (unsigned char)r->s[i + 2] == 0xA9)) {
                    r->p = i;
                    return fail(r, "a line separator in a comment");
                }
            }
            r->p = i;
        } else if (r->s[r->p + 1] == '*') {
            ptrdiff_t end = fhp_index(r->s + r->p + 2, r->len - r->p - 2, "*/", 2);
            if (end < 0) return fail(r, "unterminated comment");
            r->p += 2 + (size_t)end + 2;
        } else {
            return fail(r, "'/' that starts no comment");
        }
    }
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hex4(const char *s, uint32_t *v) {
    int i;
    *v = 0;
    for (i = 0; i < 4; i++) {
        int h = hex_value(s[i]);
        if (h < 0) return 0;
        *v = (*v << 4) | (uint32_t)h;
    }
    return 1;
}

/* The escapes of a string that was checked: 🎄 is one code point, a lone surrogate U+FFFD (.NET throws on
   it when the string is read). */
static fhp_str unescape(fhp_arena *a, const char *s, size_t len) {
    fhp_buf out;
    size_t i = 0, run = 0;
    fhp_buf_init(&out, a, len);
    while (i < len) {
        uint32_t cp;
        char c = s[i];
        if (c != '\\') {
            i++;
            continue;
        }
        fhp_buf_add(&out, s + run, i - run);
        c = s[i + 1];
        i += 2;
        switch (c) {
        case 'b': fhp_buf_addc(&out, '\b'); break;
        case 'f': fhp_buf_addc(&out, '\f'); break;
        case 'n': fhp_buf_addc(&out, '\n'); break;
        case 'r': fhp_buf_addc(&out, '\r'); break;
        case 't': fhp_buf_addc(&out, '\t'); break;
        case 'u':
            hex4(s + i, &cp);
            i += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                uint32_t low;
                if (i + 6 <= len && s[i] == '\\' && s[i + 1] == 'u' && hex4(s + i + 2, &low) && low >= 0xDC00 &&
                    low <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 6;
                } else {
                    cp = 0xFFFD;
                }
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                cp = 0xFFFD;
            }
            fhp_buf_add_cp(&out, cp);
            break;
        default: fhp_buf_addc(&out, c); break; /* " \ / */
        }
        run = i;
    }
    fhp_buf_add(&out, s + run, len - run);
    return fhp_buf_str(&out);
}

/* r->s[r->p] is '"'. */
static int read_string(reader *r, fhp_str *out) {
    size_t start = ++r->p;
    int escaped = 0;
    for (;;) {
        unsigned char c;
        const char *q = fhp_memchr2(r->s + r->p, r->len - r->p, '"', '\\');
        size_t stop = q ? (size_t)(q - r->s) : r->len, i;
        for (i = r->p; i < stop; i++) {
            if ((unsigned char)r->s[i] < 0x20) {
                r->p = i;
                return fail(r, "a control character in a string");
            }
        }
        r->p = stop;
        if (!q) return fail(r, "unterminated string");
        if (*q == '"') break;
        escaped = 1;
        if (r->p + 1 >= r->len) return fail(r, "unterminated string");
        c = (unsigned char)r->s[r->p + 1];
        if (c == 'u') {
            uint32_t v;
            if (r->p + 6 > r->len || !hex4(r->s + r->p + 2, &v)) return fail(r, "an invalid \\u escape");
            r->p += 6;
        } else if (c == '"' || c == '\\' || c == '/' || c == 'b' || c == 'f' || c == 'n' || c == 'r' || c == 't') {
            r->p += 2;
        } else {
            return fail(r, "an invalid escape");
        }
    }
    *out = escaped ? unescape(r->a, r->s + start, r->p - start) : fhp_s(r->s + start, r->p - start);
    r->p++;
    return 0;
}

/* After a number: a delimiter or the end. */
FHP_INLINE int is_number_end(const reader *r) {
    char c;
    if (r->p >= r->len) return 1;
    c = r->s[r->p];
    return c == ',' || c == '}' || c == ']' || is_ws(c) || c == '/';
}

static int read_number(reader *r, fhp_str *out) {
    size_t start = r->p;
    if (r->s[r->p] == '-') r->p++;
    if (r->p >= r->len || !fhp_is_digit((unsigned char)r->s[r->p])) return fail(r, "an invalid number");
    if (r->s[r->p] == '0') {
        r->p++;
    } else {
        while (r->p < r->len && fhp_is_digit((unsigned char)r->s[r->p])) r->p++;
    }
    if (r->p < r->len && r->s[r->p] == '.') {
        r->p++;
        if (r->p >= r->len || !fhp_is_digit((unsigned char)r->s[r->p])) return fail(r, "an invalid number");
        while (r->p < r->len && fhp_is_digit((unsigned char)r->s[r->p])) r->p++;
    }
    if (r->p < r->len && (r->s[r->p] == 'e' || r->s[r->p] == 'E')) {
        r->p++;
        if (r->p < r->len && (r->s[r->p] == '+' || r->s[r->p] == '-')) r->p++;
        if (r->p >= r->len || !fhp_is_digit((unsigned char)r->s[r->p])) return fail(r, "an invalid number");
        while (r->p < r->len && fhp_is_digit((unsigned char)r->s[r->p])) r->p++;
    }
    if (!is_number_end(r)) return fail(r, "an invalid end of a number");
    *out = fhp_s(r->s + start, r->p - start);
    return 0;
}

static int read_literal(reader *r, const char *word, size_t n) {
    if (r->len - r->p < n || memcmp(r->s + r->p, word, n) != 0) return fail(r, "an invalid literal");
    r->p += n;
    return 0;
}

/* The members pushed since mark, made the items of v. */
static int close_container(reader *r, fhp_json *v, size_t mark, int object) {
    size_t n = r->top - mark;
    v->len = n;
    if (n) {
        fhp_json *items = (fhp_json *)fhp_alloc(r->a, n * sizeof(fhp_json));
        if (!items) return fail(r, "out of memory");
        memcpy(items, r->vals + mark, n * sizeof(fhp_json));
        v->items = items;
        if (object) {
            fhp_str *names = (fhp_str *)fhp_alloc(r->a, n * sizeof(fhp_str));
            if (!names) return fail(r, "out of memory");
            memcpy(names, r->names + mark, n * sizeof(fhp_str));
            v->names = names;
        }
    }
    r->top = mark;
    return 0;
}

/* r->s[r->p] starts a value (whitespace and comments are skipped). depth: the open containers. */
static int read_value(reader *r, fhp_json *v, int depth) {
    char c;
    memset(v, 0, sizeof *v);
    v->str = FHP_EMPTY;
    if (r->p >= r->len) return fail(r, "unexpected end");
    c = r->s[r->p];
    switch (c) {
    case '{': {
        size_t mark = r->top;
        v->kind = FHP_JSON_OBJECT;
        if (depth >= MAX_DEPTH) return fail(r, "too deep");
        r->p++;
        if (skip_ws_comments(r)) return -1;
        if (r->p < r->len && r->s[r->p] == '}') {
            r->p++;
            return 0;
        }
        for (;;) {
            fhp_str name;
            fhp_json member;
            if (r->p >= r->len || r->s[r->p] != '"') return fail(r, "expected a property name");
            if (read_string(r, &name)) return -1;
            skip_ws(r); /* no comment before ':' */
            if (r->p >= r->len || r->s[r->p] != ':') return fail(r, "expected ':'");
            r->p++;
            if (skip_ws_comments(r)) return -1;
            if (read_value(r, &member, depth + 1)) return -1;
            if (push(r, &member, name)) return -1;
            if (skip_ws_comments(r)) return -1;
            if (r->p < r->len && r->s[r->p] == '}') {
                r->p++;
                break;
            }
            if (r->p >= r->len || r->s[r->p] != ',') return fail(r, "expected ',' or '}'");
            r->p++;
            if (skip_ws_comments(r)) return -1;
            if (r->p < r->len && r->s[r->p] == '}') { /* a trailing comma */
                r->p++;
                break;
            }
        }
        v->names = NULL;
        return close_container(r, v, mark, 1);
    }
    case '[': {
        size_t mark = r->top;
        v->kind = FHP_JSON_ARRAY;
        if (depth >= MAX_DEPTH) return fail(r, "too deep");
        r->p++;
        if (skip_ws_comments(r)) return -1;
        if (r->p < r->len && r->s[r->p] == ']') {
            r->p++;
            return 0;
        }
        for (;;) {
            fhp_json item;
            if (read_value(r, &item, depth + 1)) return -1;
            if (push(r, &item, FHP_EMPTY)) return -1;
            if (skip_ws_comments(r)) return -1;
            if (r->p < r->len && r->s[r->p] == ']') {
                r->p++;
                break;
            }
            if (r->p >= r->len || r->s[r->p] != ',') return fail(r, "expected ',' or ']'");
            r->p++;
            if (skip_ws_comments(r)) return -1;
            if (r->p < r->len && r->s[r->p] == ']') {
                r->p++;
                break;
            }
        }
        return close_container(r, v, mark, 0);
    }
    case '"':
        v->kind = FHP_JSON_STRING;
        return read_string(r, &v->str);
    case 't':
        v->kind = FHP_JSON_TRUE;
        return read_literal(r, "true", 4);
    case 'f':
        v->kind = FHP_JSON_FALSE;
        return read_literal(r, "false", 5);
    case 'n':
        v->kind = FHP_JSON_NULL;
        return read_literal(r, "null", 4);
    default:
        if (c == '-' || fhp_is_digit((unsigned char)c)) {
            v->kind = FHP_JSON_NUMBER;
            return read_number(r, &v->str);
        }
        return fail(r, "an invalid start of a value");
    }
}

int fhp_json_read(const char *text, size_t len, fhp_arena *a, fhp_jsons *out, const char **error, size_t *error_at) {
    reader r;
    fhp_arena *tmp = fhp_scratch();
    fhp_mark m = fhp_arena_mark(tmp);
    size_t values = 0; /* the top-level values read: the bottom of the stack */
    int status = 0;
    memset(&r, 0, sizeof r);
    r.s = text;
    r.len = len;
    r.a = a;
    r.tmp = tmp;
    out->items = NULL;
    out->len = 0;
    for (;;) {
        fhp_json v;
        if (skip_ws_comments(&r) || (r.p < r.len && (read_value(&r, &v, 0) || push(&r, &v, FHP_EMPTY)))) {
            status = -1;
            break;
        }
        if (r.p >= r.len) break;
        values = r.top;
    }
    if (status == 0) values = r.top;
    if (values) {
        fhp_json *items = (fhp_json *)fhp_alloc(a, values * sizeof(fhp_json));
        if (items) {
            memcpy(items, r.vals, values * sizeof(fhp_json));
            out->items = items;
            out->len = values;
        } else {
            status = fail(&r, "out of memory");
        }
    }
    if (tmp != a) fhp_arena_release(tmp, m); /* values read into the scratch arena stay with the stack */
    if (status) {
        if (error) *error = r.error ? r.error : "invalid JSON";
        if (error_at) *error_at = r.error_at;
    }
    return status;
}

int fhp_json_parse(const char *text, size_t len, fhp_arena *a, fhp_jsons *out, fhp_str *err) {
    const char *error;
    size_t at;
    char *copy;
    int status;
    out->items = NULL;
    out->len = 0;
    if (err) *err = FHP_EMPTY;
    if (!a) return -1;
    copy = fhp_strndup(a, text ? text : "", text ? len : 0);
    if (!copy) return -1;
    status = fhp_json_read(copy, text ? len : 0, a, out, &error, &at);
    if (status && err) {
        char msg[96];
        int n = snprintf(msg, sizeof msg, "%s at byte %u", error, (unsigned)at);
        *err = fhp_s(fhp_strndup(a, msg, (size_t)n), (size_t)n);
    }
    return status;
}

const fhp_json *fhp_json_get_s(const fhp_json *object, fhp_str name) {
    size_t i;
    if (!object || object->kind != FHP_JSON_OBJECT) return NULL;
    for (i = object->len; i-- > 0;) {
        if (fhp_str_eq(object->names[i], name)) return &object->items[i];
    }
    return NULL;
}

const fhp_json *fhp_json_get(const fhp_json *object, const char *name) { return fhp_json_get_s(object, fhp_cs(name)); }

static void write_string(fhp_buf *b, fhp_str s) {
    static const char hex[] = "0123456789abcdef";
    size_t i, run = 0;
    fhp_buf_addc(b, '"');
    for (i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        fhp_buf_add(b, s.ptr + run, i - run);
        run = i + 1;
        fhp_buf_addc(b, '\\');
        switch (c) {
        case '"': fhp_buf_addc(b, '"'); break;
        case '\\': fhp_buf_addc(b, '\\'); break;
        case '\b': fhp_buf_addc(b, 'b'); break;
        case '\f': fhp_buf_addc(b, 'f'); break;
        case '\n': fhp_buf_addc(b, 'n'); break;
        case '\r': fhp_buf_addc(b, 'r'); break;
        case '\t': fhp_buf_addc(b, 't'); break;
        default: {
            char u[5] = {'u', '0', '0', hex[c >> 4], hex[c & 15]};
            fhp_buf_add(b, u, 5);
        }
        }
    }
    fhp_buf_add(b, s.ptr + run, s.len - run);
    fhp_buf_addc(b, '"');
}

static void write_value(fhp_buf *b, const fhp_json *v) {
    size_t i;
    switch (v->kind) {
    case FHP_JSON_NULL: fhp_buf_add(b, "null", 4); break;
    case FHP_JSON_FALSE: fhp_buf_add(b, "false", 5); break;
    case FHP_JSON_TRUE: fhp_buf_add(b, "true", 4); break;
    case FHP_JSON_NUMBER: fhp_buf_adds(b, v->str); break;
    case FHP_JSON_STRING: write_string(b, v->str); break;
    case FHP_JSON_ARRAY:
        fhp_buf_addc(b, '[');
        for (i = 0; i < v->len; i++) {
            if (i) fhp_buf_addc(b, ',');
            write_value(b, &v->items[i]);
        }
        fhp_buf_addc(b, ']');
        break;
    default:
        fhp_buf_addc(b, '{');
        for (i = 0; i < v->len; i++) {
            if (i) fhp_buf_addc(b, ',');
            write_string(b, v->names[i]);
            fhp_buf_addc(b, ':');
            write_value(b, &v->items[i]);
        }
        fhp_buf_addc(b, '}');
    }
}

fhp_str fhp_json_write(const fhp_json *value, fhp_arena *a) {
    fhp_buf b;
    if (!value || !a) return FHP_EMPTY;
    fhp_buf_init(&b, a, 64);
    write_value(&b, value);
    return fhp_buf_str(&b);
}

/* ----- copies ----- */

static fhp_str copy_str(fhp_arena *a, fhp_str s) { return fhp_s(fhp_strndup(a, s.ptr, s.len), s.len); }

static void copy_into(fhp_arena *a, fhp_json *to, const fhp_json *from) {
    size_t i;
    *to = *from;
    if (from->kind == FHP_JSON_STRING || from->kind == FHP_JSON_NUMBER) {
        to->str = copy_str(a, from->str);
    } else if (from->len) {
        fhp_json *items = (fhp_json *)fhp_alloc(a, from->len * sizeof(fhp_json));
        if (!items) {
            to->len = 0;
            return;
        }
        for (i = 0; i < from->len; i++) copy_into(a, &items[i], &from->items[i]);
        to->items = items;
        if (from->kind == FHP_JSON_OBJECT) {
            fhp_str *names = (fhp_str *)fhp_alloc(a, from->len * sizeof(fhp_str));
            if (!names) {
                to->len = 0;
                return;
            }
            for (i = 0; i < from->len; i++) names[i] = copy_str(a, from->names[i]);
            to->names = names;
        }
    }
}

fhp_jsons fhp_json_copy(fhp_arena *a, fhp_jsons values) {
    fhp_jsons out;
    fhp_json *items;
    size_t i;
    out.items = NULL;
    out.len = 0;
    if (!values.len) return out;
    items = (fhp_json *)fhp_alloc(a, values.len * sizeof(fhp_json));
    if (!items) return out;
    for (i = 0; i < values.len; i++) copy_into(a, &items[i], &values.items[i]);
    out.items = items;
    out.len = values.len;
    return out;
}

/* ----- decimal ----- */

/* .NET's NumberBuffer for a decimal: up to 30 significant digits (leading zeros dropped, trailing ones kept), the
   position of the decimal point (scale) and whether a digit past the 30th was not 0. */
typedef struct numbuf {
    char digits[31];
    int count;
    long long scale;
    int negative;
    int nonzero_tail;
} numbuf;

static void numbuf_digit(numbuf *n, char c, int after_point, int *nonzero) {
    if (c != '0' || *nonzero) {
        if (n->count < 30)
            n->digits[n->count++] = c;
        else if (c != '0')
            n->nonzero_tail = 1;
        if (!after_point) n->scale++;
        *nonzero = 1;
    } else if (after_point) {
        n->scale--;
    }
}

/* Number.TryNumberToDecimal: rounded half to even, with nonzero_tail for the digits not kept. */
static int numbuf_to_decimal(numbuf *n, fhp_decimal *out) {
    const char *p = n->digits;
    long long e = n->scale;
    unsigned c;
    uint64_t low64 = 0;
    uint32_t high = 0;
    n->digits[n->count] = 0;
    c = (unsigned char)*p;
    memset(out, 0, sizeof *out);
    if (c == 0) {
        long long scale = -e;
        out->scale = (uint8_t)(scale < 0 ? 0 : scale > 28 ? 28 : scale);
        return 1;
    }
    if (e > 29) return 0;
    while (e > -28) {
        e--;
        low64 = low64 * 10 + (c - '0');
        c = (unsigned char)*++p;
        if (low64 >= UINT64_MAX / 10) break;
        if (c == 0) {
            while (e > 0) {
                e--;
                low64 *= 10;
                if (low64 >= UINT64_MAX / 10) break;
            }
            break;
        }
    }
    while ((e > 0 || (c != 0 && e > -28)) &&
           (high < UINT32_MAX / 10 ||
            (high == UINT32_MAX / 10 &&
             (low64 < 0x9999999999999999ull || (low64 == 0x9999999999999999ull && c <= '5'))))) {
        uint64_t tmp_low = (uint64_t)(uint32_t)low64 * 10u;
        uint64_t tmp64 = (uint64_t)(uint32_t)(low64 >> 32) * 10u + (tmp_low >> 32);
        low64 = (uint32_t)tmp_low + (tmp64 << 32);
        high = (uint32_t)(tmp64 >> 32) + high * 10;
        if (c != 0) {
            c -= '0';
            low64 += c;
            if (low64 < c) high++;
            c = (unsigned char)*++p;
        }
        e--;
    }
    if (c >= '5') {
        int round = 1;
        if (c == '5' && (low64 & 1) == 0) {
            int zero_tail = !n->nonzero_tail;
            c = (unsigned char)*++p;
            while (c != 0 && zero_tail) {
                zero_tail &= c == '0';
                c = (unsigned char)*++p;
            }
            if (zero_tail) round = 0;
        }
        if (round && ++low64 == 0 && ++high == 0) {
            low64 = 0x999999999999999Aull;
            high = UINT32_MAX / 10;
            e++;
        }
    }
    if (e > 0) return 0;
    if (e <= -29) {
        out->scale = 28;
        return 1;
    }
    out->lo = (uint32_t)low64;
    out->mid = (uint32_t)(low64 >> 32);
    out->hi = high;
    out->scale = (uint8_t)-e;
    out->negative = (uint8_t)n->negative;
    return 1;
}

/* text: [-+]? digits [. digits]?, and with json an exponent [eE [-+]? digits]? (a JSON number checked by the reader).
   json: as JsonElement.TryGetDecimal reads it (Utf8Parser), which differs from decimal.TryParse in one point: it
   counts the digits from the first one that is not a leading zero of the integer part (zeros after the decimal point
   count), and any digit from the 30th on that is not 0 makes the tail nonzero, the 30th included (">=", where
   Number.Parsing has the digits past the 30 kept ones). So a half at the 30th digit is rounded up:
   1.22222222222222222222222222225 gives ...223 as a JSON number and ...222 from decimal.TryParse. */
static int parse_decimal(const char *s, size_t len, int json, fhp_decimal *out) {
    numbuf n;
    size_t i = 0;
    int nonzero = 0, digits = 0, point = 0, counted = 0, utf8_tail = 0;
    memset(&n, 0, sizeof n);
    if (i < len && (s[i] == '-' || s[i] == '+')) n.negative = s[i++] == '-';
    for (; i < len; i++) {
        char c = s[i];
        if (fhp_is_digit((unsigned char)c)) {
            numbuf_digit(&n, c, point, &nonzero);
            digits++;
            if (point || nonzero) {
                counted++;
                if (counted >= 30 && c != '0') utf8_tail = 1;
            }
        } else if (c == '.' && !point) {
            point = 1;
        } else {
            break;
        }
    }
    if (!digits) return 0;
    if (i < len) {
        long long exp = 0;
        int negative = 0, exp_digits = 0;
        if (!json || (s[i] != 'e' && s[i] != 'E')) return 0;
        i++;
        if (i < len && (s[i] == '-' || s[i] == '+')) negative = s[i++] == '-';
        for (; i < len && fhp_is_digit((unsigned char)s[i]); i++) {
            if (exp < 1000000000) exp = exp * 10 + (s[i] - '0');
            exp_digits++;
        }
        if (!exp_digits || i < len) return 0;
        n.scale += negative ? -exp : exp;
    }
    if (json) n.nonzero_tail = utf8_tail;
    if (!nonzero) n.negative = 0; /* .NET writes -0 as 0 */
    return numbuf_to_decimal(&n, out);
}

int fhp_json_decimal(const fhp_json *number, fhp_decimal *out) {
    fhp_decimal d;
    if (!out) out = &d;
    memset(out, 0, sizeof *out);
    if (!number || number->kind != FHP_JSON_NUMBER) return 0;
    return parse_decimal(number->str.ptr, number->str.len, 1, out);
}

int fhp_decimal_parse_plain(fhp_str s, fhp_decimal *out) { return parse_decimal(s.ptr, s.len, 0, out); }

size_t fhp_decimal_format(const fhp_decimal *d, char *buf) {
    char digits[32];
    uint32_t part[3];
    size_t n = 0, len = 0, i;
    int scale = d->scale;
    part[0] = d->hi;
    part[1] = d->mid;
    part[2] = d->lo;
    while (part[0] || part[1] || part[2]) {
        uint64_t rem = 0;
        for (i = 0; i < 3; i++) {
            uint64_t cur = (rem << 32) | part[i];
            part[i] = (uint32_t)(cur / 10);
            rem = cur % 10;
        }
        digits[n++] = (char)('0' + rem);
    }
    if (n == 0) {
        buf[len++] = '0';
        if (scale > 0) {
            buf[len++] = '.';
            for (i = 0; i < (size_t)scale; i++) buf[len++] = '0';
        }
        buf[len] = 0;
        return len;
    }
    if (d->negative) buf[len++] = '-';
    if ((int)n <= scale) {
        buf[len++] = '0';
        buf[len++] = '.';
        for (i = 0; i < (size_t)(scale - (int)n); i++) buf[len++] = '0';
        while (n) buf[len++] = digits[--n];
    } else {
        while (n) {
            if ((int)n == scale) buf[len++] = '.';
            buf[len++] = digits[--n];
        }
    }
    buf[len] = 0;
    return len;
}

double fhp_decimal_to_double(const fhp_decimal *d) {
    double v = ((double)d->hi * 4294967296.0 + (double)d->mid) * 4294967296.0 + (double)d->lo;
    static const double tens[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,
                                  1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19,
                                  1e20, 1e21, 1e22, 1e23, 1e24, 1e25, 1e26, 1e27, 1e28};
    v /= tens[d->scale <= 28 ? d->scale : 28];
    return d->negative ? -v : v;
}
