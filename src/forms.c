/* All the attributes of a tag, and forms: what a browser sends when a form is submitted. */
#include "internal.h"

#define K_FORM KEY(FHP_TAG_FORM)
#define K_INPUT KEY(FHP_TAG_INPUT)
#define K_SELECT KEY(FHP_TAG_SELECT)
#define K_TEXTAREA KEY(FHP_TAG_TEXTAREA)
#define K_BUTTON KEY(FHP_TAG_BUTTON)
#define K_OPTION KEY(FHP_TAG_OPTION)
#define K_OPTGROUP KEY(FHP_TAG_OPTGROUP)
#define K_FIELDSET KEY(FHP_TAG_FIELDSET)
#define K_LEGEND KEY(FHP_TAG_LEGEND)

#define LIT(s) fhp_s(s, sizeof(s) - 1)

/* ----- attributes ----- */

/* The name in lower case as .NET ToLowerInvariant gives it: one code point for one (U+0130 stays as it is). */
static fhp_str lower_name(fhp_arena *a, fhp_str name) {
    fhp_buf b;
    size_t i = 0;
    if (fhp_is_lower_ascii(name)) return name;
    fhp_buf_init(&b, a, name.len);
    while (i < name.len) {
        size_t size;
        uint32_t cp = fhp_utf8_decode(name.ptr + i, name.len - i, &size);
        uint32_t lower = fhp_lower_simple(cp);
        if (lower == cp)
            fhp_buf_add(&b, name.ptr + i, size);
        else
            fhp_buf_add_cp(&b, lower);
        i += size;
    }
    return fhp_buf_str(&b);
}

fhp_attrs fhp_attributes(const fhp_doc *doc, fhp_node n, fhp_arena *a) {
    fhp_attrs out;
    fhp_attribute *items = NULL;
    size_t len = 0, cap = 0;
    fhp_attr_iter it;
    fhp_scanned_attr s;
    out.items = NULL;
    out.len = 0;
    if (!fhp_valid(doc, n) || !fhp_is_element(doc, (size_t)n)) return out;
    a = fhp_result_arena(doc, a);
    fhp_attr_scanner(doc, n, &it);
    while (fhp_next_attr(&it, &s)) {
        fhp_str name = fhp_s(doc->src + s.name_start, s.name_len);
        fhp_str body = s.has_value ? fhp_s(doc->src + s.value_start, s.value_len) : FHP_EMPTY;
        size_t k;
        int seen = 0;
        /* of attributes with the same name only the first one counts */
        for (k = 0; k < len && !seen; k++) seen = fhp_equal_fold(name, items[k].name);
        if (seen) continue;
        if (len == cap) {
            size_t ncap = cap ? cap * 2 : 4;
            fhp_attribute *p = (fhp_attribute *)fhp_realloc(a, items, cap * sizeof *items, ncap * sizeof *items);
            if (!p) break;
            items = p;
            cap = ncap;
        }
        items[len].name = lower_name(a, name);
        items[len].value = fhp_decode(a, body, 1);
        items[len].body = body;
        items[len].has_value = s.has_value;
        len++;
    }
    out.items = items;
    out.len = len;
    return out;
}

/* ----- forms ----- */

static int is_control(const fhp_doc *doc, fhp_node n) {
    int key = fhp_nd(doc, n)->key;
    return key == K_INPUT || key == K_SELECT || key == K_TEXTAREA || key == K_BUTTON;
}

static int has_attr(const fhp_doc *doc, fhp_node n, const char *name) {
    return fhp_has_attribute(doc, n, fhp_cs(name));
}

static fhp_str attr(const fhp_doc *doc, fhp_node n, const char *name, fhp_arena *a) {
    return fhp_decode(a, fhp_attr_raw_s(doc, n, fhp_cs(name)), 1);
}

/* The form owner of a tag, as a browser finds it: the form attribute first, then the nearest enclosing form. */
static fhp_node form_owner(const fhp_doc *doc, fhp_node n) {
    if (is_control(doc, n) && has_attr(doc, n, "form")) {
        fhp_arena *s = fhp_scratch();
        fhp_mark m = fhp_arena_mark(s);
        fhp_str id = attr(doc, n, "form", s);
        fhp_node target = FHP_NONE;
        if (id.len && !memchr(id.ptr, 0, id.len)) {
            fhp_query q;
            memset(&q, 0, sizeof q);
            q.id = fhp_strndup(s, id.ptr, id.len);
            if (q.id) target = fhp_find(doc, FHP_NONE, &q);
        }
        fhp_arena_release(s, m);
        return target != FHP_NONE && fhp_nd(doc, target)->key == K_FORM ? target : FHP_NONE;
    }
    {
        fhp_query q;
        memset(&q, 0, sizeof q);
        q.tag = FHP_TAG_FORM;
        return fhp_parent_matching(doc, n, &q);
    }
}

fhp_node fhp_form(const fhp_doc *doc, fhp_node n) {
    if (!fhp_valid(doc, n)) return FHP_NONE;
    if (fhp_nd(doc, n)->key == K_FORM) return n;
    return form_owner(doc, n);
}

fhp_nodes fhp_forms(const fhp_doc *doc, fhp_node scope, fhp_arena *a) {
    fhp_query q;
    memset(&q, 0, sizeof q);
    q.tag = FHP_TAG_FORM;
    return fhp_find_all(doc, scope, &q, a);
}

fhp_str fhp_form_action(const fhp_doc *doc, fhp_node form, fhp_arena *a) {
    if (!fhp_valid(doc, form)) return FHP_EMPTY;
    return fhp_correct_link(fhp_result_arena(doc, a), fhp_attr_raw_s(doc, form, LIT("action")), doc->url, doc->base);
}

/* Whether the decoded value of the attribute, trimmed and in lower case, is one of the values; their index, or -1. */
static int lower_trimmed_is(const fhp_doc *doc, fhp_node n, const char *name, const char *const *values, int count) {
    fhp_arena *s = fhp_scratch();
    fhp_mark m = fhp_arena_mark(s);
    fhp_str v = fhp_to_lower(s, fhp_trim(attr(doc, n, name, s)));
    int i, found = -1;
    for (i = 0; i < count && found < 0; i++)
        if (fhp_str_eq(v, fhp_cs(values[i]))) found = i;
    fhp_arena_release(s, m);
    return found;
}

fhp_str fhp_form_method(const fhp_doc *doc, fhp_node form) {
    static const char *const methods[] = {"post", "dialog"};
    int i;
    if (!fhp_valid(doc, form)) return FHP_EMPTY;
    i = lower_trimmed_is(doc, form, "method", methods, 2);
    return fhp_cs(i < 0 ? "get" : methods[i]);
}

fhp_str fhp_form_enctype(const fhp_doc *doc, fhp_node form) {
    static const char *const types[] = {"multipart/form-data", "text/plain"};
    int i;
    if (!fhp_valid(doc, form)) return FHP_EMPTY;
    i = lower_trimmed_is(doc, form, "enctype", types, 2);
    return fhp_cs(i < 0 ? "application/x-www-form-urlencoded" : types[i]);
}

fhp_nodes fhp_form_controls(const fhp_doc *doc, fhp_node form, fhp_arena *a) {
    fhp_ivec v;
    fhp_nodes out;
    size_t i;
    out.items = NULL;
    out.len = 0;
    if (!fhp_valid(doc, form)) return out;
    fhp_ivec_init(&v, fhp_result_arena(doc, a), 0);
    for (i = 0; i < doc->count; i++)
        if (is_control(doc, (fhp_node)i) && form_owner(doc, (fhp_node)i) == form) fhp_ivec_push(&v, (int32_t)i);
    out.items = v.p;
    out.len = v.len;
    return out;
}

/* What an input is for Fields(). */
enum { T_TEXT, T_TRIMMED, T_RAW, T_IMAGE, T_SUBMIT, T_NOT_SENT, T_CHECKBOX, T_RADIO };

static int input_type(const fhp_doc *doc, fhp_node input) {
    static const char *const types[] = {"", "text", "search", "tel", "password", "url", "email", "hidden", "number",
                                        "range", "color", "date", "month", "week", "time", "datetime-local",
                                        "image", "submit", "reset", "button", "file", "checkbox", "radio"};
    static const unsigned char kinds[] = {T_TEXT, T_TEXT, T_TEXT, T_TEXT, T_TEXT, T_TRIMMED, T_TRIMMED, T_RAW, T_RAW,
                                          T_RAW, T_RAW, T_RAW, T_RAW, T_RAW, T_RAW, T_RAW,
                                          T_IMAGE, T_SUBMIT, T_NOT_SENT, T_NOT_SENT, T_NOT_SENT, T_CHECKBOX, T_RADIO};
    int i = lower_trimmed_is(doc, input, "type", types, (int)(sizeof types / sizeof types[0]));
    return i < 0 ? T_TEXT : kinds[i]; /* an unknown type is a text field */
}

static int is_submit_button(const fhp_doc *doc, fhp_node button) {
    static const char *const types[] = {"reset", "button"};
    return lower_trimmed_is(doc, button, "type", types, 2) < 0;
}

static fhp_str strip_line_breaks(fhp_arena *a, fhp_str s) {
    fhp_buf b;
    size_t i;
    if (!fhp_memchr2(s.ptr, s.len, '\r', '\n')) return s;
    fhp_buf_init(&b, a, s.len);
    for (i = 0; i < s.len; i++)
        if (s.ptr[i] != '\r' && s.ptr[i] != '\n') fhp_buf_addc(&b, s.ptr[i]);
    return fhp_buf_str(&b);
}

static int is_html_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }

/* The value of an input as a browser sanitizes it: text fields drop line breaks, url and email also trim. */
static fhp_str input_value(const fhp_doc *doc, fhp_node input, int kind, fhp_arena *a) {
    fhp_str value = attr(doc, input, "value", a);
    if (kind == T_RAW) return value;
    value = strip_line_breaks(a, value);
    if (kind == T_TRIMMED) {
        while (value.len && is_html_space(value.ptr[0])) value = fhp_s(value.ptr + 1, value.len - 1);
        while (value.len && is_html_space(value.ptr[value.len - 1])) value = fhp_s(value.ptr, value.len - 1);
    }
    return value;
}

/* The text of a textarea: character references decoded, a line break right after the start tag dropped. */
static fhp_str textarea_value(const fhp_doc *doc, fhp_node textarea, fhp_arena *a) {
    const fhp_nodedata *d = fhp_nd(doc, textarea);
    fhp_str text;
    /* the content as written (fhp_body trims it); the decoder makes line breaks LF */
    if (d->inner_start <= 0 || d->inner_end <= 0 || d->inner_end + 1 < d->inner_start) return FHP_EMPTY;
    text = fhp_decode(a, fhp_src_slice(doc, (size_t)d->inner_start, (size_t)d->inner_end + 1), 0);
    return text.len && text.ptr[0] == '\n' ? fhp_s(text.ptr + 1, text.len - 1) : text;
}

static int is_disabled_option(const fhp_doc *doc, fhp_node option) {
    fhp_node parent;
    if (has_attr(doc, option, "disabled")) return 1;
    parent = fhp_parent(doc, option);
    return parent != FHP_NONE && fhp_nd(doc, parent)->key == K_OPTGROUP && has_attr(doc, parent, "disabled");
}

/* Disabled, or inside a <fieldset disabled> but not inside the first <legend> of that fieldset. */
static int is_disabled_control(const fhp_doc *doc, fhp_node control) {
    fhp_node child = control, parent;
    if (has_attr(doc, control, "disabled")) return 1;
    for (parent = fhp_parent(doc, control); parent != FHP_NONE; child = parent, parent = fhp_parent(doc, parent)) {
        const fhp_nodedata *p = fhp_nd(doc, parent);
        fhp_node legend = FHP_NONE;
        size_t i;
        if (p->key != K_FIELDSET || !has_attr(doc, parent, "disabled")) continue;
        /* the first child that is a legend */
        for (i = (size_t)parent + 1; i < doc->count && doc->nodes[i].end <= p->end; i++) {
            if (doc->nodes[i].depth == p->depth + 1 && doc->nodes[i].key == K_LEGEND) {
                legend = (fhp_node)i;
                break;
            }
        }
        if (legend != child) return 1;
    }
    return 0;
}

/* .NET int.TryParse of the trimmed value: an optional sign and digits, within int32. */
static int display_size(const fhp_doc *doc, fhp_node select) {
    fhp_arena *s = fhp_scratch();
    fhp_mark m = fhp_arena_mark(s);
    fhp_str v = fhp_trim(attr(doc, select, "size", s));
    size_t i = 0;
    int neg = 0, ok;
    long long x = 0;
    if (v.len && (v.ptr[0] == '+' || v.ptr[0] == '-')) {
        neg = v.ptr[0] == '-';
        i++;
    }
    ok = i < v.len;
    for (; i < v.len && ok; i++) {
        if (!fhp_is_digit((unsigned char)v.ptr[i])) ok = 0;
        else if ((x = x * 10 + (v.ptr[i] - '0')) > 2147483648LL) ok = 0;
    }
    fhp_arena_release(s, m);
    if (neg) x = -x;
    return ok && x > 0 && x <= 2147483647LL ? (int)x : 1;
}

static fhp_str option_value(const fhp_doc *doc, fhp_node option, fhp_arena *a) {
    if (has_attr(doc, option, "value")) return attr(doc, option, "value", a);
    return fhp_text(doc, option, a);
}

typedef struct fields_buf {
    fhp_field *items;
    size_t len, cap;
    fhp_arena *a;
} fields_buf;

static fhp_str normalize_line_breaks(fhp_arena *a, fhp_str s) {
    fhp_buf b;
    size_t i;
    if (!fhp_memchr2(s.ptr, s.len, '\r', '\n')) return s;
    fhp_buf_init(&b, a, s.len + 8);
    for (i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        if (c == '\r' || c == '\n') {
            fhp_buf_add(&b, "\r\n", 2);
            if (c == '\r' && i + 1 < s.len && s.ptr[i + 1] == '\n') i++;
        } else {
            fhp_buf_addc(&b, c);
        }
    }
    return fhp_buf_str(&b);
}

/* Adds a name / value pair with line breaks as CR LF, as a browser sends them. */
static void add_field(fields_buf *f, fhp_str name, fhp_str value) {
    if (f->len == f->cap) {
        size_t ncap = f->cap ? f->cap * 2 : 8;
        fhp_field *p = (fhp_field *)fhp_realloc(f->a, f->items, f->cap * sizeof *p, ncap * sizeof *p);
        if (!p) return;
        f->items = p;
        f->cap = ncap;
    }
    f->items[f->len].name = normalize_line_breaks(f->a, name);
    f->items[f->len].value = normalize_line_breaks(f->a, value);
    f->len++;
}

static fhp_str concat(fhp_arena *a, fhp_str x, const char *y) {
    fhp_buf b;
    fhp_buf_init(&b, a, x.len + 2);
    fhp_buf_adds(&b, x);
    fhp_buf_add(&b, y, strlen(y));
    return fhp_buf_str(&b);
}

static void add_selected(const fhp_doc *doc, fields_buf *f, fhp_node select, fhp_str name) {
    fhp_query q;
    fhp_nodes options;
    fhp_node chosen = FHP_NONE;
    size_t i;
    memset(&q, 0, sizeof q);
    q.tag = FHP_TAG_OPTION;
    options = fhp_find_all(doc, select, &q, f->a);

    if (has_attr(doc, select, "multiple")) {
        for (i = 0; i < options.len; i++)
            if (has_attr(doc, options.items[i], "selected") && !is_disabled_option(doc, options.items[i]))
                add_field(f, name, option_value(doc, options.items[i], f->a));
        return;
    }

    /* one option at most: the last selected one; with none, a drop-down (display size 1) selects the first enabled
       one */
    for (i = 0; i < options.len; i++)
        if (has_attr(doc, options.items[i], "selected")) chosen = options.items[i];
    if (chosen == FHP_NONE && display_size(doc, select) == 1) {
        for (i = 0; i < options.len && chosen == FHP_NONE; i++)
            if (!is_disabled_option(doc, options.items[i])) chosen = options.items[i];
    }
    if (chosen != FHP_NONE && !is_disabled_option(doc, chosen)) add_field(f, name, option_value(doc, chosen, f->a));
}

fhp_fields fhp_form_fields(const fhp_doc *doc, fhp_node form, fhp_node submitter, fhp_arena *a) {
    fhp_fields out;
    fields_buf f;
    fhp_nodes controls;
    fhp_node *radios = NULL; /* the last checked radio button of each name */
    fhp_str *radio_names = NULL;
    size_t radio_count = 0, i, k;
    out.items = NULL;
    out.len = 0;
    if (!fhp_valid(doc, form)) return out;
    a = fhp_result_arena(doc, a);
    controls = fhp_form_controls(doc, form, a);
    if (controls.len == 0) return out;
    f.items = NULL;
    f.len = f.cap = 0;
    f.a = a;

    /* radio buttons with one name: only the last checked one is checked */
    for (i = 0; i < controls.len; i++) {
        fhp_node c = controls.items[i];
        fhp_str name;
        if (fhp_nd(doc, c)->key != K_INPUT || input_type(doc, c) != T_RADIO || !has_attr(doc, c, "checked")) continue;
        if (!radios) {
            radios = (fhp_node *)fhp_alloc(a, controls.len * sizeof *radios);
            radio_names = (fhp_str *)fhp_alloc(a, controls.len * sizeof *radio_names);
            if (!radios || !radio_names) return out;
        }
        name = attr(doc, c, "name", a);
        for (k = 0; k < radio_count && !fhp_str_eq(radio_names[k], name); k++) {
        }
        if (k == radio_count) radio_names[radio_count++] = name;
        radios[k] = c;
    }

    for (i = 0; i < controls.len; i++) {
        fhp_node c = controls.items[i];
        fhp_str name;
        int key = fhp_nd(doc, c)->key;
        if (is_disabled_control(doc, c)) continue;
        name = attr(doc, c, "name", a);

        if (key == K_INPUT) {
            int kind = input_type(doc, c);
            switch (kind) {
            case T_IMAGE:
                if (c != submitter) break;
                add_field(&f, name.len ? concat(a, name, ".x") : LIT("x"), LIT("0"));
                add_field(&f, name.len ? concat(a, name, ".y") : LIT("y"), LIT("0"));
                break;
            case T_SUBMIT:
                if (c == submitter && name.len) add_field(&f, name, attr(doc, c, "value", a));
                break;
            case T_NOT_SENT:
                break;
            case T_CHECKBOX:
            case T_RADIO:
                if (!name.len || !has_attr(doc, c, "checked")) break;
                if (kind == T_RADIO) {
                    for (k = 0; k < radio_count && !fhp_str_eq(radio_names[k], name); k++) {
                    }
                    if (k == radio_count || radios[k] != c) break;
                }
                add_field(&f, name, has_attr(doc, c, "value") ? attr(doc, c, "value", a) : LIT("on"));
                break;
            default:
                if (name.len) add_field(&f, name, input_value(doc, c, kind, a));
                break;
            }
        } else if (key == K_BUTTON) {
            if (c == submitter && name.len && is_submit_button(doc, c)) add_field(&f, name, attr(doc, c, "value", a));
        } else if (key == K_SELECT) {
            if (name.len) add_selected(doc, &f, c, name);
        } else if (key == K_TEXTAREA) {
            if (name.len) add_field(&f, name, textarea_value(doc, c, a));
        }
    }
    out.items = f.items;
    out.len = f.len;
    return out;
}

/* As a browser (WHATWG application/x-www-form-urlencoded): letters, digits and "*-._" stay, a space as '+'. */
static void url_encode(fhp_buf *b, fhp_str s) {
    static const char hex[] = "0123456789ABCDEF";
    size_t i;
    for (i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '*' || c == '-' || c == '.' || c == '_') {
            fhp_buf_addc(b, (char)c);
        } else if (c == ' ') {
            fhp_buf_addc(b, '+');
        } else {
            fhp_buf_addc(b, '%');
            fhp_buf_addc(b, hex[c >> 4]);
            fhp_buf_addc(b, hex[c & 15]);
        }
    }
}

fhp_str fhp_fields_encode(fhp_fields fields, fhp_arena *a) {
    fhp_buf b;
    size_t i;
    if (!a || fields.len == 0) return FHP_EMPTY;
    fhp_buf_init(&b, a, 64);
    for (i = 0; i < fields.len; i++) {
        if (i) fhp_buf_addc(&b, '&');
        url_encode(&b, fields.items[i].name);
        fhp_buf_addc(&b, '=');
        url_encode(&b, fields.items[i].value);
    }
    return fhp_buf_str(&b);
}
