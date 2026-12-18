/* Markdown: the cases of MarkdownTests.cs and MarkdownHardeningTests.cs of z3l.FastHtmlParser, the saved Markdown of
 * the fixture pages, and the Markdown of the conformance pages as the .NET version writes it. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* clock_gettime */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fasthtmlparser.h"
#include "json.h"
#include "markdown_cases.h"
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

static void check(const char *what, fhp_str got, const char *want) {
    if (!eq(got, want)) fail("markdown of %s:\n  got:  [%.*s]\n  want: [%s]", what, (int)got.len, got.ptr, want);
}

static fhp_node first(const fhp_doc *doc, int tag) {
    fhp_query q = {0};
    q.tag = tag;
    return fhp_find(doc, FHP_NONE, &q);
}

static fhp_node last(const fhp_doc *doc, int tag, fhp_arena *a) {
    fhp_query q = {0};
    fhp_nodes all;
    q.tag = tag;
    all = fhp_find_all(doc, FHP_NONE, &q, a);
    return all.len ? all.items[all.len - 1] : FHP_NONE;
}

/* A growable string for the big pages of the hardening tests. */
typedef struct sbuf {
    char *p;
    size_t len, cap;
} sbuf;

static void sb_add(sbuf *b, const char *s, size_t n) {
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

static void sb_adds(sbuf *b, const char *s) { sb_add(b, s, strlen(s)); }

static void sb_repeat(sbuf *b, const char *s, int count) {
    size_t n = strlen(s);
    int i;
    for (i = 0; i < count; i++) sb_add(b, s, n);
}

/* ----- MarkdownTests ----- */

static void test_cases(fhp_arena *a) {
    size_t k;
    for (k = 0; k < sizeof markdown_cases / sizeof markdown_cases[0]; k++) {
        const char *html = markdown_cases[k][1], *want = markdown_cases[k][2];
        char what[160];
        fhp_doc *doc;
        snprintf(what, sizeof what, "%s #%u", markdown_cases[k][0], (unsigned)k);
        check(what, fhp_html_to_markdown(html, strlen(html), 0, a), want);
        doc = fhp_parse(html, strlen(html));
        check(what, fhp_markdown(doc, FHP_NONE, 0, a), want);
        fhp_free(doc);
    }
}

static void test_api(fhp_arena *a) {
    const char *html = "<div id=\"d\"><h2>Title</h2><p>Some <a href=\"/x\">link</a> and <img src=\"i.png\" alt=\"pic\"></p>\n"
                       "<ul><li>a</li><li>b</li></ul>\n"
                       "<table><tr><th>k</th><th>v</th></tr><tr><td>1</td><td>2</td></tr></table><br></div>";
    fhp_doc *doc = fhp_parse(html, strlen(html));
    fhp_str whole;
    check("h2", fhp_markdown(doc, first(doc, FHP_TAG_H2), 0, a), "## Title");
    check("a", fhp_markdown(doc, first(doc, FHP_TAG_A), 0, a), "[link](/x)");
    check("img", fhp_markdown(doc, first(doc, FHP_TAG_IMG), 0, a), "![pic](i.png)");
    check("p", fhp_markdown(doc, first(doc, FHP_TAG_P), 0, a), "Some [link](/x) and ![pic](i.png)");
    check("ul", fhp_markdown(doc, first(doc, FHP_TAG_UL), 0, a), "- a\n- b");
    check("last li", fhp_markdown(doc, last(doc, FHP_TAG_LI, a), 0, a), "- b");
    check("table", fhp_markdown(doc, first(doc, FHP_TAG_TABLE), 0, a), "| k | v |\n| --- | --- |\n| 1 | 2 |");
    check("last td", fhp_markdown(doc, last(doc, FHP_TAG_TD, a), 0, a), "2");
    check("br", fhp_markdown(doc, first(doc, FHP_TAG_BR), 0, a), "");

    /* the document is the sum of its parts */
    whole = fhp_markdown(doc, FHP_NONE, 0, a);
    {
        fhp_str div = fhp_markdown(doc, first(doc, FHP_TAG_DIV), 0, a);
        if (div.len == 0 || div.len != whole.len || memcmp(div.ptr, whole.ptr, div.len) != 0)
            fail("markdown of the div is not that of the document");
    }
    if (whole.len < 30 || memcmp(whole.ptr, "## Title\n\nSome [link](/x)", 25) != 0) fail("markdown of the document");
    fhp_free(doc);

    /* nothing */
    check("NULL document", fhp_markdown(NULL, FHP_NONE, 0, a), "");
    check("empty html", fhp_html_to_markdown("", 0, 0, a), "");
    check("<br/>", fhp_html_to_markdown("<br/>", 5, 0, a), "");
    check("spaces", fhp_html_to_markdown(" \n ", 3, 0, a), "");
    check("a comment", fhp_html_to_markdown("<!-- only a comment -->", 23, 0, a), "");
    doc = fhp_parse("", 0);
    check("empty document", fhp_markdown(doc, FHP_NONE, 0, a), "");
    fhp_free(doc);
    doc = fhp_parse("<p><!-- c --></p>", 17);
    check("comment", fhp_markdown(doc, first(doc, FHP_TAG_COMMENT), 0, a), "");
    check("a tag that is not there", fhp_markdown(doc, 99, 0, a), "");
    fhp_free(doc);

    /* the head is not shown, but a title asked for gives its text */
    html = "<html><head><title>The &amp; title</title><script>var x;</script></head><body><p>body</p></body></html>";
    doc = fhp_parse(html, strlen(html));
    check("page with a head", fhp_markdown(doc, FHP_NONE, 0, a), "body");
    check("head", fhp_markdown(doc, first(doc, FHP_TAG_HEAD), 0, a), "");
    check("title", fhp_markdown(doc, first(doc, FHP_TAG_TITLE), 0, a), "The & title");
    fhp_free(doc);

    /* a document parsed in place */
    html = "junk<h1>Title</h1><p>text &amp; more</p>junk";
    doc = fhp_parse_borrowed(html + 4, strlen(html) - 8, NULL);
    check("borrowed", fhp_markdown(doc, FHP_NONE, 0, a), "# Title\n\ntext & more");
    fhp_free(doc);

    /* the document's own arena */
    doc = fhp_parse("<b>x</b>", 8);
    check("NULL arena", fhp_markdown(doc, FHP_NONE, 0, NULL), "**x**");
    fhp_free(doc);
}

static void test_options(fhp_arena *a) {
    const char *html = "<p>See <a href=\"/a\" title=\"t\">the <b>link</b></a> and <img src=\"i.png\" alt=\"pic\">.</p><a "
                       "href=\"/c\"><img src=\"c.png\"></a>";
    fhp_doc *doc = fhp_parse(html, strlen(html));
    check("options: none", fhp_markdown(doc, FHP_NONE, 0, a),
          "See [the **link**](/a \"t\") and ![pic](i.png).\n\n[![](c.png)](/c)");
    check("options: no links", fhp_markdown(doc, FHP_NONE, FHP_MARKDOWN_NO_LINKS, a),
          "See the **link** and ![pic](i.png).\n\n![](c.png)");
    check("options: no images", fhp_markdown(doc, FHP_NONE, FHP_MARKDOWN_NO_IMAGES, a),
          "See [the **link**](/a \"t\") and .");
    check("options: neither", fhp_markdown(doc, FHP_NONE, FHP_MARKDOWN_NO_LINKS | FHP_MARKDOWN_NO_IMAGES, a),
          "See the **link** and .");
    check("options: p", fhp_markdown(doc, first(doc, FHP_TAG_P), FHP_MARKDOWN_NO_LINKS | FHP_MARKDOWN_NO_IMAGES, a),
          "See the **link** and .");
    fhp_free(doc);
}

static void test_absolute_links(fhp_arena *a) {
    const char *html = "<a href='/a?x=1&amp;y=2'>root</a> <a href='b.html'>relative</a> <img src='i.png'> <a "
                       "href='https://other.example/x'>other</a> <a href='#top'>top</a> <a href='#'>none</a>";
    fhp_doc *doc = fhp_parse_url(html, strlen(html), "https://example.com/dir/page.html");
    check("absolute links", fhp_markdown(doc, FHP_NONE, 0, a),
          "[root](https://example.com/a?x=1&y=2) [relative](https://example.com/dir/b.html) "
          "![](https://example.com/dir/i.png) [other](https://other.example/x) "
          "[top](https://example.com/dir/page.html#top) none");
    fhp_free(doc);
    check("links without a page URL", fhp_html_to_markdown(html, strlen(html), 0, a),
          "[root](/a?x=1&y=2) [relative](b.html) ![](i.png) [other](https://other.example/x) [top](#top) none");
}

/* "%20" for a space and "%5C" for a backslash, as the Markdown writes the address */
static const char *as_written(fhp_str link, char *buf, size_t size) {
    size_t i, n = 0;
    for (i = 0; i < link.len && n + 4 < size; i++) {
        if (link.ptr[i] == ' ') {
            memcpy(buf + n, "%20", 3);
            n += 3;
        } else if (link.ptr[i] == '\\') {
            memcpy(buf + n, "%5C", 3);
            n += 3;
        } else {
            buf[n++] = link.ptr[i];
        }
    }
    buf[n] = 0;
    return buf;
}

/* A plain path is made absolute without the URL parser, any other link with it, as fhp_href does: both ways have to
   give the same address for every link and every page URL. */
static void test_links_are_those_of_href(fhp_arena *a) {
    static const char *const pages[] = {
        "https://example.com", "https://example.com/", "https://example.com/dir/page.html", "https://example.com/dir/",
        "https://example.com/a/b/c?q=1#frag", "http://EXAMPLE.com:8080/Dir/Page",
        "https://example.com/caf%C3%A9/my%20page.html", "https://example.com/dir/(x)/page", "https://user@example.com/a/",
        "file:///C:/dir/page.html", "about:blank", "not a url", "",
    };
    static const char *const links[] = {
        "b.html", "/a/b", "a/b/c.html?x=1&y=2#top", "/", "/a/", "a", "a.b.c/d-e_f~g", "/search?q=a+b,c;d", "x#f",
        "/a?b#c", "page-2.html", "catalogue/category/books_1/index.html",
        "media/cache/2c/da/2cdad67c44b002e7ead0cc35693c0e8b.jpg",
        /* not plain paths: these are resolved by the URL parser */
        "../up.html", "./here.html", "a/../b", "a/./b", "/a/.hidden", "a//b", "//other.example/x", "?q=1", "#top", "a.",
        "a./b", "a?", "a#", "a%20b", "a b", "a:b", "mailto:x@y.z", "tel:+1-234", "HTTPS://Other.example/X",
        "ftp://f.example/a", "/a\\b", "\xc3\xa9", "a(b)c", "a.?b", "a.#b", "/a/b/", "A/B", "0", "~user/x", "a=b", "a&b",
        "-a", "_a", ".a", "..a",
    };
    size_t p, i, nlinks = sizeof links / sizeof links[0];
    for (p = 0; p < sizeof pages / sizeof pages[0]; p++) {
        sbuf html = {0};
        fhp_doc *doc;
        fhp_str md;
        fhp_query qa = {FHP_TAG_A}, qi = {FHP_TAG_IMG};
        fhp_nodes anchors, images;
        size_t pos = 0;
        for (i = 0; i < nlinks; i++) {
            sb_adds(&html, "<a href=\"");
            sb_adds(&html, links[i]);
            sb_adds(&html, "\">x</a> <img src=\"");
            sb_adds(&html, links[i]);
            sb_adds(&html, "\">\n");
        }
        doc = fhp_parse_url(html.p, html.len, pages[p]);
        md = fhp_markdown(doc, FHP_NONE, 0, a);
        anchors = fhp_find_all(doc, FHP_NONE, &qa, a);
        images = fhp_find_all(doc, FHP_NONE, &qi, a);
        for (i = 0; i < nlinks && anchors.len == nlinks && images.len == nlinks; i++) {
            char want[512], buf[400];
            size_t k, end;
            for (k = 0; k < 2; k++) {
                fhp_str link = k == 0 ? fhp_href(doc, anchors.items[i], a) : fhp_src(doc, images.items[i], a);
                snprintf(want, sizeof want, k == 0 ? "[x](%s)" : "![](%s)", as_written(link, buf, sizeof buf));
                end = pos;
                while (end < md.len && md.ptr[end] != ' ' && md.ptr[end] != '\n') end++;
                if (end - pos != strlen(want) || memcmp(md.ptr + pos, want, end - pos) != 0)
                    fail("markdown of %s on %s: [%.*s], want [%s]", links[i], pages[p], (int)(end - pos), md.ptr + pos,
                         want);
                pos = end + 1;
            }
        }
        if (anchors.len != nlinks || images.len != nlinks || pos != md.len + 1)
            fail("markdown of the links on %s: %u words too many or few", pages[p], (unsigned)nlinks);
        fhp_free(doc);
        free(html.p);
    }
}

/* Links that net/url does not take and System.Uri does (the addresses as .NET 10 gives them, checked with dotnet): a
   control character, a ':' in the first segment after what is no scheme, and a path kept as written. */
static void test_href_as_system_uri(fhp_arena *a) {
    static const char *const cases[][2] = {
        {"jav\tascript:alert(1)", "https://example.com/catalog/jav\tascript:alert(1)"},
        {"\x0e javascript:alert(1)", "https://example.com/catalog/\x0e javascript:alert(1)"},
        {"java script:alert(1)", "https://example.com/catalog/java script:alert(1)"},
        {"/a b/c(d)", "https://example.com/a b/c(d)"},
        {"a\nb/c", "https://example.com/catalog/a\nb/c"},
        {"x\001y", "https://example.com/catalog/x\001y"},
        {"/p(a)th%28x%29 y", "https://example.com/p(a)th%28x%29 y"},
        {"a b:c", "https://example.com/catalog/a b:c"},
        {"a!b'c*d[e]f", "https://example.com/catalog/a!b'c*d[e]f"},
        {"a b!'*[]", "https://example.com/catalog/a b!'*[]"},
        {"/\xc3\xa9 (x)", "https://example.com/\xc3\xa9 (x)"},
        {"a:b c", "a:b c"},
        {"http ://x", "https://example.com/catalog/http ://x"},
        {"%41 b", "https://example.com/catalog/A b"},
        {"a%2Fb c", "https://example.com/catalog/a%2Fb c"},
        {"a b?q=(1) x#f (g)", "https://example.com/catalog/a b?q=(1) x#f (g)"},
    };
    size_t k;
    for (k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        char html[256];
        fhp_doc *doc;
        snprintf(html, sizeof html, "<a href=\"%s\">x</a>", cases[k][0]);
        doc = fhp_parse_url(html, strlen(html), PAGE_URL);
        check(cases[k][0], fhp_href(doc, 0, a), cases[k][1]);
        fhp_free(doc);
    }
}

/* ----- MarkdownHardeningTests ----- */

#define MANY 100000

typedef void (*page_maker)(sbuf *b);

static void h_deep_quotes(sbuf *b) { sb_repeat(b, "<blockquote>", MANY); sb_adds(b, "x"); sb_repeat(b, "</blockquote>", MANY); }
static void h_deep_lists(sbuf *b) { sb_repeat(b, "<ul><li>", MANY); sb_adds(b, "x"); }
static void h_deep_lists_text(sbuf *b) { sb_repeat(b, "<ol start=999999999><li>a", MANY); }
static void h_deep_definitions(sbuf *b) { sb_repeat(b, "<dl><dd>a", MANY); }
static void h_deep_bold(sbuf *b) { sb_repeat(b, "<b>", MANY); sb_adds(b, "x"); sb_repeat(b, "</b>", MANY); }
static void h_deep_divs(sbuf *b) { sb_repeat(b, "<div>", MANY); sb_adds(b, "x"); sb_repeat(b, "</div>", MANY); }
static void h_headings(sbuf *b) { sb_repeat(b, "<h1>", MANY); sb_adds(b, "x"); }
static void h_pairs(sbuf *b) { sb_adds(b, "<b><i><del><q><sub><sup><a href=x>"); sb_repeat(b, "<p>a</p>", MANY); }
static void h_unclosed_links(sbuf *b) { sb_repeat(b, "<a href=x>y", MANY); }
static void h_line_breaks(sbuf *b) { sb_repeat(b, "<br>", MANY); sb_adds(b, "x"); sb_repeat(b, "<p><br>a<br></p>", MANY); }
static void h_stray_ends(sbuf *b) { sb_repeat(b, "</div></p></b>", MANY); }
static void h_special(sbuf *b) { sb_repeat(b, "&amp;*_[]`<~|\\#-+>1.", MANY); }
static void h_special_starts(sbuf *b) { sb_repeat(b, "<p># - + > 1. ===</p><li>---</li>", MANY); }
static void h_code_spans(sbuf *b) { sb_repeat(b, "<code>`</code><code>a|b</code>", MANY); }
static void h_backticks(sbuf *b) {
    sb_adds(b, "<code>"); sb_repeat(b, "`", MANY); sb_adds(b, "</code><pre>"); sb_repeat(b, "`", MANY);
    sb_adds(b, "\n"); sb_repeat(b, "`\n", MANY); sb_adds(b, "</pre>");
}
static void h_pre_in_pre(sbuf *b) { sb_repeat(b, "<pre>", MANY); sb_adds(b, "x"); }
static void h_table_per_cell(sbuf *b) { sb_repeat(b, "<table><tr><td>", MANY / 4); sb_adds(b, "x"); }
static void h_many_rows(sbuf *b) { sb_adds(b, "<table>"); sb_repeat(b, "<tr><td>a<td>b", MANY); sb_adds(b, "</table>"); }
static void h_wide_cells(sbuf *b) { sb_repeat(b, "<table><tr><td colspan=1000>a<td>b</table>", MANY / 10); }
static void h_wide_tall(sbuf *b) {
    sb_adds(b, "<table><tr>"); sb_repeat(b, "<td rowspan=65534 colspan=1000>a", 50); sb_repeat(b, "<tr><td>c", MANY);
    sb_adds(b, "</table>");
}
static void h_tall_every_row(sbuf *b) { sb_adds(b, "<table>"); sb_repeat(b, "<tr><td rowspan=65534>a<td>b", MANY / 10); sb_adds(b, "</table>"); }
static void h_growing_rows(sbuf *b) {
    int n;
    sb_adds(b, "<table>");
    for (n = 1; n <= 400; n++) {
        sb_adds(b, "<tr>");
        sb_repeat(b, "<td>a", n);
    }
    sb_adds(b, "</table>");
}
static void h_lists_in_cells(sbuf *b) { sb_adds(b, "<table><tr><td>a<td>"); sb_repeat(b, "<ul><li>x", MANY / 10); sb_adds(b, "</table>"); }
static void h_captions(sbuf *b) { sb_adds(b, "<table>"); sb_repeat(b, "<caption>c</caption>", MANY); sb_adds(b, "<tr><td>a<td>b</table>"); }
static void h_images(sbuf *b) { sb_repeat(b, "<img src='a b(c' alt='[x]' title='\"t\"'>", MANY); }
static void h_long_attributes(sbuf *b) {
    sb_adds(b, "<a href=\""); sb_repeat(b, "a(", MANY); sb_adds(b, "\" title=\""); sb_repeat(b, "\"\\", MANY);
    sb_adds(b, "\">x</a>");
}

static void test_hostile_markup(fhp_arena *a) {
    static const struct {
        const char *name;
        page_maker make;
    } hostile[] = {
        {"deep quotes", h_deep_quotes}, {"deep lists", h_deep_lists}, {"deep lists with text", h_deep_lists_text},
        {"deep definitions", h_deep_definitions}, {"deep bold", h_deep_bold}, {"deep divs", h_deep_divs},
        {"headings in headings", h_headings}, {"pairs over many blocks", h_pairs}, {"unclosed links", h_unclosed_links},
        {"line breaks", h_line_breaks}, {"stray end tags", h_stray_ends}, {"special chars", h_special},
        {"special chars at block starts", h_special_starts}, {"code spans", h_code_spans},
        {"long runs of backticks", h_backticks}, {"pre in pre", h_pre_in_pre}, {"a table per cell", h_table_per_cell},
        {"many rows", h_many_rows}, {"wide cells", h_wide_cells}, {"wide and tall cells", h_wide_tall},
        {"a tall cell in every row", h_tall_every_row}, {"rows of growing width", h_growing_rows},
        {"lists in cells", h_lists_in_cells}, {"captions", h_captions}, {"images", h_images},
        {"long attribute values", h_long_attributes},
    };
    size_t k;
    double slowest = 0;
    const char *slowest_name = "";
    for (k = 0; k < sizeof hostile / sizeof hostile[0]; k++) {
        sbuf html = {0};
        fhp_doc *doc;
        fhp_str md, again;
        double t0, t;
        size_t chars;
        hostile[k].make(&html);
        doc = fhp_parse(html.p, html.len);
        t0 = now();
        md = fhp_markdown(doc, FHP_NONE, 0, a);
        again = fhp_markdown(doc, FHP_NONE, 0, a);
        t = now() - t0;
        if (t > slowest) {
            slowest = t;
            slowest_name = hostile[k].name;
        }
        /* "not converted twice in 5 s" there; the pages are all ASCII, so bytes are chars */
        if (t > 5) fail("markdown of %s: %.1f s", hostile[k].name, t);
        chars = html.len;
        if ((double)md.len > 40.0 * (double)chars + 4096)
            fail("markdown of %s: %u chars of HTML gave %u", hostile[k].name, (unsigned)chars, (unsigned)md.len);
        if (md.len != again.len || memcmp(md.ptr, again.ptr, md.len) != 0)
            fail("markdown of %s: two conversions differ", hostile[k].name);
        fhp_free(doc);
        free(html.p);
        fhp_arena_reset(a);
    }
    printf("markdown: %u hostile pages, the slowest (%s) converted twice in %.0f ms\n",
           (unsigned)(sizeof hostile / sizeof hostile[0]), slowest_name, slowest * 1000);
}

static size_t count_lines(fhp_str s) {
    size_t i, n = s.len ? 1 : 0;
    for (i = 0; i < s.len; i++)
        if (s.ptr[i] == '\n') n++;
    return n;
}

/* The line at index k (0-based). */
static fhp_str line_at(fhp_str s, size_t k) {
    size_t i = 0, start;
    while (k > 0 && i < s.len) {
        if (s.ptr[i++] == '\n') k--;
    }
    start = i;
    while (i < s.len && s.ptr[i] != '\n') i++;
    {
        fhp_str r;
        r.ptr = s.ptr + start;
        r.len = i - start;
        return r;
    }
}

static int contains(fhp_str s, const char *sub) {
    size_t n = strlen(sub), i;
    for (i = 0; i + n <= s.len; i++)
        if (memcmp(s.ptr + i, sub, n) == 0) return 1;
    return 0;
}

static size_t count_of(fhp_str s, const char *sub) {
    size_t n = strlen(sub), i, c = 0;
    for (i = 0; i + n <= s.len; i++)
        if (memcmp(s.ptr + i, sub, n) == 0) c++;
    return c;
}

static void test_deep_nesting(fhp_arena *a) {
    sbuf b = {0};
    fhp_str md;
    char want[128];
    size_t k;
    int ok = 1;

    /* 40 lists in each other: the first 32 are indented by two chars each, the rest stay at that depth */
    sb_repeat(&b, "<ul><li>level", 40);
    md = fhp_html_to_markdown(b.p, b.len, 0, a);
    if (count_lines(md) != 40) fail("deep lists: %u lines", (unsigned)count_lines(md));
    memset(want, ' ', 64);
    memcpy(want + 62, "- level", 8);
    if (!eq(line_at(md, 0), "- level") || !eq(line_at(md, 31), want)) ok = 0;
    memset(want, ' ', 64);
    memcpy(want + 64, "level", 6);
    if (!eq(line_at(md, 32), want) || !eq(line_at(md, 39), want)) ok = 0;
    if (!ok) fail("deep lists: [%.*s]", (int)md.len, md.ptr);

    /* lists numbered from 999,999,999: eleven chars each, so five of them fit */
    b.len = 0;
    sb_repeat(&b, "<ol start=999999999><li>n", 8);
    sb_repeat(&b, "<br>line", 3);
    md = fhp_html_to_markdown(b.p, b.len, 0, a);
    for (k = 0; k < count_lines(md); k++)
        if (line_at(md, k).len > 64 + 16) fail("wide lists: a line of %u chars", (unsigned)line_at(md, k).len);
    memset(want, ' ', 44);
    memcpy(want + 44, "999999999. n", 13);
    if (!contains(md, want)) fail("wide lists: [%.*s]", (int)md.len, md.ptr);

    /* what is too deep to be indented or too wide to be a table is still there */
    b.len = 0;
    sb_repeat(&b, "<blockquote><ul><li>", 5000);
    sb_adds(&b, "the text");
    if (!contains(fhp_html_to_markdown(b.p, b.len, 0, a), "the text")) fail("deep quotes lose their text");
    b.len = 0;
    sb_repeat(&b, "<table><tr><td colspan=1000>a<td>b</table>", 5000);
    sb_adds(&b, "the text");
    if (!contains(fhp_html_to_markdown(b.p, b.len, 0, a), "the text")) fail("wide tables lose their text");
    b.len = 0;
    sb_adds(&b, "<table><tr>");
    sb_repeat(&b, "<td rowspan=65534 colspan=1000>a", 50);
    sb_repeat(&b, "<tr><td>cell", 1000);
    sb_adds(&b, "</table>");
    md = fhp_html_to_markdown(b.p, b.len, 0, a);
    if (count_of(md, "cell") != 1000) fail("wide and tall table: %u cells", (unsigned)count_of(md, "cell"));
    free(b.p);
    fhp_arena_reset(a);
}

/* No line break at the ends, no line that ends with a space other than the two of a line break. */
static int well_formed(fhp_str md, int lines) {
    size_t i, start = 0;
    if (md.len && (md.ptr[0] == '\n' || md.ptr[md.len - 1] == '\n' || md.ptr[md.len - 1] == ' ')) return 0;
    if (!lines || contains(md, "```")) return 1; /* the lines of a code block are as they are written in the page */
    for (i = 0; i <= md.len; i++) {
        if (i == md.len || md.ptr[i] == '\n') {
            size_t n = i - start;
            const char *l = md.ptr + start;
            if (n >= 1 && l[n - 1] == ' ' && !(n >= 2 && l[n - 2] == ' ')) return 0;
            if (n >= 3 && l[n - 1] == ' ' && l[n - 2] == ' ' && l[n - 3] == ' ') return 0;
            start = i + 1;
        }
    }
    return 1;
}

static unsigned long long rng_state;
static unsigned rnd(unsigned n) {
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)((rng_state >> 33) % n);
}

/* A page that was not loaded to its end, cut inside a tag, an attribute, an entity, a table. */
static void test_pages_cut_anywhere(fhp_arena *a) {
    static const char *const pages[] = {
        "quotes/page1.html", "quotes/page2.html", "quotes/author-einstein.html", "quotes/tag-love.html",
        "quotes/tableful.html", "quotes/login.html", "books/index.html", "books/category-mystery.html",
        "books/product-light-in-the-attic.html", "webscraper/allinone.html", "webscraper/laptops.html",
        "webscraper/product-31.html", "webscraper/tables.html", "webscraper/pagination.html",
    };
    size_t p;
    for (p = 0; p < sizeof pages / sizeof pages[0]; p++) {
        char path[1024];
        size_t len;
        char *html;
        int n;
        snprintf(path, sizeof path, "%s/%s", FHP_TESTDATA, pages[p]);
        html = read_file(path, &len);
        if (!html) {
            fail("cannot read %s", path);
            continue;
        }
        rng_state = len;
        for (n = 0; n < 60; n++) {
            size_t cut = rnd((unsigned)len);
            fhp_str md = fhp_html_to_markdown(html, cut, 0, a);
            if (!well_formed(md, 0)) fail("%s cut at %u: [%.*s]", pages[p], (unsigned)cut, (int)md.len, md.ptr);
            fhp_arena_reset(a);
        }
        free(html);
    }
}

static void test_random_markup(fhp_arena *a) {
    static const char *const pieces[] = {
        "<div>", "</div>", "<p>", "</p>", "<h1>", "</h1>", "<h3>", "</h3>", "<blockquote>", "</blockquote>",
        "<ul>", "</ul>", "<ol>", "</ol>", "<li>", "</li>", "<dl>", "<dt>", "<dd>", "</dl>", "<pre>", "</pre>", "<hr>",
        "<br>", "<b>", "</b>", "<i>", "</i>", "<del>", "</del>", "<a href=\"/u\">", "<a href='x y(z'>", "</a>",
        "<code>", "</code>", "<span>", "</span>", "<q>", "</q>", "<sub>", "</sub>", "<img src=\"i.png\" alt=\"a]b\">",
        "<input type=checkbox>", "<table>", "</table>", "<tr>", "</tr>", "<td>", "</td>", "<th>",
        "<td colspan=3 rowspan=2>", "<caption>", "<thead>", "</thead>", "<script>", "</script>", "<!-- c -->", "<svg>",
        "</svg>", "<x-y>", "</x-y>", "<", ">", "</", "<a href=", "text", " ", "\n", "word ", "1. ", "- ", "# ", "> ",
        "*", "_", "`", "[x]", "(y)", "|", "~~", "\\", "&amp;", "&lt;b&gt;", "&#42;", "&nbsp;", "---", "\xc3\xa9",
        "\xe6\x97\xa5\xe6\x9c\xac", "\xf0\x9f\x98\x80",
    };
    sbuf html = {0};
    int n;
    rng_state = 20261120;
    for (n = 0; n < 4000; n++) {
        unsigned length = 1 + rnd(79), i;
        fhp_doc *doc;
        fhp_str md;
        fhp_node t;
        html.len = 0;
        for (i = 0; i < length; i++) sb_adds(&html, pieces[rnd(sizeof pieces / sizeof pieces[0])]);
        doc = fhp_parse(html.p, html.len);
        md = fhp_markdown(doc, FHP_NONE, 0, a);
        if (!well_formed(md, 1)) fail("random markup: [%.*s]\n  from: %s", (int)md.len, md.ptr, html.p);
        /* every tag gives the same Markdown again (nothing is left over from one conversion to the next) */
        for (t = 0; t < 5 && (size_t)t < fhp_doc_len(doc); t++) {
            fhp_str x = fhp_markdown(doc, t, 0, a), y = fhp_markdown(doc, t, 0, a);
            if (x.len != y.len || memcmp(x.ptr, y.ptr, x.len) != 0) fail("random markup: tag %d differs: %s", t, html.p);
        }
        fhp_free(doc);
        fhp_arena_reset(a);
    }
    free(html.p);
}

/* ----- the saved Markdown of the fixture pages (MarkdownCrossCheckTests.Page_GivesTheSavedMarkdown) ----- */

static void test_saved_markdown(fhp_arena *a) {
    static const char *const fixtures[][2] = {
        {"quotes/page1", "https://quotes.toscrape.com/"},
        {"quotes/page2", "https://quotes.toscrape.com/page/2/"},
        {"quotes/author-einstein", "https://quotes.toscrape.com/author/Albert-Einstein/"},
        {"quotes/tag-love", "https://quotes.toscrape.com/tag/love/"},
        {"quotes/tableful", "https://quotes.toscrape.com/tableful/"},
        {"quotes/login", "https://quotes.toscrape.com/login"},
        {"books/index", "https://books.toscrape.com/"},
        {"books/category-mystery", "https://books.toscrape.com/catalogue/category/books/mystery_3/index.html"},
        {"books/product-light-in-the-attic", "https://books.toscrape.com/catalogue/a-light-in-the-attic_1000/index.html"},
        {"webscraper/allinone", "https://webscraper.io/test-sites/e-commerce/allinone"},
        {"webscraper/laptops", "https://webscraper.io/test-sites/e-commerce/static/computers/laptops"},
        {"webscraper/product-31", "https://webscraper.io/test-sites/e-commerce/static/product/31"},
        {"webscraper/tables", "https://webscraper.io/test-sites/tables"},
        {"webscraper/pagination", "https://webscraper.io/test-sites/pagination"},
    };
    size_t f;
    for (f = 0; f < sizeof fixtures / sizeof fixtures[0]; f++) {
        char path[1024];
        size_t len, mlen, i, n = 0;
        char *html, *saved;
        fhp_doc *doc;
        fhp_str md;
        snprintf(path, sizeof path, "%s/%s.html", FHP_TESTDATA, fixtures[f][0]);
        html = read_file(path, &len);
        snprintf(path, sizeof path, "%s/%s.md", FHP_TESTDATA, fixtures[f][0]);
        saved = read_file(path, &mlen);
        if (!html || !saved) {
            fail("cannot read %s", path);
            free(html);
            free(saved);
            continue;
        }
        /* the saved file: LF line ends, no line break at the end */
        for (i = 0; i < mlen; i++)
            if (saved[i] != '\r') saved[n++] = saved[i];
        while (n && saved[n - 1] == '\n') n--;
        saved[n] = 0;
        doc = fhp_parse_url(html, len, fixtures[f][1]);
        md = fhp_markdown(doc, FHP_NONE, 0, a);
        if (md.len != n || memcmp(md.ptr, saved, n) != 0) {
            size_t k = 0;
            while (k < n && k < md.len && md.ptr[k] == saved[k]) k++;
            fail("markdown of %s differs from the saved one at byte %u:\n  got:  [%.60s]\n  want: [%.60s]",
                 fixtures[f][0], (unsigned)k, md.ptr + k, saved + k);
        }
        fhp_free(doc);
        free(html);
        free(saved);
        fhp_arena_reset(a);
    }
}

void test_markdown(void) {
    fhp_arena *a = fhp_arena_new(0);
    test_cases(a);
    test_api(a);
    test_options(a);
    test_absolute_links(a);
    test_links_are_those_of_href(a);
    test_href_as_system_uri(a);
    test_deep_nesting(a);
    test_pages_cut_anywhere(a);
    test_random_markup(a);
    test_saved_markdown(a);
    test_hostile_markup(a);
    fhp_arena_free(a);
}

/* ----- conformance: the markdown member of the .NET feature dump ----- */

static int jstr_is(const jvalue *v, fhp_str s) {
    if (v && v->type == J_NULL) return s.len == 0; /* HtmlText.ToMarkdown("") is null */
    return v && v->type == J_STRING && v->len == s.len && (s.len == 0 || memcmp(v->str, s.ptr, s.len) == 0);
}

static void report(const char *name, const char *field, const jvalue *want, fhp_str got) {
    size_t k = 0, n = want && want->type == J_STRING ? want->len : 0;
    const char *w = n ? want->str : "";
    while (k < n && k < got.len && w[k] == got.ptr[k]) k++;
    fail("%s: markdown %s differs at byte %u (%u / .NET %u bytes):\n  got:  [%.80s]\n  .net: [%.80s]", name, field,
         (unsigned)k, (unsigned)got.len, (unsigned)n, got.ptr + k, w + k);
}

/* page, pageNoLinksNoImages, pageLinksOnly, text, scopes: the problems found. */
static int compare_markdown(const char *name, const fhp_doc *doc, const char *src, size_t len, const jvalue *want,
                            fhp_arena *a, size_t *n_scopes) {
    static const struct {
        const char *field;
        unsigned options;
    } pages[] = {
        {"page", 0},
        {"pageNoLinksNoImages", FHP_MARKDOWN_NO_LINKS | FHP_MARKDOWN_NO_IMAGES},
        {"pageLinksOnly", FHP_MARKDOWN_NO_IMAGES},
    };
    const jvalue *md = json_get(want, "markdown"), *scopes;
    size_t i;
    int problems = 0;
    fhp_str got;
    if (!md || md->type != J_OBJECT) {
        fail("%s: no markdown", name);
        return 1;
    }
    for (i = 0; i < 3; i++) {
        fhp_arena_reset(a);
        got = fhp_markdown(doc, FHP_NONE, pages[i].options, a);
        if (!jstr_is(json_get(md, pages[i].field), got)) {
            report(name, pages[i].field, json_get(md, pages[i].field), got);
            problems++;
        }
    }
    fhp_arena_reset(a);
    got = fhp_html_to_markdown(src, len, 0, a);
    if (!jstr_is(json_get(md, "text"), got)) {
        report(name, "text", json_get(md, "text"), got);
        problems++;
    }
    scopes = json_get(md, "scopes");
    if (!scopes || scopes->type != J_ARRAY) {
        fail("%s: no markdown scopes", name);
        return problems + 1;
    }
    for (i = 0; i < scopes->count; i++) {
        const jvalue *s = scopes->items[i];
        fhp_node n;
        if (!s || s->type != J_ARRAY || s->count != 3 || s->items[0]->type != J_NUMBER) {
            fail("%s: markdown scope %u", name, (unsigned)i);
            problems++;
            continue;
        }
        n = (fhp_node)s->items[0]->num;
        fhp_arena_reset(a);
        got = fhp_markdown(doc, n, 0, a);
        if (!jstr_is(s->items[1], got)) {
            char field[64];
            snprintf(field, sizeof field, "scope [%d]", n);
            report(name, field, s->items[1], got);
            problems++;
        }
        got = fhp_markdown(doc, n, FHP_MARKDOWN_NO_LINKS | FHP_MARKDOWN_NO_IMAGES, a);
        if (!jstr_is(s->items[2], got)) {
            char field[64];
            snprintf(field, sizeof field, "scope [%d] no links, no images", n);
            report(name, field, s->items[2], got);
            problems++;
        }
        (*n_scopes)++;
    }
    return problems;
}

void test_markdown_as_dotnet(void) {
    static const char *const sets[][2] = {
        {"conformance/input", "features/expected-conformance"},
        {"features/input", "features/expected"},
    };
    size_t s, pages = 0, pages_failed = 0, n_scopes = 0, bytes = 0;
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
                if (compare_markdown(path, doc, src, len, want, a, &n_scopes)) pages_failed++;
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
    fhp_arena_free(a);
    printf("markdown_as_dotnet: %u pages (%u differ), %u scopes, 4 conversions of each page\n", (unsigned)pages,
           (unsigned)pages_failed, (unsigned)n_scopes);
    (void)bytes;
}
