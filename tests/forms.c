/* Tests of fhp_attributes and the forms: the cases of the .NET FormTests and of the Attributes tests of CoreApiTests,
 * and conformance with z3l.FastHtmlParser (.NET) on the feature data (testdata/features, written by
 * tools/conformance/Features.cs; the format is in tools/conformance/README.md). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fasthtmlparser.h"
#include "json.h"
#include "testutil.h"

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) fail("%s:%d: check failed: %s", __FILE__, __LINE__, #cond); \
    } while (0)

static int eq(fhp_str s, const char *z) { return s.len == strlen(z) && (s.len == 0 || memcmp(s.ptr, z, s.len) == 0); }

static fhp_node first(const fhp_doc *doc, int tag) {
    fhp_query q;
    memset(&q, 0, sizeof q);
    q.tag = tag;
    return fhp_find(doc, FHP_NONE, &q);
}

/* "name=value name=value" */
static const char *show(fhp_fields fields) {
    static char buf[4096];
    size_t i, n = 0;
    buf[0] = 0;
    for (i = 0; i < fields.len; i++) {
        int w = snprintf(buf + n, sizeof buf - n, "%s%.*s=%.*s", i ? " " : "", (int)fields.items[i].name.len,
                         fields.items[i].name.ptr, (int)fields.items[i].value.len, fields.items[i].value.ptr);
        if (w < 0 || (size_t)w >= sizeof buf - n) break;
        n += (size_t)w;
    }
    return buf;
}

static void check_fields(const char *what, fhp_fields fields, const char *want) {
    const char *got = show(fields);
    if (strcmp(got, want) != 0) fail("%s:\n  got  \"%s\"\n  want \"%s\"", what, got, want);
}

static void test_attributes_in_source_order(void) {
    static const char page[] =
        "<A HREF=\"/x?a=1&amp;b=2\" Data-Id=5 title='It&#39;s' disabled ID=1 id=2 empty=\"\">x</A>";
    static const char *const names[] = {"href", "data-id", "title", "disabled", "id", "empty"};
    static const char *const values[] = {"/x?a=1&b=2", "5", "It's", "", "1", ""};
    fhp_doc *doc = fhp_parse(page, strlen(page));
    fhp_attrs attrs = fhp_attributes(doc, first(doc, FHP_TAG_A), NULL);
    size_t i;
    CHECK(attrs.len == 6);
    for (i = 0; i < attrs.len && i < 6; i++) {
        if (!eq(attrs.items[i].name, names[i]) || !eq(attrs.items[i].value, values[i]))
            fail("attribute %u: %.*s=%.*s, want %s=%s", (unsigned)i, (int)attrs.items[i].name.len,
                 attrs.items[i].name.ptr, (int)attrs.items[i].value.len, attrs.items[i].value.ptr, names[i], values[i]);
    }
    if (attrs.len == 6) {
        CHECK(eq(attrs.items[0].body, "/x?a=1&amp;b=2"));
        CHECK(!attrs.items[3].has_value);
        CHECK(attrs.items[5].has_value);
        CHECK(eq(attrs.items[3].body, ""));
    }
    fhp_free(doc);
}

static void test_attributes_empty_for_non_elements(void) {
    static const char page[] = "<!DOCTYPE html><!-- <b id=1> --><p>x</p>";
    fhp_doc *doc = fhp_parse(page, strlen(page));
    CHECK(fhp_attributes(doc, first(doc, FHP_TAG_DOCTYPE), NULL).len == 0);
    CHECK(fhp_attributes(doc, first(doc, FHP_TAG_COMMENT), NULL).len == 0);
    CHECK(fhp_attributes(doc, first(doc, FHP_TAG_P), NULL).len == 0);
    CHECK(fhp_attributes(doc, FHP_NONE, NULL).len == 0);
    CHECK(fhp_attributes(NULL, 0, NULL).len == 0);
    fhp_free(doc);
}

static void test_form_action_method_enctype(void) {
    static const char page[] =
        "\n<form id=\"f\" action=\"/login?next=%2F&amp;x=1\" method=\"POST\"><input name=\"a\" value=\"1\"></form>\n"
        "<form><input name=\"b\"></form>";
    fhp_doc *doc = fhp_parse_url(page, strlen(page), "https://example.com/account/page");
    fhp_nodes forms = fhp_forms(doc, FHP_NONE, NULL);
    fhp_doc *nested;
    CHECK(forms.len == 2);
    if (forms.len == 2) {
        CHECK(eq(fhp_form_action(doc, forms.items[0], NULL), "https://example.com/login?next=%2F&x=1"));
        CHECK(eq(fhp_form_method(doc, forms.items[0]), "post"));
        CHECK(eq(fhp_form_enctype(doc, forms.items[0]), "application/x-www-form-urlencoded"));
        CHECK(eq(fhp_form_action(doc, forms.items[1], NULL), "https://example.com/account/page"));
        CHECK(eq(fhp_form_method(doc, forms.items[1]), "get"));
        /* a control gives its form */
        CHECK(fhp_form(doc, first(doc, FHP_TAG_INPUT)) == forms.items[0]);
        CHECK(fhp_form(doc, forms.items[1]) == forms.items[1]);
    }
    CHECK(fhp_form(doc, first(doc, FHP_TAG_BODY)) == FHP_NONE);
    CHECK(fhp_form(doc, FHP_NONE) == FHP_NONE);
    CHECK(fhp_form_fields(doc, FHP_NONE, FHP_NONE, NULL).len == 0);
    CHECK(eq(fhp_form_action(doc, FHP_NONE, NULL), ""));
    CHECK(eq(fhp_form_method(doc, FHP_NONE), ""));
    /* the forms inside a tag */
    CHECK(fhp_forms(doc, first(doc, FHP_TAG_FORM), NULL).len == 0);
    nested = fhp_parse("<div><form></form></div>", 24);
    CHECK(fhp_forms(nested, first(nested, FHP_TAG_DIV), NULL).len == 1);
    fhp_free(nested);
    /* enctype */
    nested = fhp_parse("<form enctype=' Multipart/Form-Data '></form><form enctype=text/plain></form>", 77);
    forms = fhp_forms(nested, FHP_NONE, NULL);
    CHECK(forms.len == 2 && eq(fhp_form_enctype(nested, forms.items[0]), "multipart/form-data") &&
          eq(fhp_form_enctype(nested, forms.items[1]), "text/plain"));
    fhp_free(nested);
    fhp_free(doc);
}

static void test_fields_asp_net_postback(void) {
    static const char page[] =
        "\n<form method=\"post\" action=\"./Default.aspx\" id=\"form1\">\n"
        "  <input type=\"hidden\" name=\"__VIEWSTATE\" id=\"__VIEWSTATE\" value=\"/wEPDwUK&#43;LTk=\" />\n"
        "  <input type=\"hidden\" name=\"__EVENTVALIDATION\" value=\"abc\" />\n"
        "  <input type=\"text\" name=\"txtSearch\" value=\"phone\" />\n"
        "  <input type=\"submit\" name=\"btnSearch\" value=\"Search\" />\n"
        "  <input type=\"submit\" name=\"btnClear\" value=\"Clear\" />\n"
        "</form>";
    fhp_doc *doc = fhp_parse_url(page, strlen(page), "https://example.com/app/Default.aspx");
    fhp_arena *a = fhp_arena_new(0);
    fhp_node form = fhp_form(doc, first(doc, FHP_TAG_FORM));
    fhp_query q;
    fhp_node button;
    fhp_fields fields;
    check_fields("postback", fhp_form_fields(doc, form, FHP_NONE, a),
                 "__VIEWSTATE=/wEPDwUK+LTk= __EVENTVALIDATION=abc txtSearch=phone");
    memset(&q, 0, sizeof q);
    q.tag = FHP_TAG_INPUT;
    q.attr = "name";
    q.attr_value = "btnSearch";
    button = fhp_find(doc, FHP_NONE, &q);
    fields = fhp_form_fields(doc, form, button, a);
    check_fields("postback with the button", fields,
                 "__VIEWSTATE=/wEPDwUK+LTk= __EVENTVALIDATION=abc txtSearch=phone btnSearch=Search");
    CHECK(eq(fhp_fields_encode(fields, a),
             "__VIEWSTATE=%2FwEPDwUK%2BLTk%3D&__EVENTVALIDATION=abc&txtSearch=phone&btnSearch=Search"));
    fhp_arena_free(a);
    fhp_free(doc);
}

static void test_fields_rules(void) {
    static const char page[] =
        "\n<form id=\"f\">\n"
        "  <input name=\"noValue\"><input value=\"no name\"><input name=\"off\" disabled value=\"x\">\n"
        "  <input type=\"checkbox\" name=\"c1\" checked><input type=\"checkbox\" name=\"c2\" value=\"yes\" checked>\n"
        "  <input type=\"checkbox\" name=\"c3\" value=\"no\">\n"
        "  <input type=\"radio\" name=\"r\" value=\"1\" checked><input type=\"radio\" name=\"r\" value=\"2\" checked>\n"
        "  <select name=\"s1\"><option disabled>a<option value=\"b\">B</select>\n"
        "  <select name=\"s2\"><option>a<option selected>  b  c  <option selected>d</select>\n"
        "  <select name=\"s3\" multiple><option selected>a<option>b<option selected value=\"c\">C</select>\n"
        "  <select name=\"s4\" size=\"3\"><option>a</select>\n"
        "  <select name=\"s5\"><optgroup disabled><option selected>a</optgroup></select>\n"
        "  <textarea name=\"t\">\nline1\nline2 &amp; more</textarea>\n"
        "  <fieldset disabled><legend><input name=\"inLegend\" value=\"1\"></legend><input name=\"inFieldset\" "
        "value=\"2\"></fieldset>\n"
        "  <input type=\"file\" name=\"file\"><input type=\"reset\" name=\"reset\"><button name=\"b\">B</button>\n"
        "</form>\n"
        "<input name=\"outside\" value=\"o\" form=\"f\"><input name=\"other\" value=\"x\" form=\"missing\">";
    fhp_doc *doc = fhp_parse(page, strlen(page));
    fhp_node form = first(doc, FHP_TAG_FORM);
    check_fields("rules", fhp_form_fields(doc, form, FHP_NONE, NULL),
                 "noValue= c1=on c2=yes r=2 s1=b s2=d s3=a s3=c t=line1\r\nline2 & more inLegend=1 outside=o");
    fhp_free(doc);
}

static void check_page(const char *html, const char *want) {
    fhp_doc *doc = fhp_parse(html, strlen(html));
    check_fields(html, fhp_form_fields(doc, fhp_form(doc, first(doc, FHP_TAG_FORM)), FHP_NONE, NULL), want);
    fhp_free(doc);
}

/* Where AngleSharp 1.x differs from the HTML standard and browsers (the .NET tests check these against the
   standard). */
static void test_fields_as_the_standard_says(void) {
    /* value sanitization: text fields drop line breaks; email and url also trim whitespace */
    check_page("<form><input type=\"email\" name=\"e\" value=\"  a@b.c  \"><input type=\"url\" name=\"u\" value=\" "
               "http://x/ \"><input name=\"t\" value=\"a&#10;b\"></form>",
               "e=a@b.c u=http://x/ t=ab");
    /* line breaks are sent as CR LF in every value, not only in a textarea */
    check_page("<form><input type=\"hidden\" name=\"h\" value=\"l1&#10;l2\"></form>", "h=l1\r\nl2");
    /* a control outside the form with form="id" belongs to it */
    check_page("<form id=\"f\"><input name=\"in\" value=\"1\"></form><input name=\"out\" value=\"2\" form=\"f\">"
               "<textarea name=\"ta\" form=\"f\">x</textarea>",
               "in=1 out=2 ta=x");
    /* an empty name is left out; so is an <input type=button>, which is never a submitter */
    check_page("<form><input name=\"\" value=\"nameless\"><input type=\"button\" name=\"x\" value=\"X\">"
               "<input name=\"n\" value=\"5\"></form>",
               "n=5");
}

/* The snippets the .NET tests compare with AngleSharp's form submission; the results here are AngleSharp's. */
static void test_fields_snippets(void) {
    static const char *const cases[][5] = {
        {"<form method=\"post\"><input name=\"a\" value=\"1\"><input type=\"hidden\" name=\"h\" value=\"x&amp;y\">"
         "<input name=\"sp\" value=\"a b+c\"></form>",
         "a=1 h=x&y sp=a b+c"},
        {"<form method=\"post\"><input type=\"checkbox\" name=\"c\" checked><input type=\"checkbox\" name=\"c\" "
         "value=\"2\" checked><input type=\"checkbox\" name=\"d\"></form>",
         "c=on c=2"},
        {"<form method=\"post\"><input type=\"radio\" name=\"r\" value=\"1\" checked><input type=\"radio\" name=\"r\" "
         "value=\"2\"><input type=\"radio\" name=\"q\" value=\"x\" checked><input type=\"radio\" name=\"q\" "
         "value=\"y\" "
         "checked></form>",
         "r=1 q=y"},
        {"<form method=\"post\"><select name=\"s\"><option>one<option>two</select><select name=\"t\"><option "
         "value=\"1\">x<option value=\"2\" selected>y</select></form>",
         "s=one t=2"},
        {"<form method=\"post\"><select name=\"m\" multiple><option selected>a<option>b<option selected>c</select>"
         "<select name=\"e\"></select></form>",
         "m=a m=c"},
        {"<form method=\"post\"><select name=\"d\"><option disabled>a<option>b</select><select name=\"g\"><optgroup "
         "label=\"x\" disabled><option>a</optgroup><option>b</select></form>",
         "d=b g=b"},
        {"<form method=\"post\"><select name=\"z\" size=\"4\"><option>a<option>b</select><select name=\"w\"><option "
         "selected disabled>a<option>b</select></form>",
         ""},
        {"<form method=\"post\"><textarea name=\"t\">  first&lt;b&gt;</textarea><textarea name=\"u\">\nx\r\ny"
         "</textarea></form>",
         "t=  first<b> u=x\r\ny"},
        {"<form method=\"post\"><fieldset disabled><input name=\"a\" value=\"1\"><legend><input name=\"b\" "
         "value=\"2\"></legend></fieldset><fieldset><input name=\"c\" disabled value=\"3\"><input name=\"d\" "
         "value=\"4\"></fieldset></form>",
         "b=2 d=4"},
        {"<form method=\"post\"><fieldset disabled><legend>t</legend><legend><input name=\"second\" value=\"1\">"
         "</legend></fieldset></form>",
         ""},
        {"<form method=\"post\"><input name=\"a\" value=\"1\" form=\"nowhere\"><input name=\"b\" value=\"2\"></form>",
         "b=2"},
        {"<form method=\"post\"><input type=\"submit\" name=\"s\" value=\"Go\"><input type=\"image\" name=\"i\">"
         "<input type=\"file\" name=\"f\"><button name=\"b\" value=\"v\">B</button><input type=\"reset\" name=\"r\" "
         "value=\"R\"></form>",
         "", "s=Go", "i.x=0 i.y=0", "b=v"},
        {"<form method=\"post\"><input type=\"weird\" name=\"w\" value=\"v\"><input name=\"\xC3\xBC\x6E\xC3\xAF\" "
         "value=\"\xD0\xB7\xD0\xBD\xD0\xB0\xD1\x87\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5\"><input type=\"number\" "
         "name=\"n\" value=\"5\"></form>",
         "w=v \xC3\xBC\x6E\xC3\xAF=\xD0\xB7\xD0\xBD\xD0\xB0\xD1\x87\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5 n=5"},
    };
    fhp_arena *a = fhp_arena_new(0);
    size_t k, i;
    for (k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        char page[2048];
        fhp_doc *doc;
        fhp_node form;
        fhp_nodes controls;
        size_t buttons = 0;
        snprintf(page, sizeof page, "<!DOCTYPE html><html><body>%s</body></html>", cases[k][0]);
        doc = fhp_parse_url(page, strlen(page), "https://example.com/");
        form = fhp_form(doc, first(doc, FHP_TAG_FORM));
        check_fields(cases[k][0], fhp_form_fields(doc, form, FHP_NONE, a), cases[k][1]);
        /* Fields(submitter) for each button, input type=submit and input type=image in order */
        controls = fhp_form_controls(doc, form, a);
        for (i = 0; i < controls.len; i++) {
            fhp_node c = controls.items[i];
            fhp_str type = fhp_attr(doc, c, "type", a);
            if (fhp_tag(doc, c) != FHP_TAG_BUTTON && !eq(type, "submit") && !eq(type, "image")) continue;
            buttons++;
            if (buttons + 1 >= 5 || !cases[k][buttons + 1]) {
                fail("%s: more buttons than expected", cases[k][0]);
                break;
            }
            check_fields(cases[k][0], fhp_form_fields(doc, fhp_form(doc, c), c, a), cases[k][buttons + 1]);
        }
        if (buttons + 2 < 5 && cases[k][buttons + 2]) fail("%s: %u buttons", cases[k][0], (unsigned)buttons);
        fhp_free(doc);
        fhp_arena_reset(a);
    }
    fhp_arena_free(a);
}

static void test_fields_login_page(void) {
    char path[1024];
    size_t len;
    char *html;
    fhp_doc *doc;
    fhp_fields fields;
    snprintf(path, sizeof path, "%s/quotes/login.html", FHP_TESTDATA);
    html = read_file(path, &len);
    if (!html) {
        printf("forms: no %s, the login page is skipped\n", path);
        return;
    }
    doc = fhp_parse_url(html, len, "https://quotes.toscrape.com/login");
    fields = fhp_form_fields(doc, first(doc, FHP_TAG_FORM), FHP_NONE, NULL);
    CHECK(fields.len == 3);
    if (fields.len == 3) {
        CHECK(eq(fields.items[0].name, "csrf_token") && fields.items[0].value.len > 10);
        CHECK(eq(fields.items[1].name, "username") && eq(fields.items[1].value, ""));
        CHECK(eq(fields.items[2].name, "password") && eq(fields.items[2].value, ""));
    }
    fhp_free(doc);
    free(html);
}

static void test_fields_encode(void) {
    static const fhp_field items[] = {{{"a b", 3}, {"x+y&z=~*", 8}}, {{"\xC3\xBC", 2}, {"-._", 3}}};
    fhp_fields fields;
    fhp_arena *a = fhp_arena_new(0);
    fields.items = items;
    fields.len = 2;
    CHECK(eq(fhp_fields_encode(fields, a), "a+b=x%2By%26z%3D~%2A&%C3%BC=-._"));
    fields.len = 0;
    CHECK(eq(fhp_fields_encode(fields, a), ""));
    fhp_arena_free(a);
}

void test_forms(void) {
    test_attributes_in_source_order();
    test_attributes_empty_for_non_elements();
    test_form_action_method_enctype();
    test_fields_asp_net_postback();
    test_fields_rules();
    test_fields_as_the_standard_says();
    test_fields_snippets();
    test_fields_login_page();
    test_fields_encode();
}

/* ----- conformance ----- */

static int jstr_eq(const jvalue *v, fhp_str s) {
    return v && v->type == J_STRING && v->len == s.len && (s.len == 0 || memcmp(v->str, s.ptr, s.len) == 0);
}

static int jint_eq(const jvalue *v, long long x) { return v && v->type == J_NUMBER && v->num == (double)x; }

static int jarray(const jvalue *v, size_t count) { return v && v->type == J_ARRAY && v->count == count; }

/* [[name, value], ...] */
static int fields_eq(const jvalue *want, fhp_fields got) {
    size_t i;
    if (!want || want->type != J_ARRAY || want->count != got.len) return 0;
    for (i = 0; i < got.len; i++) {
        const jvalue *f = want->items[i];
        if (!jarray(f, 2) || !jstr_eq(f->items[0], got.items[i].name) || !jstr_eq(f->items[1], got.items[i].value))
            return 0;
    }
    return 1;
}

static void describe(const jvalue *v, char *buf, size_t size) {
    if (v)
        json_print(v, buf, size);
    else
        snprintf(buf, size, "(missing)");
}

/* One page: the problems found (each one reported). */
static int compare_page(const char *name, const fhp_doc *doc, const jvalue *want, fhp_arena *a, size_t *n_attrs,
                        size_t *n_forms, size_t *n_form_of) {
    const jvalue *attributes = json_get(want, "attributes"), *forms = json_get(want, "forms"),
                 *form_of = json_get(want, "formOf");
    char buf[2048];
    size_t i, j, k;
    int problems = 0;
    fhp_nodes got_forms;

    if (!attributes || attributes->type != J_ARRAY || !forms || forms->type != J_ARRAY || !form_of ||
        form_of->type != J_ARRAY) {
        fail("%s: no attributes / forms / formOf", name);
        return 1;
    }

    /* attributes: [tag, [[name, value, body, hasValue], ...]] for every tag with attributes */
    for (i = 0, j = 0; i < fhp_doc_len(doc) && problems < 10; i++) {
        fhp_attrs got;
        const jvalue *row, *list;
        fhp_arena_reset(a);
        got = fhp_attributes(doc, (fhp_node)i, a);
        if (got.len == 0) continue;
        row = j < attributes->count ? attributes->items[j] : NULL;
        j++;
        list = jarray(row, 2) ? row->items[1] : NULL;
        if (!row || !jint_eq(row->items[0], (long long)i) || !list || list->type != J_ARRAY || list->count != got.len) {
            describe(row, buf, sizeof buf);
            fail("%s: attributes of [%u] (%u of them), .NET: %s", name, (unsigned)i, (unsigned)got.len, buf);
            problems++;
            continue;
        }
        for (k = 0; k < got.len; k++) {
            const jvalue *e = list->items[k];
            const fhp_attribute *g = &got.items[k];
            if (!jarray(e, 4) || !jstr_eq(e->items[0], g->name) || !jstr_eq(e->items[1], g->value) ||
                !jstr_eq(e->items[2], g->body) || e->items[3]->type != J_BOOL ||
                e->items[3]->b != (g->has_value != 0)) {
                describe(e, buf, sizeof buf);
                fail("%s: [%u] attribute %u: [\"%.*s\", \"%.*s\", \"%.*s\", %d], .NET: %s", name, (unsigned)i,
                     (unsigned)k, (int)g->name.len, g->name.ptr, (int)g->value.len, g->value.ptr, (int)g->body.len,
                     g->body.ptr, g->has_value, buf);
                problems++;
            }
        }
    }
    if (j != attributes->count) {
        fail("%s: %u tags with attributes, .NET: %u", name, (unsigned)j, (unsigned)attributes->count);
        problems++;
    }
    *n_attrs += attributes->count;

    /* forms */
    fhp_arena_reset(a);
    got_forms = fhp_forms(doc, FHP_NONE, a);
    if (got_forms.len != forms->count) {
        fail("%s: %u forms, .NET: %u", name, (unsigned)got_forms.len, (unsigned)forms->count);
        problems++;
    }
    for (i = 0; i < got_forms.len && i < forms->count; i++) {
        fhp_node form = got_forms.items[i];
        const jvalue *e = forms->items[i];
        const jvalue *controls = json_get(e, "controls"), *by = json_get(e, "fieldsBySubmitter");
        fhp_nodes got_controls = fhp_form_controls(doc, form, a);
        fhp_fields fields = fhp_form_fields(doc, form, FHP_NONE, a);
        if (!jint_eq(json_get(e, "tag"), form) || !jstr_eq(json_get(e, "action"), fhp_form_action(doc, form, a)) ||
            !jstr_eq(json_get(e, "method"), fhp_form_method(doc, form)) ||
            !jstr_eq(json_get(e, "enctype"), fhp_form_enctype(doc, form))) {
            fhp_str action = fhp_form_action(doc, form, a);
            describe(e, buf, sizeof buf);
            fail("%s: form [%d]: %.*s %.*s %.*s\n  .net: %s", name, form, (int)action.len, action.ptr,
                 (int)fhp_form_method(doc, form).len, fhp_form_method(doc, form).ptr,
                 (int)fhp_form_enctype(doc, form).len, fhp_form_enctype(doc, form).ptr, buf);
            problems++;
        }
        if (!jarray(controls, got_controls.len) || !jarray(by, got_controls.len)) {
            describe(controls, buf, sizeof buf);
            fail("%s: form [%d]: %u controls, .NET: %s", name, form, (unsigned)got_controls.len, buf);
            problems++;
            continue;
        }
        if (!fields_eq(json_get(e, "fields"), fields)) {
            describe(json_get(e, "fields"), buf, sizeof buf);
            fail("%s: form [%d] fields: %s\n  .net: %s", name, form, show(fields), buf);
            problems++;
        }
        for (k = 0; k < got_controls.len; k++) {
            fhp_node c = got_controls.items[k];
            const jvalue *pair = by->items[k];
            fhp_fields with = fhp_form_fields(doc, form, c, a);
            if (!jint_eq(controls->items[k], c) || !jarray(pair, 2) || !jint_eq(pair->items[0], c) ||
                !fields_eq(pair->items[1], with)) {
                describe(pair, buf, sizeof buf);
                fail("%s: form [%d] control [%d] fields: %s\n  .net: %s", name, form, c, show(with), buf);
                problems++;
            }
        }
    }
    *n_forms += forms->count;

    /* formOf: [tag, form tag] for every tag with a form */
    for (i = 0, j = 0; i < fhp_doc_len(doc); i++) {
        fhp_node f = fhp_form(doc, (fhp_node)i);
        const jvalue *row;
        if (f == FHP_NONE) continue;
        row = j < form_of->count ? form_of->items[j] : NULL;
        j++;
        if (!jarray(row, 2) || !jint_eq(row->items[0], (long long)i) || !jint_eq(row->items[1], f)) {
            describe(row, buf, sizeof buf);
            fail("%s: the form of [%u] is [%d], .NET: %s", name, (unsigned)i, f, buf);
            problems++;
            break;
        }
    }
    if (j != form_of->count) {
        fail("%s: %u tags with a form, .NET: %u", name, (unsigned)j, (unsigned)form_of->count);
        problems++;
    }
    *n_form_of += form_of->count;
    return problems;
}

/* Two sets of pages: the parser's conformance pages and the pages made from the .NET feature tests. */
void test_features_as_dotnet(void) {
    static const char *const sets[][2] = {
        {"conformance/input", "features/expected-conformance"},
        {"features/input", "features/expected"},
    };
    size_t s, pages = 0, n_attrs = 0, n_forms = 0, n_form_of = 0, pages_failed = 0;
    fhp_arena *a = fhp_arena_new(0);
    for (s = 0; s < 2; s++) {
        char dir[1024], path[1024];
        size_t count, f;
        char **names;
        snprintf(dir, sizeof dir, "%s/%s", FHP_TESTDATA, sets[s][1]);
        names = list_dir(dir, ".json", &count);
        if (count == 0) fail("no expected data in %s", dir);
        for (f = 0; f < count; f++) {
            size_t len, elen;
            char *src, *exp;
            jvalue *want;
            fhp_doc *doc;
            snprintf(path, sizeof path, "%s/%s/%s.html", FHP_TESTDATA, sets[s][0], names[f]);
            src = read_file(path, &len);
            snprintf(path, sizeof path, "%s/%s.json", dir, names[f]);
            exp = read_file(path, &elen);
            want = exp ? json_parse(exp, elen) : NULL;
            if (!src || !want || want->type != J_OBJECT) {
                fail("%s: cannot read the page or the expected data", path);
            } else {
                doc = fhp_parse_url(src, len, PAGE_URL);
                if (compare_page(path, doc, want, a, &n_attrs, &n_forms, &n_form_of)) pages_failed++;
                fhp_free(doc);
                pages++;
            }
            json_free(want);
            free(exp);
            free(src);
            free(names[f]);
        }
        free(names);
    }
    fhp_arena_free(a);
    printf("features_as_dotnet: %u pages (%u differ): %u tags with attributes, %u forms, %u tags with a form\n",
           (unsigned)pages, (unsigned)pages_failed, (unsigned)n_attrs, (unsigned)n_forms, (unsigned)n_form_of);
}
