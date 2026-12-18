/* JSON-LD: the <script type="application/ld+json"> blocks of a page read into schema.org items, as JsonLd() of
 * z3l.FastHtmlParser reads them (Core/JsonLd/JsonLdReader.cs, StructuredItem.cs, StructuredData.cs). A block is read
 * as it is first; when that fails, the mistakes sites make are put right and it is read again. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>

#define MAX_ARRAY_DEPTH 8 /* arrays opened into items */
#define MAX_WALK_DEPTH 64 /* FindAll / FindById */

#define LIT(s) fhp_s(s, sizeof(s) - 1)

typedef struct id_entry {
    fhp_str id;
    const fhp_json *element;
    size_t top; /* the item at the top it is in */
    size_t seq; /* the order of the walk */
} id_entry;

/* ----- strings ----- */

/* .NET OrdinalIgnoreCase: the simple upper case per char, never from another char to an ASCII one ("ı", "ſ" and "K"
   (Kelvin) equal none of "i", "s", "k"; checked with .NET 10 and 11). */
static uint32_t folded_at(const char *s, size_t n, size_t *i) {
    unsigned char c = (unsigned char)s[*i];
    size_t size;
    uint32_t cp;
    if (c < 0x80) {
        (*i)++;
        return fhp_upper_ascii(c);
    }
    cp = fhp_utf8_decode(s + *i, n - *i, &size);
    *i += size;
    return fhp_upper_simple(cp);
}

static int same_ignore_case(fhp_str a, fhp_str b) {
    size_t i = 0, j = 0;
    while (i < a.len && j < b.len) {
        unsigned char x = (unsigned char)a.ptr[i], y = (unsigned char)b.ptr[j];
        if (x < 0x80 && y < 0x80) {
            if (fhp_lower_ascii(x) != fhp_lower_ascii(y)) return 0;
            i++;
            j++;
        } else if (folded_at(a.ptr, a.len, &i) != folded_at(b.ptr, b.len, &j)) {
            return 0;
        }
    }
    return i == a.len && j == b.len;
}

static int starts_with_ascii_fold(fhp_str s, fhp_str prefix) {
    return s.len >= prefix.len && fhp_eq_ignore_ascii_case(s.ptr, prefix.ptr, prefix.len);
}

/* The type without the schema.org prefix: "https://schema.org/Product" gives "Product". */
static fhp_str short_type(fhp_str type) {
    static const fhp_str prefixes[] = {{"https://schema.org/", 19}, {"http://schema.org/", 18},
                                       {"https://www.schema.org/", 23}, {"http://www.schema.org/", 22},
                                       {"schema:", 7}};
    size_t i;
    type = fhp_trim(type);
    for (i = 0; i < sizeof prefixes / sizeof prefixes[0]; i++) {
        if (starts_with_ascii_fold(type, prefixes[i])) return fhp_s(type.ptr + prefixes[i].len, type.len - prefixes[i].len);
    }
    return type;
}

static int contains(fhp_str s, const char *sub, size_t n) { return fhp_index(s.ptr, s.len, sub, n) >= 0; }

/* ----- the reader ----- */

/* "application/ld+json", in any case, with spaces or with parameters after a ';'. */
static int is_jsonld_type(fhp_str type) {
    const char *semicolon;
    if (type.len == 0) return 0;
    semicolon = (const char *)memchr(type.ptr, ';', type.len);
    if (semicolon) type.len = (size_t)(semicolon - type.ptr);
    type = fhp_trim(type);
    return type.len == 19 && fhp_eq_ignore_ascii_case(type.ptr, "application/ld+json", 19);
}

/* The block without what wraps the JSON: spaces, <!-- -->, CDATA, a trailing ';' or ','. */
static fhp_str clean(fhp_str text) {
    for (;;) {
        size_t length = text.len;
        text = fhp_trim(text);
        if (fhp_starts_with(text, LIT("<!--"))) text = fhp_s(text.ptr + 4, text.len - 4);
        if (fhp_ends_with(text, LIT("-->"))) text.len -= 3;
        if (fhp_starts_with(text, LIT("<![CDATA["))) text = fhp_s(text.ptr + 9, text.len - 9);
        if (fhp_ends_with(text, LIT("]]>"))) text.len -= 3;
        /* "//<![CDATA[" and "//]]>" are comments, which the reader skips */
        while (text.len) {
            char c = text.ptr[text.len - 1];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != ';' && c != ',') break;
            text.len--;
        }
        text = fhp_s(text.ptr, text.len);
        if (text.len == length) return text;
    }
}

/* The text with what breaks JSON inside strings put right: control chars (a line break, a tab) escaped, \' made a
   plain quote, a backslash before a char that is no escape made a backslash of its own. *changed = 0 when there was
   nothing to change. */
static fhp_str repair(fhp_arena *a, fhp_str text, int *changed) {
    static const char hex[] = "0123456789abcdef";
    fhp_buf b;
    size_t i;
    int in_string = 0;
    *changed = 0;
    fhp_buf_init(&b, a, text.len + 16);
    for (i = 0; i < text.len; i++) {
        unsigned char c = (unsigned char)text.ptr[i];
        if (!in_string) {
            if (c == '"') in_string = 1;
            fhp_buf_addc(&b, (char)c);
            continue;
        }
        if (c == '"') {
            in_string = 0;
            fhp_buf_addc(&b, '"');
        } else if (c == '\\') {
            char next = i + 1 < text.len ? text.ptr[i + 1] : 0;
            if (next == '"' || next == '\\' || next == '/' || next == 'b' || next == 'f' || next == 'n' ||
                next == 'r' || next == 't') {
                fhp_buf_addc(&b, '\\');
                fhp_buf_addc(&b, next);
                i++;
            } else if (next == 'u' && i + 5 < text.len && fhp_is_hex((unsigned char)text.ptr[i + 2]) &&
                       fhp_is_hex((unsigned char)text.ptr[i + 3]) && fhp_is_hex((unsigned char)text.ptr[i + 4]) &&
                       fhp_is_hex((unsigned char)text.ptr[i + 5])) {
                fhp_buf_add(&b, text.ptr + i, 6);
                i += 5;
            } else if (next == '\'') {
                fhp_buf_addc(&b, '\'');
                i++;
                *changed = 1;
            } else {
                fhp_buf_add(&b, "\\\\", 2);
                *changed = 1;
            }
        } else if (c < ' ') {
            if (c == '\n') {
                fhp_buf_add(&b, "\\n", 2);
            } else if (c == '\r') {
                fhp_buf_add(&b, "\\r", 2);
            } else if (c == '\t') {
                fhp_buf_add(&b, "\\t", 2);
            } else {
                char u[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
                fhp_buf_add(&b, u, 6);
            }
            *changed = 1;
        } else {
            fhp_buf_addc(&b, (char)c);
        }
    }
    return fhp_buf_str(&b);
}

static fhp_str error_message(fhp_arena *a, const char *what, size_t at) {
    char msg[128];
    int n = snprintf(msg, sizeof msg, "%s at byte %u of the block", what, (unsigned)at);
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof msg) n = (int)sizeof msg - 1;
    return fhp_s(fhp_strndup(a, msg, (size_t)n), (size_t)n);
}

/* The values of the block (in a); when it cannot be read, those read before the mistake, -1 and the message. */
static int read_values(fhp_arena *a, fhp_str text, int decoded, fhp_jsons *out, fhp_str *message) {
    fhp_arena *tmp = fhp_scratch();
    fhp_mark in_a = fhp_arena_mark(a), in_tmp;
    fhp_jsons first, partial, attempt;
    const char *error;
    size_t error_at;
    int partial_in_a = 1, changed;
    char *copy;
    fhp_str repaired;

    out->items = NULL;
    out->len = 0;
    if (text.len == 0) return 0;
    copy = fhp_strndup(a, text.ptr, text.len);
    if (!copy) return -1;
    if (fhp_json_read(copy, text.len, a, &first, &error, &error_at) == 0) {
        *out = first;
        return 0;
    }
    *message = error_message(a, error, error_at);
    partial = first;
    in_tmp = fhp_arena_mark(tmp);

    /* raw line breaks and tabs in strings, \' and other escapes JSON does not have */
    repaired = repair(tmp, text, &changed);
    if (changed) {
        if (fhp_json_read(repaired.ptr, repaired.len, tmp, &attempt, NULL, NULL) == 0) goto read_in_tmp;
        if (attempt.len > partial.len) {
            partial = attempt;
            partial_in_a = 0;
        }
    }

    /* {...},{...}: objects with commas between them, as if in an array */
    if (text.ptr[0] == '{') {
        fhp_str inner = changed ? repaired : text;
        fhp_buf b;
        fhp_buf_init(&b, tmp, inner.len + 2);
        fhp_buf_addc(&b, '[');
        fhp_buf_adds(&b, inner);
        fhp_buf_addc(&b, ']');
        if (fhp_json_read(b.p, b.len, tmp, &attempt, NULL, NULL) == 0) goto read_in_tmp;
    }

    /* the whole block escaped as HTML: {&quot;@type&quot;:&quot;Product&quot;} */
    if (!decoded && partial.len == 0 && (contains(text, "&quot;", 6) || contains(text, "&#34;", 5))) {
        fhp_str unused;
        fhp_jsons fourth;
        if (read_values(a, clean(fhp_decode(tmp, text, 0)), 1, &fourth, &unused) == 0) {
            fhp_arena_release(tmp, in_tmp);
            *out = fourth;
            *message = FHP_EMPTY;
            return 0;
        }
        if (fourth.len > 0) {
            partial = fourth;
            partial_in_a = 1;
        }
    }
    *out = partial_in_a ? partial : fhp_json_copy(a, partial);
    fhp_arena_release(tmp, in_tmp);
    return -1;

read_in_tmp:
    fhp_arena_release(a, in_a); /* the first attempt and its message */
    *out = fhp_json_copy(a, attempt);
    *message = FHP_EMPTY;
    fhp_arena_release(tmp, in_tmp);
    return 0;
}

/* ----- items ----- */

static int is_reference(const fhp_json *v) {
    size_t i;
    if (v->kind != FHP_JSON_OBJECT || v->len == 0) return 0;
    for (i = 0; i < v->len; i++) {
        if (!fhp_str_eq(v->names[i], LIT("@id"))) return 0;
    }
    return 1;
}

/* The "@id" when it is a string that is not blank, trimmed; "" otherwise. */
static fhp_str id_of(const fhp_json *v) {
    const fhp_json *id = fhp_json_get_s(v, LIT("@id"));
    if (!id || id->kind != FHP_JSON_STRING) return FHP_EMPTY;
    return fhp_trim(id->str);
}

static fhp_strs types_of(fhp_arena *a, const fhp_json *v) {
    fhp_strs out;
    const fhp_json *type = fhp_json_get_s(v, LIT("@type"));
    out.items = NULL;
    out.len = 0;
    if (!type) return out;
    if (type->kind == FHP_JSON_STRING) {
        fhp_str t = short_type(type->str);
        if (type->str.len && t.len) {
            fhp_str *one = (fhp_str *)fhp_alloc(a, sizeof(fhp_str));
            if (one) {
                *one = t;
                out.items = one;
                out.len = 1;
            }
        }
    } else if (type->kind == FHP_JSON_ARRAY && type->len) {
        fhp_str *list = (fhp_str *)fhp_alloc(a, type->len * sizeof(fhp_str));
        size_t i;
        if (!list) return out;
        for (i = 0; i < type->len; i++) {
            const fhp_json *t = &type->items[i];
            if (t->kind == FHP_JSON_STRING && t->str.len) {
                fhp_str s = short_type(t->str);
                if (s.len) list[out.len++] = s;
            }
        }
        out.items = list;
    }
    return out;
}

static void item_init(fhp_item *it, fhp_arena *a, const fhp_json *value, size_t position,
                      const fhp_structured_data *data) {
    it->value = value;
    it->types = types_of(a, value);
    it->id = id_of(value);
    it->position = position;
    it->source = FHP_SOURCE_JSONLD;
    it->data = data;
}

static const fhp_item *nested(fhp_arena *a, const fhp_item *owner, const fhp_json *value) {
    fhp_item *it = (fhp_item *)fhp_alloc(a, sizeof(fhp_item));
    if (it) item_init(it, a, value, owner->position, owner->data);
    return it;
}

/* Whether the object has the type (given short); compared without the prefix and the case. */
static int has_type(const fhp_json *v, fhp_str type) {
    const fhp_json *types = fhp_json_get_s(v, LIT("@type"));
    size_t i;
    if (!types) return 0;
    if (types->kind == FHP_JSON_STRING) return same_ignore_case(short_type(types->str), type);
    if (types->kind != FHP_JSON_ARRAY) return 0;
    for (i = 0; i < types->len; i++) {
        if (types->items[i].kind == FHP_JSON_STRING && same_ignore_case(short_type(types->items[i].str), type))
            return 1;
    }
    return 0;
}

/* "@graph" was opened into items of its own; "@context" holds no items */
static int skipped(fhp_str name) { return fhp_str_eq(name, LIT("@context")) || fhp_str_eq(name, LIT("@graph")); }

/* A growable list in an arena. */
typedef struct list {
    void *p;
    size_t len, cap, size;
    fhp_arena *a;
} list;

static void *list_add(list *l) {
    if (l->len == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 8;
        void *p = fhp_realloc(l->a, l->p, l->cap * l->size, cap * l->size);
        if (!p) return NULL;
        l->p = p;
        l->cap = cap;
    }
    return (char *)l->p + l->size * l->len++;
}

static void list_init(list *l, fhp_arena *a, size_t size) {
    l->p = NULL;
    l->len = l->cap = 0;
    l->size = size;
    l->a = a;
}

/* The items of a value: an object (or the items of its "@graph"), the objects of an array. */
static void add_items(list *items, const fhp_json *value, size_t position, int depth) {
    size_t i;
    const fhp_json *graph;
    if (value->kind == FHP_JSON_ARRAY) {
        if (depth >= MAX_ARRAY_DEPTH) return;
        for (i = 0; i < value->len; i++) add_items(items, &value->items[i], position, depth + 1);
        return;
    }
    if (value->kind != FHP_JSON_OBJECT) return;
    graph = fhp_json_get_s(value, LIT("@graph"));
    if (graph) {
        /* the object itself only when it is an item too: {"@context":...,"@graph":[...]} is not */
        if (fhp_json_get_s(value, LIT("@type"))) {
            fhp_item *it = (fhp_item *)list_add(items);
            if (it) {
                it->value = value;
                it->position = position;
            }
        }
        if (depth < MAX_ARRAY_DEPTH) add_items(items, graph, position, depth + 1);
        return;
    }
    for (i = 0; i < value->len; i++) {
        if (!fhp_str_eq(value->names[i], LIT("@context"))) {
            fhp_item *it = (fhp_item *)list_add(items);
            if (it) {
                it->value = value;
                it->position = position;
            }
            return;
        }
    }
}

static void index_ids(list *ids, const fhp_json *v, size_t top, int depth) {
    size_t i;
    if (depth > MAX_WALK_DEPTH) return;
    if (v->kind == FHP_JSON_ARRAY) {
        for (i = 0; i < v->len; i++) index_ids(ids, &v->items[i], top, depth + 1);
        return;
    }
    if (v->kind != FHP_JSON_OBJECT) return;
    {
        fhp_str id = id_of(v);
        if (id.len && !is_reference(v)) {
            id_entry *e = (id_entry *)list_add(ids);
            if (e) {
                e->id = id;
                e->element = v;
                e->top = top;
                e->seq = ids->len - 1;
            }
        }
    }
    for (i = 0; i < v->len; i++) {
        if (!skipped(v->names[i])) index_ids(ids, &v->items[i], top, depth + 1);
    }
}

static int compare_ids(const void *x, const void *y) {
    const id_entry *a = (const id_entry *)x, *b = (const id_entry *)y;
    size_t n = a->id.len < b->id.len ? a->id.len : b->id.len;
    int c = n ? memcmp(a->id.ptr, b->id.ptr, n) : 0;
    if (c) return c;
    if (a->id.len != b->id.len) return a->id.len < b->id.len ? -1 : 1;
    return a->seq < b->seq ? -1 : a->seq > b->seq ? 1 : 0;
}

static const fhp_structured_data empty_data = {{NULL, 0}, NULL, 0, NULL, NULL, NULL, 0};

const fhp_structured_data *fhp_jsonld(const fhp_doc *doc, fhp_arena *a) {
    fhp_arena *tmp;
    fhp_mark m;
    list items, errors, ids;
    fhp_structured_data *data;
    size_t i;
    if (!doc) return &empty_data;
    a = fhp_result_arena(doc, a);
    if (!a) return NULL;
    data = (fhp_structured_data *)fhp_alloc(a, sizeof *data);
    if (!data) return NULL;
    memset(data, 0, sizeof *data);
    data->arena = a;
    if (doc->base && doc->url.len) {
        fhp_str url = fhp_s(fhp_strndup(a, doc->url.ptr, doc->url.len), doc->url.len);
        data->base = fhp_absolute_url(a, url);
    }
    tmp = fhp_scratch();
    m = fhp_arena_mark(tmp);
    list_init(&items, tmp, sizeof(fhp_item));
    list_init(&errors, tmp, sizeof(fhp_structured_error));

    for (i = 0; i < doc->count; i++) {
        const fhp_nodedata *nd = &doc->nodes[i];
        fhp_str text, message = FHP_EMPTY;
        fhp_jsons values;
        size_t k;
        int status;
        if (nd->key != KEY(FHP_TAG_SCRIPT) || nd->inner_start <= 0 || nd->inner_end < nd->inner_start) continue;
        {
            fhp_mark t = fhp_arena_mark(tmp);
            int yes = is_jsonld_type(fhp_attr(doc, (fhp_node)i, "type", tmp));
            fhp_arena_release(tmp, t); /* nothing else was allocated in tmp after the lists grew */
            if (!yes) continue;
        }
        text = clean(fhp_src_slice(doc, (size_t)nd->inner_start, (size_t)nd->inner_end + 1));
        if (text.len == 0) continue;
        status = read_values(a, text, 0, &values, &message);
        if (status) {
            fhp_structured_error *e = (fhp_structured_error *)list_add(&errors);
            if (e) {
                e->position = (size_t)nd->start;
                e->source = FHP_SOURCE_JSONLD;
                e->message = message;
            }
        }
        for (k = 0; k < values.len; k++) add_items(&items, &values.items[k], (size_t)nd->start, 0);
    }

    if (items.len) {
        fhp_item *list_items = (fhp_item *)fhp_alloc(a, items.len * sizeof(fhp_item));
        if (list_items) {
            for (i = 0; i < items.len; i++) {
                const fhp_item *it = (const fhp_item *)items.p + i;
                item_init(&list_items[i], a, it->value, it->position, data);
            }
            data->items.items = list_items;
            data->items.len = items.len;
        }
    }
    if (errors.len) {
        fhp_structured_error *list_errors = (fhp_structured_error *)fhp_alloc(a, errors.len * sizeof *list_errors);
        if (list_errors) {
            memcpy(list_errors, errors.p, errors.len * sizeof *list_errors);
            data->errors = list_errors;
            data->error_count = errors.len;
        }
    }

    /* the index of the ids, for fhp_structured_find_by_id and the references */
    list_init(&ids, tmp, sizeof(id_entry));
    for (i = 0; i < data->items.len; i++) index_ids(&ids, data->items.items[i].value, i, 0);
    if (ids.len) {
        id_entry *sorted = (id_entry *)fhp_alloc(a, ids.len * sizeof(id_entry));
        if (sorted) {
            size_t n = 0;
            memcpy(sorted, ids.p, ids.len * sizeof(id_entry));
            qsort(sorted, ids.len, sizeof(id_entry), compare_ids);
            for (i = 0; i < ids.len; i++) { /* the first of an id */
                if (n == 0 || !fhp_str_eq(sorted[n - 1].id, sorted[i].id)) sorted[n++] = sorted[i];
            }
            data->ids = sorted;
            data->id_count = n;
        }
    }
    fhp_arena_release(tmp, m);
    return data;
}

static fhp_arena *arena_of(const fhp_structured_data *data, fhp_arena *a) {
    if (a) return a;
    return data ? data->arena : NULL;
}

static const fhp_item *find_by_id(const fhp_structured_data *data, fhp_str id, fhp_arena *a) {
    size_t lo = 0, hi;
    const id_entry *ids;
    if (!data || !data->id_count) return NULL;
    ids = (const id_entry *)data->ids;
    hi = data->id_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const id_entry *e = &ids[mid];
        size_t n = e->id.len < id.len ? e->id.len : id.len;
        int c = n ? memcmp(e->id.ptr, id.ptr, n) : 0;
        if (c == 0) c = e->id.len < id.len ? -1 : e->id.len > id.len ? 1 : 0;
        if (c == 0) {
            const fhp_item *top = &data->items.items[e->top];
            if (top->value == e->element) return top;
            a = arena_of(data, a);
            return a ? nested(a, top, e->element) : NULL;
        }
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return NULL;
}

const fhp_item *fhp_structured_find_by_id(const fhp_structured_data *data, const char *id, fhp_arena *a) {
    if (!id) return NULL;
    return find_by_id(data, fhp_cs(id), a);
}

static void walk_type(list *found, const fhp_json *v, const fhp_item *top, int depth, fhp_str type) {
    size_t i;
    if (depth > MAX_WALK_DEPTH) return;
    if (v->kind == FHP_JSON_ARRAY) {
        for (i = 0; i < v->len; i++) walk_type(found, &v->items[i], top, depth + 1, type);
        return;
    }
    if (v->kind != FHP_JSON_OBJECT) return;
    if (has_type(v, type)) {
        fhp_item *it = (fhp_item *)list_add(found);
        if (it) {
            if (depth == 0)
                *it = *top;
            else
                item_init(it, found->a, v, top->position, top->data);
        }
    }
    for (i = 0; i < v->len; i++) {
        if (!skipped(v->names[i])) walk_type(found, &v->items[i], top, depth + 1, type);
    }
}

fhp_items fhp_structured_find_all(const fhp_structured_data *data, const char *type, fhp_arena *a) {
    fhp_items out;
    list found;
    fhp_str t;
    size_t i;
    out.items = NULL;
    out.len = 0;
    a = arena_of(data, a);
    if (!data || !type || !a) return out;
    t = short_type(fhp_cs(type));
    list_init(&found, a, sizeof(fhp_item));
    for (i = 0; i < data->items.len; i++) walk_type(&found, data->items.items[i].value, &data->items.items[i], 0, t);
    out.items = (const fhp_item *)found.p;
    out.len = found.len;
    return out;
}

const fhp_item *fhp_structured_find(const fhp_structured_data *data, const char *type, fhp_arena *a) {
    fhp_items all = fhp_structured_find_all(data, type, a);
    size_t i;
    if (!data || !all.len) return NULL;
    /* the item itself when it is one at the top, so that it compares equal */
    for (i = 0; i < data->items.len; i++) {
        if (data->items.items[i].value == all.items[0].value) return &data->items.items[i];
    }
    return &all.items[0];
}

/* ----- the getters ----- */

static const fhp_json *get(const fhp_item *item, const char *property) {
    if (!item || !item->value || !property) return NULL;
    return fhp_json_get_s(item->value, fhp_cs(property));
}

int fhp_item_is(const fhp_item *item, const char *type) {
    fhp_str t;
    size_t i;
    if (!item || !type) return 0;
    t = short_type(fhp_cs(type));
    for (i = 0; i < item->types.len; i++) {
        if (same_ignore_case(item->types.items[i], t)) return 1;
    }
    return 0;
}

int fhp_item_has(const fhp_item *item, const char *property) { return get(item, property) != NULL; }

/* The value as text; "" for none (null, empty, an item). */
static fhp_str text_of(fhp_arena *a, const fhp_json *v) {
    size_t i;
    switch (v->kind) {
    case FHP_JSON_STRING: {
        fhp_str s = v->str;
        if (s.len == 0) return FHP_EMPTY;
        if (memchr(s.ptr, '&', s.len)) s = fhp_decode(a, s, 0);
        return fhp_trim(s);
    }
    case FHP_JSON_NUMBER: return v->str;
    case FHP_JSON_TRUE: return LIT("true");
    case FHP_JSON_FALSE: return LIT("false");
    case FHP_JSON_ARRAY:
        for (i = 0; i < v->len; i++) {
            fhp_str first = text_of(a, &v->items[i]);
            if (first.len) return first;
        }
        return FHP_EMPTY;
    case FHP_JSON_OBJECT: {
        const fhp_json *inner = fhp_json_get_s(v, LIT("@value"));
        return inner && inner->kind != FHP_JSON_OBJECT ? text_of(a, inner) : FHP_EMPTY;
    }
    default: return FHP_EMPTY;
    }
}

fhp_str fhp_item_string(const fhp_item *item, const char *property, fhp_arena *a) {
    const fhp_json *v = get(item, property);
    a = arena_of(item ? item->data : NULL, a);
    if (!v || !a) return FHP_EMPTY;
    return text_of(a, v);
}

static fhp_strs strs_of(list *l) {
    fhp_strs out;
    out.items = (const fhp_str *)l->p;
    out.len = l->len;
    return out;
}

fhp_strs fhp_item_strings(const fhp_item *item, const char *property, fhp_arena *a) {
    const fhp_json *v = get(item, property);
    list l;
    a = arena_of(item ? item->data : NULL, a);
    list_init(&l, a, sizeof(fhp_str));
    if (!v || !a) return strs_of(&l);
    if (v->kind != FHP_JSON_ARRAY) {
        fhp_str one = text_of(a, v);
        fhp_str *slot;
        if (one.len && (slot = (fhp_str *)list_add(&l)) != NULL) *slot = one;
    } else {
        size_t i;
        for (i = 0; i < v->len; i++) {
            fhp_str s = text_of(a, &v->items[i]);
            fhp_str *slot;
            if (s.len && (slot = (fhp_str *)list_add(&l)) != NULL) *slot = s;
        }
    }
    return strs_of(&l);
}

/* "1990", "1 990,50", "1,990.50", "1.990,50", "-5": the separator that comes last is the decimal one. */
static int parse_number(fhp_arena *a, fhp_str text, fhp_decimal *out) {
    char *buffer;
    size_t i = 0, length = 0, written = 0;
    int dots = 0, commas = 0;
    ptrdiff_t last_dot = -1, last_comma = -1, point;
    if (text.len == 0) return 0;
    buffer = (char *)fhp_alloc(a, text.len);
    if (!buffer) return 0;
    while (i < text.len) {
        unsigned char c = (unsigned char)text.ptr[i];
        size_t size = 1;
        uint32_t cp = c;
        if (c >= 0x80) cp = fhp_utf8_decode(text.ptr + i, text.len - i, &size);
        i += size;
        if (fhp_is_white_space(cp) || cp == '\'' || cp == 0x2019) continue; /* 1 990, 1'990, U+00A0, U+202F */
        if (cp == '.') {
            dots++;
            last_dot = (ptrdiff_t)length;
        } else if (cp == ',') {
            commas++;
            last_comma = (ptrdiff_t)length;
        } else if (!(cp >= '0' && cp <= '9') && !(length == 0 && (cp == '-' || cp == '+'))) {
            return 0;
        }
        buffer[length++] = (char)cp;
    }
    if (dots > 0 && commas > 0)
        point = last_dot > last_comma ? last_dot : last_comma;
    else if (commas == 1)
        point = (ptrdiff_t)length - last_comma - 1 == 3 ? -1 : last_comma; /* "1,990" is a thousand */
    else if (dots == 1)
        point = last_dot;
    else
        point = -1; /* "1,000,000", "1.000.000" */
    for (i = 0; i < length; i++) {
        char c = buffer[i];
        if (c == '.' || c == ',') {
            if ((ptrdiff_t)i != point) continue;
            c = '.';
        }
        buffer[written++] = c;
    }
    return fhp_decimal_parse_plain(fhp_s(buffer, written), out);
}

static int number_of(fhp_arena *a, const fhp_json *v, fhp_decimal *out) {
    size_t i;
    switch (v->kind) {
    case FHP_JSON_NUMBER: return fhp_json_decimal(v, out);
    case FHP_JSON_STRING: return parse_number(a, text_of(a, v), out);
    case FHP_JSON_ARRAY:
        for (i = 0; i < v->len; i++) {
            if (number_of(a, &v->items[i], out)) return 1;
        }
        return 0;
    case FHP_JSON_OBJECT: {
        const fhp_json *inner = fhp_json_get_s(v, LIT("@value"));
        return inner && inner->kind != FHP_JSON_OBJECT ? number_of(a, inner, out) : 0;
    }
    default: return 0;
    }
}

int fhp_item_decimal(const fhp_item *item, const char *property, fhp_decimal *out) {
    const fhp_json *v = get(item, property);
    fhp_decimal unused;
    fhp_arena *tmp;
    fhp_mark m;
    int found;
    if (!out) out = &unused;
    memset(out, 0, sizeof *out);
    if (!v) return 0;
    tmp = fhp_scratch();
    m = fhp_arena_mark(tmp);
    found = number_of(tmp, v, out);
    fhp_arena_release(tmp, m);
    if (!found) memset(out, 0, sizeof *out);
    return found;
}

/* The address of an object: of the item a reference points to; its "url", "contentUrl" or "@id". */
static fhp_str object_url(fhp_arena *a, const fhp_item *item, const fhp_json *v) {
    static const fhp_str names[] = {{"url", 3}, {"contentUrl", 10}, {"@id", 3}};
    size_t i;
    if (is_reference(v)) {
        fhp_str id = id_of(v);
        const fhp_item *target = id.len ? find_by_id(item->data, id, a) : NULL;
        if (target) v = target->value;
    }
    for (i = 0; i < 3; i++) {
        const fhp_json *inner = fhp_json_get_s(v, names[i]);
        if (inner) {
            fhp_str found = text_of(a, inner);
            if (found.len) return found;
        }
    }
    return FHP_EMPTY;
}

static fhp_str resolve(fhp_arena *a, const fhp_item *item, fhp_str url) {
    const fhp_url *base = item->data ? (const fhp_url *)item->data->base : NULL;
    if (!base || url.len == 0) return url;
    return fhp_resolve_link(a, url, base);
}

static fhp_str url_of(fhp_arena *a, const fhp_item *item, const fhp_json *v) {
    fhp_str url = FHP_EMPTY;
    size_t i;
    if (v->kind == FHP_JSON_STRING) {
        url = text_of(a, v);
    } else if (v->kind == FHP_JSON_OBJECT) {
        url = object_url(a, item, v);
    } else if (v->kind == FHP_JSON_ARRAY) {
        for (i = 0; i < v->len && !url.len; i++) {
            const fhp_json *x = &v->items[i];
            if (x->kind == FHP_JSON_STRING)
                url = text_of(a, x);
            else if (x->kind == FHP_JSON_OBJECT)
                url = object_url(a, item, x);
        }
    }
    return resolve(a, item, url);
}

fhp_str fhp_item_url(const fhp_item *item, const char *property, fhp_arena *a) {
    const fhp_json *v = get(item, property);
    a = arena_of(item ? item->data : NULL, a);
    if (!v || !a) return FHP_EMPTY;
    return url_of(a, item, v);
}

fhp_strs fhp_item_urls(const fhp_item *item, const char *property, fhp_arena *a) {
    const fhp_json *v = get(item, property);
    list l;
    a = arena_of(item ? item->data : NULL, a);
    list_init(&l, a, sizeof(fhp_str));
    if (!v || !a) return strs_of(&l);
    if (v->kind != FHP_JSON_ARRAY) {
        fhp_str one = url_of(a, item, v);
        fhp_str *slot;
        if (one.len && (slot = (fhp_str *)list_add(&l)) != NULL) *slot = one;
    } else {
        size_t i;
        for (i = 0; i < v->len; i++) {
            fhp_str s = url_of(a, item, &v->items[i]);
            fhp_str *slot;
            if (s.len && (slot = (fhp_str *)list_add(&l)) != NULL) *slot = s;
        }
    }
    return strs_of(&l);
}

/* An object as an item: the item a reference points to when the page has it. */
static int item_of(fhp_arena *a, const fhp_item *owner, const fhp_json *v, fhp_item *out) {
    if (is_reference(v)) {
        fhp_str id = id_of(v);
        const fhp_item *target = id.len ? find_by_id(owner->data, id, a) : NULL;
        if (target) {
            *out = *target;
            return 1;
        }
    }
    item_init(out, a, v, owner->position, owner->data);
    return 1;
}

fhp_items fhp_item_items(const fhp_item *item, const char *property, fhp_arena *a) {
    const fhp_json *v = get(item, property);
    fhp_items out;
    list l;
    out.items = NULL;
    out.len = 0;
    a = arena_of(item ? item->data : NULL, a);
    if (!v || !a) return out;
    list_init(&l, a, sizeof(fhp_item));
    if (v->kind == FHP_JSON_OBJECT) {
        fhp_item *slot = (fhp_item *)list_add(&l);
        if (slot) item_of(a, item, v, slot);
    } else if (v->kind == FHP_JSON_ARRAY) {
        size_t i;
        for (i = 0; i < v->len; i++) {
            fhp_item *slot;
            if (v->items[i].kind != FHP_JSON_OBJECT) continue;
            slot = (fhp_item *)list_add(&l);
            if (slot) item_of(a, item, &v->items[i], slot);
        }
    }
    out.items = (const fhp_item *)l.p;
    out.len = l.len;
    return out;
}

const fhp_item *fhp_item_item(const fhp_item *item, const char *property, fhp_arena *a) {
    fhp_items all = fhp_item_items(item, property, a);
    return all.len ? &all.items[0] : NULL;
}
