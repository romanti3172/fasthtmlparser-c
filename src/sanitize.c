/* Sanitize: the allowed part of a document written anew, in one pass over the tag list (SanitizerWriter.cs and
 * SanitizerPolicy.cs of z3l.FastHtmlParser).
 *
 * Nothing of the input is copied as it is: a kept tag is written by its lower-case name with its kept attributes in
 * double quotes (their values decoded, checked and escaped), every text is decoded and escaped, comments and what is
 * left of markup in the text (end tags, a tag cut off) are dropped, and every element that is opened is closed where
 * the parser ended it. A browser therefore reads the result as it was written, whatever the parser made of the input:
 * the result has only allowed tags, and no text in it can start markup. */
#include <limits.h>
#include <setjmp.h>
#include <stdlib.h>

#include "internal.h"

/* ----- the option sets ----- */

static const char *const default_tags[] = {
    "a", "abbr", "acronym", "address", "area", "article", "aside", "b", "bdi", "bdo", "big", "blockquote", "br",
    "caption", "center", "cite", "code", "col", "colgroup", "data", "dd", "del", "details", "dfn", "dir", "div",
    "dl", "dt", "em", "figcaption", "figure", "font", "footer", "h1", "h2", "h3", "h4", "h5", "h6", "header",
    "hgroup", "hr", "i", "img", "ins", "kbd", "li", "main", "map", "mark", "menu", "nav", "ol", "p", "picture",
    "pre", "q", "rp", "rt", "ruby", "s", "samp", "section", "small", "source", "span", "strike", "strong", "sub",
    "summary", "sup", "table", "tbody", "td", "tfoot", "th", "thead", "time", "tr", "tt", "u", "ul", "var", "wbr",
};

static const char *const default_attributes[] = {
    "abbr", "align", "alt", "axis", "bgcolor", "border", "cellpadding", "cellspacing", "cite", "class", "clear",
    "color", "cols", "colspan", "compact", "coords", "datetime", "dir", "face", "headers", "height", "href",
    "hreflang", "hspace", "id", "lang", "nowrap", "open", "rel", "rev", "reversed", "rowspan", "rules", "scope",
    "shape", "size", "sizes", "span", "src", "srcset", "start", "style", "summary", "target", "title", "type",
    "usemap", "valign", "value", "vspace", "width",
};

static const char *const default_url_attributes[] = {
    "action", "background", "cite", "data", "formaction", "href", "icon", "longdesc", "manifest", "ping",
    "poster", "profile", "src", "srcset", "usemap", "xlink:href",
};

static const char *const default_schemes[] = {"http", "https", "mailto", "tel"};

static const char *const default_css_properties[] = {
    "background-color", "border", "border-bottom", "border-bottom-color", "border-bottom-style",
    "border-bottom-width", "border-collapse", "border-color", "border-left", "border-left-color",
    "border-left-style", "border-left-width", "border-radius", "border-right", "border-right-color",
    "border-right-style", "border-right-width", "border-spacing", "border-style", "border-top", "border-top-color",
    "border-top-style", "border-top-width", "border-width", "caption-side", "clear", "color", "direction",
    "display", "float", "font", "font-family", "font-size", "font-style", "font-variant", "font-weight", "height",
    "letter-spacing", "line-height", "list-style-position", "list-style-type", "margin", "margin-bottom",
    "margin-left", "margin-right", "margin-top", "max-height", "max-width", "min-height", "min-width", "padding",
    "padding-bottom", "padding-left", "padding-right", "padding-top", "table-layout", "text-align",
    "text-decoration", "text-indent", "text-transform", "unicode-bidi", "vertical-align", "white-space", "width",
    "word-break", "word-spacing", "word-wrap",
};

static const char *const default_removed_with_content[] = {
    "applet", "audio", "button", "canvas", "datalist", "embed", "frame", "frameset", "iframe", "math",
    "noembed", "noframes", "noscript", "object", "plaintext", "script", "select", "style", "svg", "template",
    "textarea", "title", "video", "xmp",
};

#define COUNT_OF(x) (sizeof(x) / sizeof((x)[0]))

static const struct {
    const char *const *items;
    size_t count;
} defaults[FHP_SANITIZE_SET_COUNT] = {
    {default_tags, COUNT_OF(default_tags)},
    {default_attributes, COUNT_OF(default_attributes)},
    {default_url_attributes, COUNT_OF(default_url_attributes)},
    {default_schemes, COUNT_OF(default_schemes)},
    {default_css_properties, COUNT_OF(default_css_properties)},
    {default_removed_with_content, COUNT_OF(default_removed_with_content)},
};

struct fhp_sanitize_list {
    char **items;
    size_t len, cap;
};

/* The code point at s[*i] with .NET's OrdinalIgnoreCase folding (the simple lower case: "K" (Kelvin) is "k", "ı" and
   "ſ" are themselves); advances *i. */
static uint32_t folded_at(const char *s, size_t n, size_t *i) {
    unsigned char c = (unsigned char)s[*i];
    size_t size;
    uint32_t cp;
    if (c < 0x80) {
        (*i)++;
        return fhp_lower_ascii(c);
    }
    cp = fhp_utf8_decode(s + *i, n - *i, &size);
    *i += size;
    return fhp_lower_simple(cp);
}

/* OrdinalIgnoreCase equality. */
static int same_name(const char *a, size_t an, const char *b, size_t bn) {
    size_t i = 0, j = 0;
    while (i < an && j < bn) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[j];
        if (x < 0x80 && y < 0x80) {
            if (fhp_lower_ascii(x) != fhp_lower_ascii(y)) return 0;
            i++;
            j++;
        } else if (folded_at(a, an, &i) != folded_at(b, bn, &j)) {
            return 0;
        }
    }
    return i == an && j == bn;
}

static uint32_t name_hash(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            h ^= (unsigned)(c - 'A') < 26 ? (uint32_t)(c | 0x20) : c;
            i++;
        } else {
            h ^= folded_at(s, n, &i);
        }
        h *= 16777619u;
    }
    return h;
}

void fhp_sanitize_options_init(fhp_sanitize_options *o) {
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->absolute_urls = 1;
}

static void free_list(struct fhp_sanitize_list *l) {
    size_t i;
    if (!l) return;
    for (i = 0; i < l->len; i++) free(l->items[i]);
    free(l->items);
    free(l);
}

void fhp_sanitize_options_free(fhp_sanitize_options *o) {
    int k;
    if (!o) return;
    for (k = 0; k < FHP_SANITIZE_SET_COUNT; k++) {
        free_list(o->sets[k]);
        o->sets[k] = NULL;
    }
}

static int valid_set(int set) { return set >= 0 && set < FHP_SANITIZE_SET_COUNT; }

static char *copy_name(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

static int list_push(struct fhp_sanitize_list *l, const char *s, size_t n) {
    char *p;
    if (l->len == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        char **items = (char **)realloc(l->items, cap * sizeof(char *));
        if (!items) return -1;
        l->items = items;
        l->cap = cap;
    }
    p = copy_name(s, n);
    if (!p) return -1;
    l->items[l->len++] = p;
    return 0;
}

/* The set as a list of its own, made from the defaults on the first change. */
static struct fhp_sanitize_list *own_list(fhp_sanitize_options *o, int set) {
    struct fhp_sanitize_list *l;
    size_t i;
    if (o->sets[set]) return o->sets[set];
    l = (struct fhp_sanitize_list *)calloc(1, sizeof *l);
    if (!l) return NULL;
    for (i = 0; i < defaults[set].count; i++) {
        if (list_push(l, defaults[set].items[i], strlen(defaults[set].items[i])) != 0) {
            free_list(l);
            return NULL;
        }
    }
    o->sets[set] = l;
    return l;
}

size_t fhp_sanitize_count(const fhp_sanitize_options *o, int set) {
    if (!valid_set(set)) return 0;
    return o && o->sets[set] ? o->sets[set]->len : defaults[set].count;
}

const char *fhp_sanitize_item(const fhp_sanitize_options *o, int set, size_t i) {
    if (!valid_set(set)) return NULL;
    if (o && o->sets[set]) return i < o->sets[set]->len ? o->sets[set]->items[i] : NULL;
    return i < defaults[set].count ? defaults[set].items[i] : NULL;
}

static ptrdiff_t find_item(const fhp_sanitize_options *o, int set, const char *name) {
    size_t i, n = fhp_sanitize_count(o, set), len = strlen(name);
    for (i = 0; i < n; i++) {
        const char *item = fhp_sanitize_item(o, set, i);
        if (same_name(item, strlen(item), name, len)) return (ptrdiff_t)i;
    }
    return -1;
}

int fhp_sanitize_contains(const fhp_sanitize_options *o, int set, const char *name) {
    if (!valid_set(set) || !name) return 0;
    return find_item(o, set, name) >= 0;
}

int fhp_sanitize_add(fhp_sanitize_options *o, int set, const char *name) {
    struct fhp_sanitize_list *l;
    if (!o || !valid_set(set) || !name) return -1;
    if (find_item(o, set, name) >= 0) return 0;
    l = own_list(o, set);
    if (!l || list_push(l, name, strlen(name)) != 0) return -1;
    return 1;
}

int fhp_sanitize_remove(fhp_sanitize_options *o, int set, const char *name) {
    struct fhp_sanitize_list *l;
    ptrdiff_t i;
    if (!o || !valid_set(set) || !name) return -1;
    i = find_item(o, set, name);
    if (i < 0) return 0;
    l = own_list(o, set);
    if (!l) return -1;
    free(l->items[i]);
    memmove(l->items + i, l->items + i + 1, (l->len - (size_t)i - 1) * sizeof(char *));
    l->len--;
    return 1;
}

int fhp_sanitize_clear(fhp_sanitize_options *o, int set) {
    struct fhp_sanitize_list *l;
    size_t i;
    if (!o || !valid_set(set)) return -1;
    if (o->sets[set]) {
        l = o->sets[set];
        for (i = 0; i < l->len; i++) free(l->items[i]);
        l->len = 0;
        return 0;
    }
    l = (struct fhp_sanitize_list *)calloc(1, sizeof *l);
    if (!l) return -1;
    o->sets[set] = l;
    return 0;
}

/* ----- the policy: the options read once per call ----- */

/* A set looked up by name: open addressing on the hash of the folded name. */
typedef struct pset {
    fhp_str *slots;
    size_t mask;
} pset;

typedef struct policy {
    unsigned char allowed[FHP_TAG_COUNT];
    unsigned char removed[FHP_TAG_COUNT];
    pset tags, removed_tags, attributes, url_attributes, schemes, css;
    int data_attributes, data_images, absolute_urls;
    fhp_str link_rel; /* ptr NULL: none */
} policy;

static int pset_build(pset *s, fhp_arena *a, const fhp_sanitize_options *o, int set) {
    size_t n = fhp_sanitize_count(o, set), size = 16, i;
    while (size < n * 2) size *= 2;
    s->slots = (fhp_str *)fhp_alloc(a, size * sizeof(fhp_str));
    if (!s->slots) return -1;
    memset(s->slots, 0, size * sizeof(fhp_str));
    s->mask = size - 1;
    for (i = 0; i < n; i++) {
        const char *item = fhp_sanitize_item(o, set, i);
        size_t len = strlen(item), h = name_hash(item, len) & s->mask;
        while (s->slots[h].ptr) {
            if (same_name(s->slots[h].ptr, s->slots[h].len, item, len)) break;
            h = (h + 1) & s->mask;
        }
        s->slots[h].ptr = item;
        s->slots[h].len = len;
    }
    return 0;
}

static int pset_has(const pset *s, const char *name, size_t len) {
    size_t h = name_hash(name, len) & s->mask;
    while (s->slots[h].ptr) {
        if (same_name(s->slots[h].ptr, s->slots[h].len, name, len)) return 1;
        h = (h + 1) & s->mask;
    }
    return 0;
}

/* Never written, whatever the options say: a browser does not read their content as HTML (raw text, foreign
   content, a template), or they change how the rest of the page is read (base, meta, link). */
static const int forbidden[] = {
    FHP_TAG_SCRIPT, FHP_TAG_STYLE,     FHP_TAG_TEMPLATE, FHP_TAG_NOSCRIPT, FHP_TAG_NOEMBED,
    FHP_TAG_NOFRAMES, FHP_TAG_XMP,     FHP_TAG_PLAINTEXT, FHP_TAG_BASE,    FHP_TAG_META,
    FHP_TAG_LINK,   FHP_TAG_FRAME,     FHP_TAG_FRAMESET, FHP_TAG_SVG,      FHP_TAG_MATH,
    FHP_TAG_COMMENT, FHP_TAG_DOCTYPE,  FHP_TAG_XML_DECLARATION, FHP_TAG_LISTING,
};

static int policy_build(policy *p, fhp_arena *a, const fhp_sanitize_options *o) {
    size_t i, n;
    fhp_sanitize_options defaults_only;
    if (!o) {
        fhp_sanitize_options_init(&defaults_only);
        o = &defaults_only;
    }
    memset(p, 0, sizeof *p);
    if (pset_build(&p->tags, a, o, FHP_SANITIZE_TAGS) || pset_build(&p->removed_tags, a, o, FHP_SANITIZE_REMOVED_WITH_CONTENT) ||
        pset_build(&p->attributes, a, o, FHP_SANITIZE_ATTRIBUTES) ||
        pset_build(&p->url_attributes, a, o, FHP_SANITIZE_URL_ATTRIBUTES) ||
        pset_build(&p->schemes, a, o, FHP_SANITIZE_SCHEMES) || pset_build(&p->css, a, o, FHP_SANITIZE_CSS_PROPERTIES))
        return -1;
    p->data_attributes = o->allow_data_attributes != 0;
    p->data_images = o->allow_data_images != 0;
    p->absolute_urls = o->absolute_urls != 0;
    p->link_rel.ptr = NULL;
    p->link_rel.len = 0;
    if (o->link_rel) {
        fhp_str rel = fhp_trim(fhp_cs(o->link_rel));
        if (rel.len) p->link_rel = rel;
    }

    n = fhp_sanitize_count(o, FHP_SANITIZE_TAGS);
    for (i = 0; i < n; i++) {
        const char *name = fhp_sanitize_item(o, FHP_SANITIZE_TAGS, i);
        int key = fhp_lookup_key(name, strlen(name));
        if (key >= 0) p->allowed[key] = 1;
    }
    n = fhp_sanitize_count(o, FHP_SANITIZE_REMOVED_WITH_CONTENT);
    for (i = 0; i < n; i++) {
        const char *name = fhp_sanitize_item(o, FHP_SANITIZE_REMOVED_WITH_CONTENT, i);
        int key = fhp_lookup_key(name, strlen(name));
        if (key >= 0) p->removed[key] = 1;
    }
    for (i = 0; i < COUNT_OF(forbidden); i++) p->allowed[KEY(forbidden[i])] = 0;
    return 0;
}

/* Whether a custom tag (a name not in the tag tables) is kept: it is in the set and is a plain name. */
static int allows_custom(const policy *p, fhp_str name) {
    size_t i;
    if (!pset_has(&p->tags, name.ptr, name.len)) return 0;
    for (i = 0; i < name.len; i++) {
        unsigned char c = (unsigned char)name.ptr[i];
        if (!(fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '-')) return 0;
    }
    return name.len > 0 && fhp_is_alpha_ascii((unsigned char)name.ptr[0]);
}

/* ----- the writer ----- */

/* How many open elements end_implied looks through for the one to end. The parser nests at most 512 deep; the bound
   keeps markup nested deeper than that, or open elements that are not nested (thousands of unclosed <font>), from
   making the pass quadratic. */
#define MAX_IMPLIED_SCAN 1024
#define MAX_WRITTEN 32

typedef struct frame {
    int end, inner_end;
    int key;
    const char *name;
    size_t name_len;
    int closed; /* its end tag is already written: a tag the browser ends there was written inside it */
} frame;

typedef struct writer {
    const fhp_doc *doc;
    const char *src;
    size_t srclen;
    const policy *p;
    fhp_arena *tmp;
    jmp_buf *oom;
    fhp_str result;
    fhp_str page_site, page_folder; /* what a link that starts with "/" or with a name is put after */
    int has_site, has_folder;

    char *buf;
    size_t len, cap;

    frame *frames;
    int count, frame_cap;
    int open_tables; /* written <table> elements that are open: the parts of a table are kept only in one */
    int open_by_key[FHP_TAG_COUNT]; /* per tag, the written elements that are open and not ended early */
} writer;

static void ensure(writer *w, size_t extra) {
    size_t cap;
    char *p;
    if (w->cap - w->len >= extra) return;
    cap = w->cap ? w->cap : 256;
    while (cap - w->len < extra) {
        if (cap > ((size_t)-1) / 4) longjmp(*w->oom, 1);
        cap *= 2;
    }
    p = (char *)realloc(w->buf, cap);
    if (!p) longjmp(*w->oom, 1);
    w->buf = p;
    w->cap = cap;
}

FHP_INLINE void put(writer *w, char c) {
    if (w->len == w->cap) ensure(w, 1);
    w->buf[w->len++] = c;
}

static void put_n(writer *w, const char *s, size_t n) {
    if (!n) return;
    ensure(w, n);
    memcpy(w->buf + w->len, s, n);
    w->len += n;
}

#define PUTS(w, lit) put_n((w), (lit), sizeof(lit) - 1)

static void end_tag(writer *w, const char *name, size_t len) {
    ensure(w, len + 3);
    w->buf[w->len++] = '<';
    w->buf[w->len++] = '/';
    memcpy(w->buf + w->len, name, len);
    w->len += len;
    w->buf[w->len++] = '>';
}

/* Escapes '&', '<', '>', '"', U+00A0 and NUL (as U+FFFD) of decoded text or of an attribute value. */
static void put_escaped(writer *w, const char *s, size_t n) {
    size_t i, run = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        const char *rep = NULL;
        size_t skip = 1;
        switch (c) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case 0: rep = "\xEF\xBF\xBD"; break;
        case 0xC2:
            if (i + 1 < n && (unsigned char)s[i + 1] == 0xA0) {
                rep = "&nbsp;";
                skip = 2;
            }
            break;
        default: break;
        }
        if (rep) {
            put_n(w, s + run, i - run);
            put_n(w, rep, strlen(rep));
            i += skip - 1;
            run = i + 1;
        }
    }
    put_n(w, s + run, n - run);
}

/* The bytes the text loop stops at: '<', '&', '>', CR, and the first byte of U+00A0. */
static const unsigned char text_special[256] = {
    ['<'] = 1, ['&'] = 1, ['>'] = 1, ['\r'] = 1, [0xC2] = 1,
};

/* The first byte at or after i that the text loop stops at; n when there is none. */
#if !defined(FHP_NO_SIMD) && (defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64))
static size_t next_special(const char *t, size_t n, size_t i) {
    const __m128i lt = _mm_set1_epi8('<'), amp = _mm_set1_epi8('&'), gt = _mm_set1_epi8('>'),
                  cr = _mm_set1_epi8('\r'), nb = _mm_set1_epi8(-62) /* 0xC2 */;
    for (; i + 16 <= n; i += 16) {
        __m128i x = _mm_loadu_si128((const __m128i *)(t + i));
        __m128i e = _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi8(x, lt), _mm_cmpeq_epi8(x, amp)),
                                 _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi8(x, gt), _mm_cmpeq_epi8(x, cr)),
                                              _mm_cmpeq_epi8(x, nb)));
        unsigned m = (unsigned)_mm_movemask_epi8(e);
        if (m) return i + fhp_ctz32(m);
    }
    for (; i < n; i++)
        if (text_special[(unsigned char)t[i]]) return i;
    return n;
}
#else
static size_t next_special(const char *t, size_t n, size_t i) {
    for (; i < n; i++)
        if (text_special[(unsigned char)t[i]]) return i;
    return n;
}
#endif

/* src[from, to) as text: what is left of markup in it (end tags, a tag the parser did not record, a tag cut off at
   the end) is dropped, character references are decoded, and '&', '<', '>' and U+00A0 are written as references. */
static void text(writer *w, long long from, long long to) {
    const char *t;
    size_t n, i = 0, run = 0;
    if (to > (long long)w->srclen) to = (long long)w->srclen;
    if (to <= from) return;
    t = w->src + from;
    n = (size_t)(to - from);
    ensure(w, n + 16);
    while (i < n) {
        unsigned char c;
        i = next_special(t, n, i);
        if (i >= n) break;
        c = (unsigned char)t[i];
        put_n(w, t + run, i - run);
        if (c == '<') {
            if (fhp_is_markup_start(t, n, i)) {
                const char *close = (const char *)fhp_memchr(t + i + 1, '>', n - i - 1);
                if (!close) return; /* an unfinished tag: the rest is markup */
                i = (size_t)(close - t) + 1;
                run = i;
                continue;
            }
            PUTS(w, "&lt;");
        } else if (c == '&') {
            size_t consumed = 0;
            if (i + 1 < n && t[i + 1] == '#') {
                uint32_t cp;
                consumed = fhp_match_numeric(t + i + 1, n - i - 1, &cp);
                if (consumed) {
                    char enc[4];
                    put_escaped(w, enc, fhp_utf8_encode(cp, enc));
                }
            } else {
                fhp_str value;
                consumed = fhp_match_named(t + i + 1, n - i - 1, 0, &value);
                if (consumed) put_escaped(w, value.ptr, value.len);
            }
            if (consumed) {
                i += consumed + 1;
                run = i;
                continue;
            }
            PUTS(w, "&amp;");
        } else if (c == '>') {
            PUTS(w, "&gt;");
        } else if (c == '\r') {
            /* a browser reads CR LF and a lone CR as LF */
            if (i + 1 >= n || t[i + 1] != '\n') put(w, '\n');
        } else if (i + 1 < n && (unsigned char)t[i + 1] == 0xA0) {
            PUTS(w, "&nbsp;");
            i++;
        } else {
            put(w, (char)c);
        }
        i++;
        run = i;
    }
    put_n(w, t + run, n - run);
}

/* ----- URLs ----- */

static const fhp_str null_str = {NULL, 0};

enum { SCHEME_RELATIVE, SCHEME_PRESENT, SCHEME_INVALID };

/* A scheme is letters, digits, '+', '-' and '.' after a letter, up to a ':' that comes before any '/', '?' or '#'. A
   ':' there after anything else makes the URL invalid here (left out), so no browser can read a scheme in it. */
static int scheme_of(fhp_str url, size_t *colon) {
    int plain = fhp_is_alpha_ascii((unsigned char)url.ptr[0]);
    size_t i;
    for (i = 0; i < url.len; i++) {
        unsigned char c = (unsigned char)url.ptr[i];
        if (c == ':') {
            *colon = i;
            return plain && i > 0 ? SCHEME_PRESENT : SCHEME_INVALID;
        }
        if (c == '/' || c == '?' || c == '#') return SCHEME_RELATIVE;
        if (!(fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '+' || c == '-' || c == '.')) plain = 0;
    }
    return SCHEME_RELATIVE;
}

static int starts_with_ci(fhp_str s, const char *prefix) {
    size_t n = strlen(prefix);
    return s.len >= n && fhp_eq_ignore_ascii_case(s.ptr, prefix, n);
}

static int is_data_image(fhp_str url) {
    static const char *const types[] = {"image/png",  "image/gif",  "image/jpeg",   "image/jpg",
                                        "image/webp", "image/avif", "image/bmp",    "image/x-icon",
                                        "image/vnd.microsoft.icon"};
    fhp_str rest = fhp_s(url.ptr + 5, url.len - 5);
    size_t k;
    for (k = 0; k < COUNT_OF(types); k++) {
        size_t n = strlen(types[k]);
        if (starts_with_ci(rest, types[k]) && rest.len > n && (rest.ptr[n] == ';' || rest.ptr[n] == ',')) return 1;
    }
    return 0;
}

static int is_plain_path_char(unsigned char c) {
    if (fhp_is_alpha_ascii(c) || fhp_is_digit(c)) return 1;
    switch (c) {
    case '-': case '.': case '_': case '~': case '/': case '?': case '=': case '&': case '#': case '+': case ',':
    case ';':
        return 1;
    default:
        return 0;
    }
}

static int contains(fhp_str s, const char *sub) { return fhp_index(s.ptr, s.len, sub, strlen(sub)) >= 0; }

/* A link that is made absolute by putting it after the address of the site or of the folder of the page: a path of
   plain chars with nothing to resolve in it (no "." or ".." names, no "//", no percent-escapes), that starts with "/"
   or with a name (as in markdown.c). */
static int is_plain_path(fhp_str link) {
    unsigned char first = (unsigned char)link.ptr[0], last;
    const char *hash;
    size_t i;
    if (first == '/' ? link.len > 1 && link.ptr[1] == '/' : !(fhp_is_alpha_ascii(first) || fhp_is_digit(first)))
        return 0;
    for (i = 0; i < link.len; i++)
        if (!is_plain_path_char((unsigned char)link.ptr[i])) return 0;
    last = (unsigned char)link.ptr[link.len - 1];
    hash = (const char *)memchr(link.ptr, '#', link.len);
    /* a name that is or ends with a dot, an empty name, an empty query or fragment, a '#' in the fragment (escaped) */
    return !contains(link, "/.") && !contains(link, "./") && !contains(link, "//") && last != '.' && last != '?' &&
           last != '#' && !contains(link, ".?") && !contains(link, ".#") &&
           !(hash && memchr(hash + 1, '#', link.len - (size_t)(hash - link.ptr) - 1));
}

/* The address of the site or of the folder of the page, that a plain path is put after; 0 when there is none. */
static int page_prefix(writer *w, const char *link, fhp_str *out) {
    fhp_str l = fhp_cs(link), resolved = fhp_resolve_link(w->tmp, l, w->doc->base);
    size_t colon = 0;
    if (!fhp_ends_with(resolved, l) || resolved.len == l.len) return 0;
    /* made from the page's own address, so its scheme is the page's: still checked, as every other one is */
    if (scheme_of(resolved, &colon) != SCHEME_PRESENT || !pset_has(&w->p->schemes, resolved.ptr, colon)) return 0;
    *out = fhp_s(resolved.ptr, resolved.len - l.len);
    return 1;
}

static fhp_str absolute(writer *w, fhp_str relative) {
    fhp_str resolved;
    size_t colon = 0;
    if (!w->doc->base) return relative;
    /* Most links of a page are plain paths: the address of the site or of the folder of the page followed by the link
       as it is written. Any other link is resolved as fhp_href does. */
    if (is_plain_path(relative) && (relative.ptr[0] == '/' ? w->has_site : w->has_folder)) {
        fhp_str prefix = relative.ptr[0] == '/' ? w->page_site : w->page_folder;
        char *p = (char *)fhp_alloc(w->tmp, prefix.len + relative.len);
        if (!p) longjmp(*w->oom, 1);
        memcpy(p, prefix.ptr, prefix.len);
        memcpy(p + prefix.len, relative.ptr, relative.len);
        return fhp_s(p, prefix.len + relative.len);
    }
    resolved = fhp_resolve_link(w->tmp, relative, w->doc->base);
    /* made from the page's own address, so its scheme is the page's: still checked, as every other one is */
    if (resolved.len && scheme_of(resolved, &colon) == SCHEME_PRESENT && pset_has(&w->p->schemes, resolved.ptr, colon))
        return resolved;
    return relative;
}

/* The URL to write, or null_str to leave the attribute out: a URL with a scheme must have an allowed one; a relative
   URL is kept, made absolute when the options ask for it and the page has an address. */
static fhp_str check_url(writer *w, fhp_str url, int image_source) {
    size_t start = 0, end = url.len, colon = 0;
    fhp_str value;
    /* As a browser reads a URL: no leading and trailing C0 controls and spaces, no tabs and line breaks anywhere. */
    while (start < end && (unsigned char)url.ptr[start] <= ' ') start++;
    while (end > start && (unsigned char)url.ptr[end - 1] <= ' ') end--;
    value = fhp_s(url.ptr + start, end - start);
    if (value.len && fhp_memchr3(value.ptr, value.len, '\t', '\n', '\r')) {
        char *clean = (char *)fhp_alloc(w->tmp, value.len);
        size_t i, n = 0;
        if (!clean) longjmp(*w->oom, 1);
        for (i = 0; i < value.len; i++) {
            char c = value.ptr[i];
            if (c != '\t' && c != '\n' && c != '\r') clean[n++] = c;
        }
        value = fhp_s(clean, n);
    }
    if (value.len == 0) return value;

    switch (scheme_of(value, &colon)) {
    case SCHEME_INVALID:
        return null_str;
    case SCHEME_PRESENT:
        if (pset_has(&w->p->schemes, value.ptr, colon)) return value;
        if (image_source && w->p->data_images && colon == 4 && fhp_eq_ignore_ascii_case(value.ptr, "data", 4) &&
            is_data_image(value))
            return value;
        return null_str;
    default:
        return w->p->absolute_urls ? absolute(w, value) : value;
    }
}

static int is_white_space_at(fhp_str s, size_t i, size_t *size) { return fhp_space_at(s.ptr, s.len, i, size); }

/* The candidates of a srcset with an allowed URL, joined with ", "; null_str when none is left. */
static fhp_str check_srcset(writer *w, fhp_str s) {
    fhp_buf out;
    size_t i = 0, size;
    int parts = 0;
    fhp_buf_init(&out, w->tmp, s.len + 16);
    while (i < s.len) {
        size_t url_start, url_end;
        fhp_str url, descriptor = FHP_EMPTY, checked;
        for (;;) {
            if (i >= s.len) break;
            if (s.ptr[i] == ',') {
                i++;
            } else if (is_white_space_at(s, i, &size)) {
                i += size;
            } else {
                break;
            }
        }
        if (i >= s.len) break;

        url_start = i;
        while (i < s.len && !is_white_space_at(s, i, &size)) i++;
        url_end = i;
        url = fhp_s(s.ptr + url_start, url_end - url_start);
        if (url.len && url.ptr[url.len - 1] == ',') {
            while (url.len && url.ptr[url.len - 1] == ',') url.len--;
        } else {
            size_t descriptor_start = i;
            while (i < s.len && s.ptr[i] != ',') i++;
            descriptor = fhp_trim(fhp_s(s.ptr + descriptor_start, i - descriptor_start));
        }

        if (url.len == 0) continue;
        /* a data: URL holds commas: its candidate cannot be split from the next one safely */
        if (starts_with_ci(url, "data:")) break;

        checked = check_url(w, url, 0);
        if (checked.ptr && checked.len) {
            if (parts++) fhp_buf_add(&out, ", ", 2);
            fhp_buf_adds(&out, checked);
            if (descriptor.len) {
                fhp_buf_addc(&out, ' ');
                fhp_buf_adds(&out, descriptor);
            }
        }
    }
    if (!parts) return null_str;
    return fhp_s(out.p, out.len);
}

/* ----- CSS ----- */

static int is_css_name(fhp_str name) {
    size_t i;
    for (i = 0; i < name.len; i++) {
        unsigned char c = (unsigned char)name.ptr[i];
        if (!(fhp_is_alpha_ascii(c) || c == '-')) return 0;
    }
    return 1;
}

/* .NET char.IsLetter of a char above U+007F: a letter of the BMP (above it .NET sees surrogates, no letters). */
static int is_letter_bmp(uint32_t c) { return c <= 0xFFFF && fhp_is_letter_or_digit_bmp(c) && !fhp_is_numeric(c); }

/* A value is plain when it has no backslash (no CSS escapes), no comment, no '<', no ';' in quotes, its quotes are
   paired, and it calls no function that loads or runs something (url, image, expression, ...). */
static int is_plain_css_value(fhp_str v) {
    static const char *const forbidden_css[] = {"url",     "image",    "expression", "element(", "paint(",
                                                "binding", "behavior", "javascript", "vbscript", "src("};
    size_t i = 0, k;
    int singles = 0, doubles = 0;
    while (i < v.len) {
        unsigned char c = (unsigned char)v.ptr[i];
        if (c < 0x80) {
            i++;
            if (fhp_is_alpha_ascii(c) || fhp_is_digit(c)) continue;
            switch (c) {
            case ' ': case '#': case '%': case '.': case ',': case '(': case ')': case '-': case '+': case '!':
            case '/': case '_':
                continue;
            case '\'': singles++; continue;
            case '"': doubles++; continue;
            default: return 0;
            }
        } else {
            size_t size;
            uint32_t cp = fhp_utf8_decode(v.ptr + i, v.len - i, &size);
            if (!is_letter_bmp(cp)) return 0; /* a font name in another script is kept */
            i += size;
        }
    }
    if ((singles & 1) || (doubles & 1)) return 0;
    if (fhp_index(v.ptr, v.len, "/*", 2) >= 0) return 0;
    for (k = 0; k < COUNT_OF(forbidden_css); k++)
        if (fhp_index_fold(v.ptr, v.len, forbidden_css[k], strlen(forbidden_css[k])) >= 0) return 0;
    return 1;
}

/* The declarations of a style attribute with an allowed property and a plain value, as "name: value; ...". */
static fhp_str sanitize_style(writer *w, fhp_str css) {
    fhp_buf out;
    size_t pos = 0;
    int any = 0;
    if (css.len == 0) return null_str;
    fhp_buf_init(&out, w->tmp, css.len + 16);
    for (;;) {
        const char *semi = css.len > pos ? (const char *)fhp_memchr(css.ptr + pos, ';', css.len - pos) : NULL;
        size_t end = semi ? (size_t)(semi - css.ptr) : css.len;
        fhp_str declaration = fhp_s(css.ptr + pos, end - pos);
        const char *colon = declaration.len ? (const char *)fhp_memchr(declaration.ptr, ':', declaration.len) : NULL;
        if (colon && colon > declaration.ptr) {
            size_t c = (size_t)(colon - declaration.ptr), i;
            fhp_str name = fhp_trim(fhp_s(declaration.ptr, c));
            fhp_str value = fhp_trim(fhp_s(declaration.ptr + c + 1, declaration.len - c - 1));
            if (name.len && value.len && is_css_name(name) && pset_has(&w->p->css, name.ptr, name.len) &&
                is_plain_css_value(value)) {
                if (any++) fhp_buf_add(&out, "; ", 2);
                for (i = 0; i < name.len; i++) fhp_buf_addc(&out, (char)fhp_lower_ascii((unsigned char)name.ptr[i]));
                fhp_buf_add(&out, ": ", 2);
                fhp_buf_adds(&out, value);
            }
        }
        if (!semi) break;
        pos = end + 1;
    }
    if (!any) return null_str;
    return fhp_s(out.p, out.len);
}

/* ----- tags and attributes ----- */

static int is_attribute_name(fhp_str name) {
    size_t i;
    if (name.len == 0 || !fhp_is_alpha_ascii((unsigned char)name.ptr[0])) return 0;
    for (i = 0; i < name.len; i++) {
        unsigned char c = (unsigned char)name.ptr[i];
        if (!(fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '-' || c == '_' || c == ':' || c == '.')) return 0;
    }
    return 1;
}

static int name_is(fhp_str name, const char *z) {
    size_t n = strlen(z);
    return name.len == n && fhp_eq_ignore_ascii_case(name.ptr, z, n);
}

/* Whether an attribute of this name is already written in this tag: written holds where the name of each one starts
   in the result (names are written in lower case). */
static int seen(const writer *w, fhp_str name, const size_t *written, int count) {
    int k;
    for (k = 0; k < count; k++) {
        size_t p = written[k];
        if (p + name.len > w->len) continue;
        if (fhp_eq_ignore_ascii_case(w->buf + p, name.ptr, name.len) &&
            (p + name.len == w->len || w->buf[p + name.len] == '=' || w->buf[p + name.len] == ' '))
            return 1;
    }
    return 0;
}

static void write_attribute(writer *w, fhp_str name, fhp_str value) {
    size_t i;
    ensure(w, name.len + 1);
    w->buf[w->len++] = ' ';
    for (i = 0; i < name.len; i++) w->buf[w->len++] = (char)fhp_lower_ascii((unsigned char)name.ptr[i]);
    if (!value.ptr) return;
    PUTS(w, "=\"");
    put_escaped(w, value.ptr, value.len);
    put(w, '"');
}

static fhp_str decoded(writer *w, fhp_str raw) { return fhp_needs_decoding(raw) ? fhp_decode(w->tmp, raw, 1) : raw; }

static void open_tag(writer *w, fhp_str name, int key, fhp_node n) {
    const policy *p = w->p;
    fhp_attr_iter it;
    fhp_scanned_attr a;
    int is_link = key == KEY(FHP_TAG_A), is_image = key == KEY(FHP_TAG_IMG), has_href = 0, written_count = 0;
    size_t written[MAX_WRITTEN];
    fhp_mark mark = fhp_arena_mark(w->tmp);

    put(w, '<');
    put_n(w, name.ptr, name.len);

    fhp_attr_scanner(w->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        fhp_str raw_name = fhp_s(w->src + a.name_start, a.name_len), raw_value, value;
        int data;
        if (!is_attribute_name(raw_name)) continue;
        if (raw_name.len >= 2 && (raw_name.ptr[0] | 0x20) == 'o' && (raw_name.ptr[1] | 0x20) == 'n')
            continue; /* event handlers */
        if (name_is(raw_name, "srcdoc")) continue;
        if (is_link && p->link_rel.ptr && name_is(raw_name, "rel")) continue;

        data = raw_name.len > 5 && starts_with_ci(raw_name, "data-");
        if (!(data && p->data_attributes) && !pset_has(&p->attributes, raw_name.ptr, raw_name.len)) continue;

        if (seen(w, raw_name, written, written_count)) continue;

        raw_value = a.has_value ? fhp_s(w->src + a.value_start, a.value_len) : FHP_EMPTY;
        if (name_is(raw_name, "style")) {
            value = a.has_value ? sanitize_style(w, decoded(w, raw_value)) : null_str;
            if (!value.ptr || !value.len) continue;
        } else if (pset_has(&p->url_attributes, raw_name.ptr, raw_name.len)) {
            if (!a.has_value) continue;
            value = name_is(raw_name, "srcset")
                        ? check_srcset(w, decoded(w, raw_value))
                        : check_url(w, decoded(w, raw_value), is_image && name_is(raw_name, "src"));
            if (!value.ptr) continue;
            if (is_link && name_is(raw_name, "href")) has_href = 1;
        } else {
            value = a.has_value ? decoded(w, raw_value) : null_str;
        }

        if (written_count < MAX_WRITTEN) written[written_count++] = w->len + 1;
        write_attribute(w, raw_name, value);
    }

    if (is_link && has_href && p->link_rel.ptr) write_attribute(w, fhp_s("rel", 3), p->link_rel);
    put(w, '>');
    fhp_arena_release(w->tmp, mark);
}

/* ----- the walk ----- */

/* A part of a table: outside a table a browser drops these tags (and keeps their text), so they are written only
   inside a table that is written. */
static int is_table_part(int key) {
    switch (key + 1) {
    case FHP_TAG_TR: case FHP_TAG_TD: case FHP_TAG_TH: case FHP_TAG_TBODY: case FHP_TAG_THEAD: case FHP_TAG_TFOOT:
    case FHP_TAG_CAPTION: case FHP_TAG_COL: case FHP_TAG_COLGROUP:
        return 1;
    default:
        return 0;
    }
}

static void push(writer *w, int end, int inner_end, fhp_str name, int key) {
    frame *f;
    if (w->count == w->frame_cap) {
        int cap = w->frame_cap ? w->frame_cap * 2 : 32;
        frame *bigger = (frame *)realloc(w->frames, (size_t)cap * sizeof(frame));
        if (!bigger) longjmp(*w->oom, 1);
        w->frames = bigger;
        w->frame_cap = cap;
    }
    f = &w->frames[w->count++];
    f->end = end;
    f->inner_end = inner_end;
    f->key = key;
    f->name = name.ptr;
    f->name_len = name.len;
    f->closed = 0;
    if (key >= 0) w->open_by_key[key]++;
}

static long long close_frame(writer *w, long long pos) {
    frame *f = &w->frames[--w->count];
    text(w, pos, (long long)f->inner_end + 1);
    if (!f->closed) {
        if (f->key >= 0) w->open_by_key[f->key]--;
        if (f->key == KEY(FHP_TAG_TABLE)) w->open_tables--;
        end_tag(w, f->name, f->name_len);
    }
    return pos > (long long)f->end + 1 ? pos : (long long)f->end + 1;
}

/* Whether an element of one of these tags is open: mostly none is, and the stack is not looked through. */
static int any_open(const writer *w, const fhp_rule *rule) {
    int k;
    for (k = 0; k < rule->target_count; k++)
        if (w->open_by_key[rule->target_keys[k]] > 0) return 1;
    return 0;
}

static void end_implied_by(writer *w, const fhp_rule *rule, int base) {
    int last = w->count - MAX_IMPLIED_SCAN > base ? w->count - MAX_IMPLIED_SCAN : base, j, k;
    for (j = w->count - 1; j >= last; j--) {
        frame *f = &w->frames[j];
        if (f->closed || f->key < 0) continue;
        if (rule->targets[f->key]) {
            for (k = w->count - 1; k >= j; k--) {
                frame *inner = &w->frames[k];
                if (inner->closed) continue;
                inner->closed = 1;
                if (inner->key >= 0) w->open_by_key[inner->key]--;
                if (inner->key == KEY(FHP_TAG_TABLE)) w->open_tables--;
                end_tag(w, inner->name, inner->name_len);
            }
            return;
        }
        if (rule->stops[f->key]) return;
    }
}

/* Writes the end tags that a browser puts before a tag of key: a block ends an open <p>, an <li> the open <li>, with
   the elements inside them. The parser ended them already, unless a tag between them that stops the rule (a <td> out
   of a table, a <button>) is left out of the result: then they are ended here, as a browser that reads the result
   will end them. */
static void end_implied(writer *w, int key, int base) {
    if (key < 0) return;
    if (fhp_tag_flags[key] & FHP_F_CLOSES_P) {
        const fhp_rule *p_rule = &fhp_rules[FHP_P_RULE];
        if (any_open(w, p_rule)) end_implied_by(w, p_rule, base);
    }
    if (fhp_tag_rule[key] >= 0) {
        const fhp_rule *rule = &fhp_rules[fhp_tag_rule[key]];
        if (any_open(w, rule)) end_implied_by(w, rule, base);
    }
}

/* src[start..end]: first is the first tag that starts in it. */
static void write_range(writer *w, int first, long long start, long long end) {
    const fhp_doc *d = w->doc;
    const policy *p = w->p;
    int count = (int)d->count, base = w->count, i;
    long long pos = start;
    if (end >= (long long)w->srclen) end = (long long)w->srclen - 1;
    if (start > end) return;

    for (i = first; i < count; i++) {
        const fhp_nodedata *node = &d->nodes[i];
        int key = node->key, container, skip;
        fhp_str name;
        if (node->start > end) break;

        while (w->count > base && w->frames[w->count - 1].end < node->start) pos = close_frame(w, pos);
        text(w, pos, node->start);

        container = node->inner_start > 0 && node->inner_end > 0;
        pos = container ? node->inner_start : (long long)node->end + 1;
        name = fhp_name_s(d, i);

        if (!fhp_is_element(d, (size_t)i)) {
            skip = 1;
        } else if ((key >= 0 ? p->allowed[key] : allows_custom(p, name)) && (w->open_tables > 0 || !is_table_part(key))) {
            end_implied(w, key, base);
            open_tag(w, name, key, i);
            if (key >= 0 && (fhp_tag_flags[key] & FHP_F_VOID)) {
                skip = 1; /* nothing is written inside a void element */
            } else if (container) {
                push(w, node->end, node->inner_end, name, key);
                if (key == KEY(FHP_TAG_TABLE)) w->open_tables++;
                skip = 0;
            } else {
                /* not closed and with no content (<p> at the end of the page, <div/>): closed right away */
                end_tag(w, name.ptr, name.len);
                skip = 1;
            }
        } else {
            /* left out; its content stays unless it is one of the tags removed with it */
            skip = key >= 0 ? p->removed[key] : pset_has(&p->removed_tags, name.ptr, name.len);
        }

        if (skip) {
            int node_end = node->end;
            if (pos < (long long)node_end + 1) pos = (long long)node_end + 1;
            while (i + 1 < count && d->nodes[i + 1].start <= node_end) i++;
        }
    }

    while (w->count > base) pos = close_frame(w, pos);
    text(w, pos, end + 1);
}

/* The pass itself: out of memory, it longjmps to w->oom. */
static void write_all(writer *w, int first, long long start, long long end, fhp_arena *out) {
    size_t capacity;
    if (end >= (long long)w->srclen) end = (long long)w->srclen - 1;
    capacity = end >= start ? (size_t)(end - start + 1) : 0;
    if (capacity < 256) capacity = 256;
    if (capacity > (1u << 20)) capacity = 1u << 20;
    ensure(w, capacity);
    write_range(w, first, start, end);
    if (w->len) {
        char *s = fhp_strndup(out, w->buf, w->len);
        if (s) w->result = fhp_s(s, w->len);
    }
}

static fhp_str run(const fhp_doc *doc, int first, long long start, long long end, const fhp_sanitize_options *o,
                   fhp_arena *out) {
    writer *w;
    fhp_arena *tmp = fhp_scratch();
    fhp_mark mark = fhp_arena_mark(tmp);
    fhp_str result;
    policy *p;
    jmp_buf oom;
    void (*volatile body)(writer *, int, long long, long long, fhp_arena *);

    w = (writer *)calloc(1, sizeof(writer));
    p = (policy *)fhp_alloc(tmp, sizeof(policy));
    if (!w || !p || policy_build(p, tmp, o) != 0) {
        free(w);
        fhp_arena_release(tmp, mark);
        return FHP_EMPTY;
    }
    w->doc = doc;
    w->src = doc->src;
    w->srclen = doc->len;
    w->p = p;
    w->tmp = tmp;
    w->oom = &oom;
    w->result = FHP_EMPTY;
    if (doc->base && p->absolute_urls) {
        w->has_site = page_prefix(w, "/x", &w->page_site);
        w->has_folder = page_prefix(w, "x", &w->page_folder);
    }
    /* called through a pointer so that it is not inlined here: its locals are then no concern of setjmp */
    body = write_all;
    if (setjmp(oom) == 0) body(w, first, start, end, out);
    result = w->result;
    free(w->buf);
    free(w->frames);
    free(w);
    if (out != tmp) fhp_arena_release(tmp, mark);
    return result;
}

/* A page that starts with "<?xml" is parsed as XML, without the rules by which HTML closes tags (a <p> before a
   <div>). A browser reads the result as HTML, and there "<?xml ...>" is a comment: so is "<!xml ...>", which keeps the
   parser in HTML. */
static int xml_start(const fhp_doc *doc, size_t *at) {
    size_t i = 0, size;
    while (i < doc->len) {
        if (fhp_space_at(doc->src, doc->len, i, &size)) {
            i += size;
        } else if (doc->len - i >= 3 && memcmp(doc->src + i, "\xEF\xBB\xBF", 3) == 0) {
            i += 3;
        } else {
            break;
        }
    }
    *at = i;
    return doc->len - i >= 5 && fhp_eq_ignore_ascii_case(doc->src + i, "<?xml", 5);
}

static fhp_str sanitize_document(const fhp_doc *doc, const fhp_sanitize_options *o, fhp_arena *out) {
    size_t at;
    if (xml_start(doc, &at)) {
        char *html = (char *)malloc(doc->len + doc->url.len + 2), *url = NULL;
        fhp_doc *as_html;
        fhp_str result = FHP_EMPTY;
        if (!html) return FHP_EMPTY;
        memcpy(html, doc->src, doc->len);
        html[at + 1] = '!';
        if (doc->url.len) {
            url = html + doc->len + 1;
            memcpy(url, doc->url.ptr, doc->url.len);
            url[doc->url.len] = 0;
        }
        as_html = url ? fhp_parse_url(html, doc->len, url) : fhp_parse(html, doc->len);
        if (as_html) {
            result = sanitize_document(as_html, o, out);
            fhp_free(as_html);
        }
        free(html);
        return result;
    }
    return run(doc, 0, 0, LLONG_MAX, o, out);
}

fhp_str fhp_sanitize(const fhp_doc *doc, fhp_node n, const fhp_sanitize_options *options, fhp_arena *a) {
    const fhp_nodedata *d;
    fhp_arena *out;
    if (!doc) return FHP_EMPTY;
    out = fhp_result_arena(doc, a);
    if (!out) return FHP_EMPTY;
    if (n == FHP_NONE) return sanitize_document(doc, options, out);
    if (!fhp_valid(doc, n)) return FHP_EMPTY;
    d = fhp_nd(doc, n);
    return run(doc, n, d->start, d->end, options, out);
}

fhp_str fhp_sanitize_html(const char *html, size_t len, const fhp_sanitize_options *options, fhp_arena *a) {
    fhp_doc *doc;
    fhp_str result;
    if (!a || !html || len == 0) return FHP_EMPTY;
    doc = fhp_parse(html, len);
    if (!doc) return FHP_EMPTY;
    result = fhp_sanitize(doc, FHP_NONE, options, a);
    fhp_free(doc);
    return result;
}

const char *const *fhp_sanitize_defaults(int set, size_t *count) {
    if (!valid_set(set)) {
        if (count) *count = 0;
        return NULL;
    }
    if (count) *count = defaults[set].count;
    return defaults[set].items;
}
