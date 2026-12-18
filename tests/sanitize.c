/* Sanitize: the cases of SanitizerTests.cs and ArticleAndSanitizerHardeningTests.cs of z3l.FastHtmlParser (the known
 * XSS vectors, the options, linear time on hostile markup, a second pass changes nothing), and the Sanitize() of the
 * conformance pages as the .NET version writes it. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* clock_gettime */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fasthtmlparser.h"
#include "json.h"
#include "testutil.h"

#ifdef _WIN32
#include <windows.h>
#endif

static double now(void) {
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
#endif
}

static int eq(fhp_str s, const char *z) { return s.len == strlen(z) && (s.len == 0 || memcmp(s.ptr, z, s.len) == 0); }

static fhp_str S(const char *html, const fhp_sanitize_options *o, fhp_arena *a) {
    return fhp_sanitize_html(html, strlen(html), o, a);
}

static void check(const char *what, fhp_str got, const char *want) {
    if (!eq(got, want)) fail("sanitize of %s:\n  got:  [%.*s]\n  want: [%s]", what, (int)got.len, got.ptr, want);
}

/* ----- SanitizerTests.KnownCases ----- */

static const char *const known_cases[][2] = {
    {"<script>alert(1)</script>hello", "hello"},
    {"<img src=x onerror=alert(1)>", "<img src=\"x\">"},
    {"<a href=\"javascript:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"JaVaScRiPt:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"jav&#x09;ascript:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"jav&#x0A;ascript:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\" &#14; javascript:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"java script:alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"&#106;&#97;&#118;&#97;&#115;&#99;&#114;&#105;&#112;&#116;&#58;alert(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"vbscript:msgbox(1)\">x</a>", "<a>x</a>"},
    {"<a href=\"data:text/html;base64,PHNjcmlwdD5hbGVydCgxKTwvc2NyaXB0Pg==\">x</a>", "<a>x</a>"},
    {"<svg><style><img src=x onerror=alert(1)></style></svg>", ""},
    {"<svg onload=alert(1)><circle r=1></circle></svg>after", "after"},
    {"<math><mtext><table><mglyph><style><img src=x onerror=alert(1)>", ""},
    {"<noscript><p title=\"</noscript><img src=x onerror=alert(1)>\"></noscript>", ""},
    {"<template><img src=x onerror=1></template>t", "t"},
    {"<title><img src=x onerror=alert(1)></title><style>*{}</style><xmp><script>alert(1)</script></xmp>", ""},
    {"<iframe src=\"https://evil\"></iframe><iframe srcdoc=\"<script>alert(1)</script>\"></iframe>x", "x"},
    {"<form action=\"x\"><input name=a><button>Go</button></form>after", "after"},
    {"<object data=\"x.swf\"></object><embed src=\"x.swf\">e", "e"},
    {"<base href=\"https://evil/\"><meta http-equiv=\"refresh\" content=\"0;url=javascript:alert(1)\"><link "
     "rel=stylesheet href=x>",
     ""},
    {"<div onmouseover=\"alert(1)\" ONCLICK=x OnFocus=y>t</div>", "<div>t</div>"},
    {"<img src=1 alt=\"x`onerror=alert(1)`\">", "<img src=\"1\" alt=\"x`onerror=alert(1)`\">"},
    {"<img src=\"a\" alt='\"><script>alert(1)</script>'>",
     "<img src=\"a\" alt=\"&quot;&gt;&lt;script&gt;alert(1)&lt;/script&gt;\">"},
    {"<p title=\"a\nb\" title=\"second\">x</p>", "<p title=\"a\nb\">x</p>"},
    {"<!-- <img src=x onerror=alert(1)> -->c", "c"},
    {"<![CDATA[<img src=x onerror=alert(1)>]]>d", "<img src=\"x\">]]&gt;d"},
    {"a < b > c &amp; &lt;script&gt; &copy; &nbsp;x", "a &lt; b &gt; c &amp; &lt;script&gt; \xC2\xA9 &nbsp;x"},
    {"<b>unclosed <i>tags", "<b>unclosed <i>tags</i></b>"},
    {"<b><i>bold italic</b> rest</i>", "<b><i>bold italic</i></b> rest"},
    {"<p>one<p>two", "<p>one</p><p>two</p>"},
    {"<ul><li>a<li>b</ul>", "<ul><li>a</li><li>b</li></ul>"},
    {"<table><tr><td>1<td>2</table>", "<table><tr><td>1</td><td>2</td></tr></table>"},
    {"<font color=red face=x size=1>red</font> <center>c</center>",
     "<font color=\"red\" face=\"x\" size=\"1\">red</font> <center>c</center>"},
    {"<x-widget>custom</x-widget>", "custom"},
    {"<img src=\"x\" <script>", ""},
    {"text <img src=x onerror=alert(1)", "text "},
    {"</p></div>stray end tags</b>", "stray end tags"},
    {"<br/><hr/><wbr>", "<br><hr><wbr>"},
    {"<div/>x", "<div></div>x"},
    /* SanitizerAndReadabilityPackageTests */
    {"<p onclick=\"steal()\">Hi <script>alert(1)</script></p>", "<p>Hi </p>"},
    {"<b onclick=\"x()\">bold</b>", "<b>bold</b>"},
};

static void test_known_cases(fhp_arena *a) {
    size_t i;
    for (i = 0; i < sizeof known_cases / sizeof known_cases[0]; i++) {
        check(known_cases[i][0], S(known_cases[i][0], NULL, a), known_cases[i][1]);
        fhp_arena_reset(a);
    }
}

static void test_urls(fhp_arena *a) {
    fhp_doc *doc;
    fhp_sanitize_options o;
    check("relative and allowed schemes",
          S("<a href=\"/rel/path\">r</a><a href=#top>h</a><a href=?q=1>q</a><a href=\"mailto:a@b.c\">m</a>"
            "<a href=\"tel:+123\">t</a><a href=\"https://ok.com/a?b=1&amp;c=2\">ok</a>",
            NULL, a),
          "<a href=\"/rel/path\">r</a><a href=\"#top\">h</a><a href=\"?q=1\">q</a><a href=\"mailto:a@b.c\">m</a>"
          "<a href=\"tel:+123\">t</a><a href=\"https://ok.com/a?b=1&amp;c=2\">ok</a>");

    {
        const char *html = "<a href=\"../x?a=1&amp;b=2\">x</a><img src=\"i.png\" srcset=\"s.png 1x, "
                           "//cdn.example.com/b.png 2x\">";
        doc = fhp_parse_url(html, strlen(html), "https://example.com/blog/post/");
    }
    check("absolute urls", fhp_sanitize(doc, FHP_NONE, NULL, a),
          "<a href=\"https://example.com/blog/x?a=1&amp;b=2\">x</a><img src=\"https://example.com/blog/post/i.png\" "
          "srcset=\"https://example.com/blog/post/s.png 1x, https://cdn.example.com/b.png 2x\">");
    fhp_sanitize_options_init(&o);
    o.absolute_urls = 0;
    check("absolute urls off", fhp_sanitize(doc, FHP_NONE, &o, a),
          "<a href=\"../x?a=1&amp;b=2\">x</a><img src=\"i.png\" srcset=\"s.png 1x, //cdn.example.com/b.png 2x\">");
    fhp_free(doc);

    check("srcset", S("<img srcset=\"a.png 1x, javascript:alert(1) 2x, b.png 3x\">", NULL, a),
          "<img srcset=\"a.png 1x, b.png 3x\">");
    check("srcset, nothing left", S("<img srcset=\"javascript:alert(1) 2x\">", NULL, a), "<img>");

    {
        const char *html = "<img src=\"data:image/png;base64,iVBORw0KGgo=\"><img src=\"data:image/svg+xml;base64,PHN2Zz4=\">";
        check("data images", S(html, NULL, a), "<img><img>");
        o.allow_data_images = 1;
        check("data images allowed", S(html, &o, a), "<img src=\"data:image/png;base64,iVBORw0KGgo=\"><img>");
    }

    {
        const char *html = "<a href=/x>x</a>";
        fhp_sanitize_options rel;
        fhp_sanitize_options_init(&rel);
        rel.link_rel = "nofollow";
        doc = fhp_parse_url(html, strlen(html), "https://example.com/post");
        check("link rel", fhp_sanitize(doc, FHP_NONE, &rel, a), "<a href=\"https://example.com/x\" rel=\"nofollow\">x</a>");
        fhp_free(doc);
    }
    fhp_arena_reset(a);
}

static void test_styles(fhp_arena *a) {
    fhp_sanitize_options o;
    check("style",
          S("<p style=\"color:red;background:url(javascript:alert(1));width:expression(alert(1));font-family: 'Times "
            "New Roman';position:fixed\">s</p>",
            NULL, a),
          "<p style=\"color: red; font-family: 'Times New Roman'\">s</p>");
    check("style escapes", S("<p style=\"color:\\72 ed; behavior:url(x.htc); -moz-binding:url(x)\">s</p>", NULL, a),
          "<p>s</p>");
    check("style comment", S("<p style=\"color: red /* */\">s</p>", NULL, a), "<p>s</p>");
    check("style image-set", S("<p style=\"background-image: image-set('x.png' 1x)\">s</p>", NULL, a), "<p>s</p>");
    fhp_sanitize_options_init(&o);
    fhp_sanitize_remove(&o, FHP_SANITIZE_ATTRIBUTES, "style");
    check("style not allowed", S("<p style=\"color:red\">s</p>", &o, a), "<p>s</p>");
    fhp_sanitize_options_free(&o);
    check("attributes", S("<div ID=a id=b class=c CLASS=d>t</div>", NULL, a), "<div id=\"a\" class=\"c\">t</div>");
    fhp_arena_reset(a);
}

static void test_options(fhp_arena *a) {
    fhp_sanitize_options o, keep_text, forbidden;
    static const char *const tags[] = {"script", "style", "svg",       "math", "template", "noscript",
                                       "xmp",    "plaintext", "base", "meta", "link"};
    size_t i;

    fhp_sanitize_options_init(&o);
    o.allow_data_attributes = 1;
    o.link_rel = "nofollow noopener";
    if (fhp_sanitize_add(&o, FHP_SANITIZE_TAGS, "iframe") != 1) fail("sanitize: add iframe");
    if (fhp_sanitize_add(&o, FHP_SANITIZE_TAGS, "IFRAME") != 0) fail("sanitize: add IFRAME again");
    fhp_sanitize_add(&o, FHP_SANITIZE_ATTRIBUTES, "allowfullscreen");
    if (fhp_sanitize_remove(&o, FHP_SANITIZE_TAGS, "B") != 1) fail("sanitize: remove B");
    if (fhp_sanitize_contains(&o, FHP_SANITIZE_TAGS, "b") || !fhp_sanitize_contains(&o, FHP_SANITIZE_TAGS, "Iframe"))
        fail("sanitize: contains");
    if (!fhp_sanitize_contains(NULL, FHP_SANITIZE_TAGS, "b")) fail("sanitize: the default tags have b");
    check("options",
          S("<iframe src=\"https://www.youtube.com/embed/x\" allowfullscreen srcdoc=\"<b>\"></iframe><b>bold</b>"
            "<span data-id=7 onclick=x>s</span><a href=/x rel=author>l</a><a rel=author>no href</a>",
            &o, a),
          "<iframe src=\"https://www.youtube.com/embed/x\" allowfullscreen></iframe>bold<span data-id=\"7\">s</span>"
          "<a href=\"/x\" rel=\"nofollow noopener\">l</a><a>no href</a>");
    fhp_sanitize_options_free(&o);

    fhp_sanitize_options_init(&keep_text);
    fhp_sanitize_remove(&keep_text, FHP_SANITIZE_REMOVED_WITH_CONTENT, "button");
    check("removed with content, taken out", S("<button>Go</button>", &keep_text, a), "Go");
    fhp_sanitize_options_free(&keep_text);

    fhp_sanitize_options_init(&forbidden);
    for (i = 0; i < sizeof tags / sizeof tags[0]; i++) fhp_sanitize_add(&forbidden, FHP_SANITIZE_TAGS, tags[i]);
    fhp_sanitize_add(&forbidden, FHP_SANITIZE_ATTRIBUTES, "onclick");
    fhp_sanitize_add(&forbidden, FHP_SANITIZE_ATTRIBUTES, "srcdoc");
    check("forbidden tags",
          S("<script>alert(1)</script><style>p{}</style><svg><g></g></svg><p onclick=x srcdoc=y>x</p>", &forbidden, a),
          "<p>x</p>");
    fhp_sanitize_options_free(&forbidden);
    if (fhp_sanitize_count(&forbidden, FHP_SANITIZE_SCHEMES) != 4) fail("sanitize: back to the default schemes");

    {
        const char *html = "<html><body><div id=a onclick=x><p>one</p><script>x</script></div><p>two</p></body></html>";
        fhp_doc *doc = fhp_parse(html, strlen(html));
        fhp_query q = {0};
        q.tag = FHP_TAG_DIV;
        check("a tag", fhp_sanitize(doc, fhp_find(doc, FHP_NONE, &q), NULL, a), "<div id=\"a\"><p>one</p></div>");
        check("a document", fhp_sanitize(doc, FHP_NONE, NULL, a), "<div id=\"a\"><p>one</p></div><p>two</p>");
        check("no tag", fhp_sanitize(doc, 9999, NULL, a), "");
        check("no document", fhp_sanitize(NULL, FHP_NONE, NULL, a), "");
        check("empty", fhp_sanitize_html("", 0, NULL, a), "");
        fhp_free(doc);
    }
    {
        /* an XML declaration at the start: the page is read as HTML, as a browser reads the result */
        const char *html = " <?xml version=\"1.0\"?><p>one<div>two</div>";
        check("xml declaration", S(html, NULL, a), " <p>one</p><div>two</div>");
    }
    fhp_arena_reset(a);
}

/* ----- a second pass changes nothing, and the result has only allowed tags and attributes ----- */

static const char *const pieces[] = {
    "<p>", "</p>", "<div class=\"a\">", "</div>", "<b>", "</b>", "<i>", "</i>", "<a href=\"/x\">",
    "<a href=\"javascript:alert(1)\">", "<a href=\"jav&#x09;ascript:1\">", "<a href=\"  JAVASCRIPT:1\">", "</a>",
    "<img src=x onerror=alert(1)>", "<img src=\"data:text/html,x\">", "<script>alert(1)</script>", "<script>",
    "</script>", "<style>b{}</style>", "<svg><a href=javascript:1>s</a></svg>",
    "<math><mi>x</mi><style><img src=x onerror=1></style></math>", "<table>", "<tr>", "<td>", "</td>", "</table>",
    "<ul>", "<li>", "</ul>", "<!--", "-->", "<!-- c -->", "<![CDATA[", "]]>", "<noscript>", "</noscript>",
    "<template>", "</template>", "<textarea>", "</textarea>", "<title>", "</title>", "<xmp>", "</xmp>",
    "<iframe src=x>", "</iframe>", "<form>", "<input value=\"x\">", "<select><option>o</select>", "<p title=\"",
    "\">", "'", "\"", "<", ">", "&", "&lt;", "&gt;", "&amp;", "&quot;", "&#60;", "&#x3c;", "text", " ", "\n",
    "<span style=\"color:red;background:url(x)\">", "<span style=\"x:expression(1)\">", "</span>", "<p onclick=\"x\">",
    "<div/>", "<br/>", "<x-y>", "</x-y>", "<!doctype html>", "<base href=x>", "<meta charset=x>", "<plaintext>",
    "<object data=x>", "</object>", "<a href=\"&#106;avascript:1\">", "<img srcset=\"a 1x, javascript:1 2x\">",
    "<p/onclick=1>", "<img/src=x/onerror=1>", "<a href=x id=a id=b ID=c>", "<IMG SRC=x ONERROR=1>", "</", "<!",
    "<?xml x?>", "<h1>", "</h1>", "<blockquote>", "</blockquote>", "<code>", "</code>",
};

static unsigned long long rng_state;
static unsigned rnd(unsigned n) {
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)((rng_state >> 33) % n);
}

static int contains_fold(fhp_str s, const char *sub) {
    size_t n = strlen(sub), i, k;
    for (i = 0; i + n <= s.len; i++) {
        for (k = 0; k < n; k++) {
            char c = s.ptr[i + k];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (c != sub[k]) break;
        }
        if (k == n) return 1;
    }
    return 0;
}

/* What our parser sees in the result: allowed elements and attributes only, no script URL, no url() in a style. */
static void check_safe(fhp_str sanitized, const char *input, fhp_arena *a) {
    fhp_doc *doc = fhp_parse(sanitized.ptr, sanitized.len);
    size_t i, count = fhp_doc_len(doc);
    for (i = 0; i < count; i++) {
        fhp_attr_iter it;
        fhp_str name, value, tag = fhp_name(doc, (fhp_node)i);
        char z[64];
        if (tag.len >= sizeof z) {
            fail("sanitize: long tag name from %s", input);
            continue;
        }
        memcpy(z, tag.ptr, tag.len);
        z[tag.len] = 0;
        if (!fhp_sanitize_contains(NULL, FHP_SANITIZE_TAGS, z)) {
            fail("sanitize: <%s> from: %s\n  => %.*s", z, input, (int)sanitized.len, sanitized.ptr);
            continue;
        }
        fhp_attrs_begin(doc, (fhp_node)i, &it);
        while (fhp_attrs_next(&it, &name, &value)) {
            char an[64];
            fhp_str v;
            if (name.len >= sizeof an) {
                fail("sanitize: long attribute from %s", input);
                continue;
            }
            memcpy(an, name.ptr, name.len);
            an[name.len] = 0;
            if (!fhp_sanitize_contains(NULL, FHP_SANITIZE_ATTRIBUTES, an) || (an[0] | 0x20) == 'o')
                fail("sanitize: %s on <%s> from: %s", an, z, input);
            v = fhp_decode_html(value.ptr, value.len, a);
            if (((strcmp(an, "href") == 0 || strcmp(an, "src") == 0 || strcmp(an, "cite") == 0 ||
                  strcmp(an, "srcset") == 0) &&
                 (contains_fold(v, "javascript:") || contains_fold(v, "vbscript:") || contains_fold(v, "data:"))) ||
                (strcmp(an, "style") == 0 &&
                 (contains_fold(v, "url") || contains_fold(v, "expression") || memchr(v.ptr, '\\', v.len))))
                fail("sanitize: %s=\"%.*s\" from: %s", an, (int)v.len, v.ptr, input);
        }
    }
    fhp_free(doc);
}

static void test_random_markup(fhp_arena *a) {
    int cases = 3000, n;
    const char *env = getenv("FHP_FUZZ_CASES");
    char html[4096];
    if (env && atoi(env) > 0) cases = atoi(env);
    rng_state = 20261122;
    for (n = 0; n < cases; n++) {
        size_t len = 0;
        int count = 1 + (int)rnd(24), k;
        fhp_str once, twice;
        for (k = 0; k < count; k++) {
            const char *p = pieces[rnd(sizeof pieces / sizeof pieces[0])];
            size_t pl = strlen(p);
            memcpy(html + len, p, pl);
            len += pl;
        }
        html[len] = 0;
        once = fhp_sanitize_html(html, len, NULL, a);
        check_safe(once, html, a);
        twice = fhp_sanitize_html(once.ptr, once.len, NULL, a);
        if (once.len != twice.len || (once.len && memcmp(once.ptr, twice.ptr, once.len) != 0))
            fail("sanitize: not stable: %s\n  once:  %.*s\n  twice: %.*s", html, (int)once.len, once.ptr,
                 (int)twice.len, twice.ptr);
        fhp_arena_reset(a);
    }
}

/* ----- ArticleAndSanitizerHardeningTests: linear time on hostile markup ----- */

typedef struct sbuf {
    char *p;
    size_t len, cap;
} sbuf;

static void sb_add(sbuf *b, const char *s) {
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1) cap *= 2;
        b->p = (char *)realloc(b->p, cap);
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}

static void sb_repeat(sbuf *b, const char *s, int count) {
    int i;
    for (i = 0; i < count; i++) sb_add(b, s);
}

#define MANY 100000

static void hostile(int which, sbuf *b) {
    switch (which) {
    case 0: sb_repeat(b, "<div>", MANY); sb_add(b, "text, with commas"); sb_repeat(b, "</div>", MANY); break;
    case 1: sb_repeat(b, "<div>x<br>", MANY / 4); sb_repeat(b, "</div>", MANY / 4); break;
    case 2:
        sb_add(b, "<title>A title of the page here</title>");
        sb_repeat(b, "<h2>", MANY); sb_add(b, "x"); sb_repeat(b, "</h2>", MANY);
        break;
    case 3: sb_repeat(b, "<div class=\"author\">", MANY); sb_add(b, "x"); sb_repeat(b, "</div>", MANY); break;
    case 4:
        sb_repeat(b, "<article>", MANY / 4);
        sb_repeat(b, "text of an article, long enough to count. ", 10);
        sb_repeat(b, "</article>", MANY / 4);
        break;
    case 5: sb_repeat(b, "<span>", MANY); sb_add(b, "x"); break;
    case 6: sb_repeat(b, "<p>a", MANY); break;
    case 7: sb_add(b, "<ul>"); sb_repeat(b, "<li>a", MANY); break;
    case 8: sb_repeat(b, "<table><tr><td>a", MANY / 4); break;
    case 9: sb_repeat(b, "<p><td><div>a", MANY / 4); break;
    case 10:
        sb_add(b, "<div>");
        sb_repeat(b, "<div class=\"x\"><p>Some text, with commas, long enough to count as a paragraph.</p></div>",
                  MANY / 4);
        sb_add(b, "</div>");
        break;
    case 11: sb_repeat(b, "<font>", MANY); sb_add(b, "x"); sb_repeat(b, "<p>y", 1000); break;
    }
}

static void test_hostile_markup(fhp_arena *a) {
    static const char *const names[] = {"deep divs", "deep divs with line breaks", "deep headings", "deep bylines",
                                        "deep articles", "deep spans", "unclosed paragraphs", "unclosed list items",
                                        "unclosed cells", "cells out of tables", "many paragraphs",
                                        "unclosed fonts before blocks"};
    int k, slowest = 0;
    double slowest_time = 0;
    for (k = 0; k < 12; k++) {
        sbuf b = {0};
        fhp_doc *doc;
        fhp_str once, twice;
        double t0, t;
        sb_add(&b, "<html><body>");
        hostile(k, &b);
        sb_add(&b, "</body></html>");
        doc = fhp_parse(b.p, b.len);
        t0 = now();
        once = fhp_sanitize(doc, FHP_NONE, NULL, a);
        t = now() - t0;
        /* milliseconds when linear; the quadratic pass of .NET before 1.8.1 took seconds */
        if (t > 2.0) fail("sanitize of %s took %.1f s", names[k], t);
        if (t > slowest_time) {
            slowest_time = t;
            slowest = k;
        }
        twice = fhp_sanitize_html(once.ptr, once.len, NULL, a);
        if (once.len != twice.len || (once.len && memcmp(once.ptr, twice.ptr, once.len) != 0))
            fail("sanitize of %s: not stable", names[k]);
        fhp_free(doc);
        free(b.p);
        fhp_arena_reset(a);
    }
    printf("sanitize: 12 hostile pages, the slowest (%s) in %.0f ms\n", names[slowest], slowest_time * 1000);
}

/* the fixture pages keep their text, have only allowed tags, and a second pass changes nothing */
static void test_fixture_pages(fhp_arena *a) {
    static const char *const fixtures[] = {"quotes/page1", "books/index", "books/product-light-in-the-attic",
                                           "webscraper/allinone", "webscraper/tables"};
    size_t f;
    for (f = 0; f < sizeof fixtures / sizeof fixtures[0]; f++) {
        char path[1024];
        size_t len;
        char *html;
        fhp_doc *doc;
        fhp_str once, twice, before, after;
        fhp_query q = {0};
        snprintf(path, sizeof path, "%s/%s.html", FHP_TESTDATA, fixtures[f]);
        html = read_file(path, &len);
        if (!html) {
            fail("cannot read %s", path);
            continue;
        }
        doc = fhp_parse_url(html, len, "https://example.com/page/");
        once = fhp_sanitize(doc, FHP_NONE, NULL, a);
        check_safe(once, path, a);
        q.tag = FHP_TAG_BODY;
        before = fhp_text(doc, fhp_find(doc, FHP_NONE, &q), a);
        after = fhp_html_to_text(once.ptr, once.len, a);
        if ((double)after.len < (double)before.len * 0.8)
            fail("sanitize of %s: %u bytes of text left of %u", path, (unsigned)after.len, (unsigned)before.len);
        twice = fhp_sanitize_html(once.ptr, once.len, NULL, a);
        if (once.len != twice.len || memcmp(once.ptr, twice.ptr, once.len) != 0)
            fail("sanitize of %s: not stable", path);
        fhp_free(doc);
        free(html);
        fhp_arena_reset(a);
    }
}

void test_sanitize(void) {
    fhp_arena *a = fhp_arena_new(0);
    test_known_cases(a);
    test_urls(a);
    test_styles(a);
    test_options(a);
    test_random_markup(a);
    test_hostile_markup(a);
    test_fixture_pages(a);
    fhp_arena_free(a);
}

/* ----- conformance: the sanitize member of the .NET feature dump ----- */

static int jstr_is(const jvalue *v, fhp_str s) {
    if (v && v->type == J_NULL) return s.len == 0;
    return v && v->type == J_STRING && v->len == s.len && (s.len == 0 || memcmp(v->str, s.ptr, s.len) == 0);
}

static void report(const char *name, const char *field, const jvalue *want, fhp_str got) {
    size_t k = 0, n = want && want->type == J_STRING ? want->len : 0;
    const char *w = n ? want->str : "";
    while (k < n && k < got.len && w[k] == got.ptr[k]) k++;
    fail("%s: sanitize %s differs at byte %u (%u / .NET %u bytes):\n  got:  [%.100s]\n  .net: [%.100s]", name, field,
         (unsigned)k, (unsigned)got.len, (unsigned)n, got.ptr + k, w + k);
}

/* The option sets of Features.cs in tools/conformance. */
static void sanitize_a(fhp_sanitize_options *o) {
    fhp_sanitize_options_init(o);
    o->link_rel = "nofollow noopener";
    fhp_sanitize_remove(o, FHP_SANITIZE_ATTRIBUTES, "style");
    fhp_sanitize_add(o, FHP_SANITIZE_TAGS, "iframe");
    fhp_sanitize_remove(o, FHP_SANITIZE_REMOVED_WITH_CONTENT, "iframe");
    fhp_sanitize_add(o, FHP_SANITIZE_SCHEMES, "ftp");
    fhp_sanitize_remove(o, FHP_SANITIZE_CSS_PROPERTIES, "color");
}

static void sanitize_b(fhp_sanitize_options *o) {
    fhp_sanitize_options_init(o);
    o->allow_data_attributes = 1;
    o->allow_data_images = 1;
    o->absolute_urls = 0;
}

static double sanitize_time;

static int compare_sanitize(const char *name, const fhp_doc *doc, const char *src, size_t len, const jvalue *want,
                            const fhp_sanitize_options *oa, const fhp_sanitize_options *ob, fhp_arena *a,
                            size_t *n_scopes) {
    const jvalue *sz = json_get(want, "sanitize"), *scopes;
    const struct {
        const char *field;
        const fhp_sanitize_options *o;
    } pages[] = {{"page", NULL}, {"pageA", oa}, {"pageB", ob}};
    size_t i;
    int problems = 0;
    fhp_str got;
    double t0;
    if (!sz || sz->type != J_OBJECT) {
        fail("%s: no sanitize", name);
        return 1;
    }
    for (i = 0; i < 3; i++) {
        fhp_arena_reset(a);
        t0 = now();
        got = fhp_sanitize(doc, FHP_NONE, pages[i].o, a);
        sanitize_time += now() - t0;
        if (!jstr_is(json_get(sz, pages[i].field), got)) {
            report(name, pages[i].field, json_get(sz, pages[i].field), got);
            problems++;
        }
    }
    fhp_arena_reset(a);
    got = fhp_sanitize_html(src, len, NULL, a);
    if (!jstr_is(json_get(sz, "text"), got)) {
        report(name, "text", json_get(sz, "text"), got);
        problems++;
    }
    scopes = json_get(sz, "scopes");
    if (!scopes || scopes->type != J_ARRAY) {
        fail("%s: no sanitize scopes", name);
        return problems + 1;
    }
    for (i = 0; i < scopes->count; i++) {
        const jvalue *s = scopes->items[i];
        fhp_node n;
        if (!s || s->type != J_ARRAY || s->count != 2 || s->items[0]->type != J_NUMBER) {
            fail("%s: sanitize scope %u", name, (unsigned)i);
            problems++;
            continue;
        }
        n = (fhp_node)s->items[0]->num;
        fhp_arena_reset(a);
        got = fhp_sanitize(doc, n, NULL, a);
        if (!jstr_is(s->items[1], got)) {
            char field[64];
            snprintf(field, sizeof field, "scope [%d]", n);
            report(name, field, s->items[1], got);
            problems++;
        }
        (*n_scopes)++;
    }
    return problems;
}

void test_sanitize_as_dotnet(void) {
    static const char *const sets[][2] = {
        {"conformance/input", "features/expected-conformance"},
        {"features/input", "features/expected"},
    };
    size_t s, pages = 0, pages_failed = 0, n_scopes = 0, bytes = 0;
    fhp_arena *a = fhp_arena_new(0);
    fhp_sanitize_options oa, ob;
    sanitize_a(&oa);
    sanitize_b(&ob);
    sanitize_time = 0;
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
                if (compare_sanitize(path, doc, src, len, want, &oa, &ob, a, &n_scopes)) pages_failed++;
                fhp_free(doc);
                pages++;
                bytes += len;
            }
            json_free(want);
            free(exp);
            free(src);
            free(names[f]);
        }
        free(names);
    }
    fhp_sanitize_options_free(&oa);
    fhp_sanitize_options_free(&ob);
    fhp_arena_free(a);
    printf("sanitize_as_dotnet: %u pages (%u differ), %u scopes, 3 option sets + text of each page; %.1f ms for the "
           "%u pages x 3 (%.1f MB)\n",
           (unsigned)pages, (unsigned)pages_failed, (unsigned)n_scopes, sanitize_time * 1000, (unsigned)pages,
           bytes / 1e6);
}
