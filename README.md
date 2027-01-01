# fasthtmlparser (C)

C99 port of [z3l.FastHtmlParser](https://github.com/romanti3172/z3l.FastHtmlParser): a fast HTML / XML parser for
scraping, with **XPath 1.0** and **CSS selectors**. It is built for extracting data, not for building a DOM: a page
becomes a flat list of tags that hold only positions in the source. Text, attributes and entities are read when you
ask for them, and a value that needs no decoding is a slice of the page.

Plain C99, one header, no dependencies. Memory comes from arenas, with no allocation per tag or per value, and the API is made for
FFI: tags are integer indexes, strings are pointer + length.

**[fasthtmlparser.com](https://fasthtmlparser.com)** · [Documentation](https://fasthtmlparser.com/docs) · [Benchmarks](#benchmarks) · [License](#license)

## Features

- **CSS selectors and XPath 1.0**: `fhp_select()`, `fhp_xpath_select()`, or compiled once and reused.
- **Text as a reader sees it**, attributes decoded, links made absolute.
- **Forms** as a browser submits them: `fhp_form_fields()`.
- **HTML to Markdown** with tables, lists and code blocks: `fhp_markdown()`.
- **HTML sanitizer** for untrusted markup: `fhp_sanitize()`.
- **JSON-LD**: the schema.org products, prices and articles of a page: `fhp_jsonld()`.
- **The same results** as the .NET original and the ports to [other languages](https://fasthtmlparser.com/#languages), checked on the same test pages.
- Article extraction (Readability) is not in this port.

## Install

CMake 3.16+, any C99 compiler: gcc, clang, MSVC (Visual Studio 2015 and later).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build        # the conformance tests
```

This builds the static library `fasthtmlparser` and the shared one (`fasthtmlparser.dll` / `libfasthtmlparser.so`,
`-DFHP_BUILD_SHARED=OFF` to skip it). In your own CMake project:

```cmake
include(FetchContent)
FetchContent_Declare(fasthtmlparser GIT_REPOSITORY https://github.com/romanti3172/fasthtmlparser-c.git GIT_TAG v1.10.0)
set(FHP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(fasthtmlparser)
target_link_libraries(your_app PRIVATE fasthtmlparser)   # or fasthtmlparser_shared
```

Or just add the files of `src/` to your build and `include/` to the include path. On x86-64 the byte searches use
SSE2; other CPUs get the portable code (`-DFHP_NO_SIMD` forces it).

## Quick start

```c
#include <stdio.h>
#include <string.h>
#include "fasthtmlparser.h"

int main(void) {
    const char *html = "<article class='book'><h3><a href='b/1'>A Light in the Attic</a></h3><p class='price'>51.77</p></article>";
    fhp_doc *doc = fhp_parse_url(html, strlen(html), "https://example.com/");
    fhp_arena *a = fhp_arena_new(0);          /* holds every result; freed once */

    fhp_str title = fhp_text(doc, fhp_select_first(doc, FHP_NONE, "article.book h3 a"), a);
    fhp_str markdown = fhp_markdown(doc, FHP_NONE, 0, a);
    printf("%.*s\n%.*s\n", (int)title.len, title.ptr, (int)markdown.len, markdown.ptr);

    fhp_arena_free(a);
    fhp_free(doc);
}
```

## Documentation

- [Documentation](https://fasthtmlparser.com/docs) and [guides](https://fasthtmlparser.com/guides): HTML to Markdown, article
  extraction, JSON-LD.
- Try it without installing: [the tag tree, CSS and XPath of any page](https://fasthtmlparser.com/#try), [a page as Markdown](https://htmltomarkdown.fasthtmlparser.com).
- Below: [the API in one page](#the-api-in-one-page), [attributes and forms](#attributes-and-forms), [markdown](#markdown), [sanitize](#sanitize), [structured data (JSON-LD)](#structured-data-json-ld),
  [benchmarks](#benchmarks).

## The API in one page

```c
#include <stdio.h>
#include "fasthtmlparser.h"

static const char page[] =
    "<html><body>\n"
    "  <article class=\"product_pod\"><h3><a href=\"b/1\" title=\"A Light in the Attic\">A Light...</a></h3>\n"
    "    <p class=\"price_color\">£51.77</p><p class=\"star-rating Three\"></p></article>\n"
    "  <dl><dt>Price</dt><dd>£51.77</dd></dl>\n"
    "</body></html>";

int main(void) {
    fhp_doc *doc = fhp_parse_url(page, sizeof page - 1, "https://example.com/catalog/"); /* or fhp_parse(page, len) */
    fhp_arena *a = fhp_arena_new(0); /* results: decoded text, lists of tags, links */
    fhp_nodes pods;
    size_t i;

    /* CSS selectors, as querySelectorAll / querySelector / matches; compile once, reuse on any document */
    fhp_css *pod_css = fhp_css_compile("article.product_pod", NULL, 0);
    pods = fhp_css_all(pod_css, doc, FHP_NONE, a);
    for (i = 0; i < pods.len; i++) {
        fhp_str title = fhp_attr(doc, fhp_select_first(doc, pods.items[i], "h3 a"), "title", a);
        fhp_str price = fhp_text(doc, fhp_select_first(doc, pods.items[i], "p.price_color"), a);
        printf("%.*s: %.*s\n", (int)title.len, title.ptr, (int)price.len, price.ptr); /* A Light in the Attic: £51.77 */
    }

    /* XPath 1.0 */
    fhp_str price = fhp_xpath_string(doc, FHP_NONE, "//dt[.='Price']/following-sibling::dd[1]", a); /* "£51.77" */
    fhp_str count = fhp_xpath_string(doc, FHP_NONE, "count(//p)", a);                              /* "2" */
    fhp_xpath *titles = fhp_xpath_compile("//article//h3/a/@title", NULL, 0);
    fhp_strs values = fhp_xpath_values(titles, doc, FHP_NONE, a);                                   /* 1 value */

    /* search by name, class, id, attribute, text: a query struct, zero = any tag */
    fhp_query q = {FHP_TAG_ARTICLE};
    q.cls = "product_pod";
    fhp_node pod = fhp_find(doc, FHP_NONE, &q);
    fhp_query custom = fhp_by_name("my-widget"); /* any name works as a string */

    /* one-call shortcuts (find_by_name_*, find_all_by_name_*, is_name_*, parent_by_name, next_sibling_by_name, ...) */
    fhp_node dt = fhp_find_by_name_text(doc, FHP_NONE, "dt", "Price");
    fhp_node dd = fhp_next_sibling_by_name(doc, dt, "dd");

    /* reading a tag */
    fhp_node link = fhp_select_first(doc, FHP_NONE, "h3 a");
    fhp_text(doc, link, a);            /* "A Light...": visible text, entities decoded */
    fhp_attr(doc, link, FHP_ATTR_TITLE, a); /* decoded value; fhp_attr_raw: as written, a slice of the page */
    fhp_href(doc, link, a);            /* "https://example.com/catalog/b/1"; fhp_src for src */
    fhp_source(doc, link);             /* the opening tag without '<' and '>' */
    fhp_name(doc, link);               /* "a"; fhp_tag(doc, link) == FHP_TAG_A, fhp_depth(doc, link) == 4 */

    /* navigation */
    fhp_parent(doc, link);                      /* the <h3> */
    fhp_parent_by_name(doc, link, "article");   /* == pod */
    fhp_children(doc, pod, a);                  /* 3 tags */

    (void)price, (void)count, (void)values, (void)custom, (void)dd;
    fhp_css_free(pod_css);
    fhp_xpath_free(titles);
    fhp_arena_free(a);
    fhp_free(doc);
    return 0;
}
```

The example is built and run by the tests (`tests/example.c`); `test_readme` in `tests/main.c` checks the values.

## Attributes and forms

```c
/* every attribute in source order, as a browser reads it: name in lower case, value decoded, body as written */
fhp_attrs attrs = fhp_attributes(doc, link, a);
for (i = 0; i < attrs.len; i++)
    printf("%.*s=%.*s\n", (int)attrs.items[i].name.len, attrs.items[i].name.ptr,
           (int)attrs.items[i].value.len, attrs.items[i].value.ptr);
/* of duplicate names only the first counts (<a id=1 ID=2> has one id, 1); has_value is 0 for <input disabled> */

/* a form is its <form> tag: fhp_form gives the form of any tag (itself, its form="id" owner, or the enclosing form) */
fhp_node form = fhp_form(doc, fhp_select_first(doc, FHP_NONE, "input[name=user]"));
fhp_form_action(doc, form, a);   /* the action made absolute against the page URL, or the page URL */
fhp_form_method(doc, form);      /* "get", "post" or "dialog" */
fhp_form_enctype(doc, form);     /* "application/x-www-form-urlencoded", "multipart/form-data" or "text/plain" */
fhp_form_controls(doc, form, a); /* input, select, textarea and button tags, form="id" ones outside it too */
fhp_forms(doc, FHP_NONE, a);     /* all forms of the page */

/* what a browser sends when the form is submitted, as ordered name / value pairs; pass the clicked button as the
   submitter (an ASP.NET postback often needs it), or FHP_NONE */
fhp_node button = fhp_select_first(doc, form, "input[type=submit]");
fhp_fields fields = fhp_form_fields(doc, form, button, a);
fhp_str body = fhp_fields_encode(fields, a); /* "__VIEWSTATE=%2FwEPDwUK%2BLTk%3D&...&btnSearch=Search" */
```

`fhp_form_fields` follows the HTML form-submission rules: controls without a name and disabled ones (`disabled`, or
inside `<fieldset disabled>` but not in its first `<legend>`) are left out; a checkbox or radio button is sent only
when checked, with its value or `on`, and of the radio buttons with one name only the last checked one; a `select`
sends its selected options (one without `multiple`: the last selected one, or the first enabled option of a drop-down
with none selected; an option without a value sends its text); a `textarea` sends its text; text inputs drop line
breaks, `url` and `email` also trim; line breaks are sent as CR LF; submit buttons only as the submitter, an image
button as `name.x=0` and `name.y=0`; file inputs are left out. `fhp_fields_encode` writes the body as a browser
does (ASCII letters, digits and `*-._` as they are, a space as `+`, the rest `%XX`), in the order of the fields.

## Markdown

`fhp_markdown` gives a page, or any part of it, as Markdown (CommonMark with the GitHub tables, strikethrough and task
lists): for a language model, a search index, a note to keep. The text is byte for byte the one of the .NET
`Markdown()`.

```c
fhp_doc *doc = fhp_parse_url(html, len, "https://example.com/blog/post");

fhp_str page = fhp_markdown(doc, FHP_NONE, 0, a);                                   /* the whole page */
fhp_str article = fhp_markdown(doc, fhp_select_first(doc, FHP_NONE, "article"), 0, a); /* one part of it */
fhp_str specs = fhp_markdown(doc, fhp_select_first(doc, FHP_NONE, "table.specs"), 0, a);
/* "| Name | Value |\n| --- | --- |\n| ..." */

/* only the text and its structure: less to read for a language model */
fhp_str text = fhp_markdown(doc, FHP_NONE, FHP_MARKDOWN_NO_LINKS | FHP_MARKDOWN_NO_IMAGES, a);

fhp_html_to_markdown("<h2>Title</h2><p>Some <b>bold</b> text</p>", 42, 0, a); /* "## Title\n\nSome **bold** text" */
```

- Headings, paragraphs, line breaks, emphasis, strikethrough, quotes, rules, nested lists (numbered from their `start`,
  task lists with checkboxes), definition lists, code spans, code blocks with their language (`class="language-..."`),
  links and images with their titles.
- A table of data becomes a GitHub table: `colspan` and `rowspan` keep the columns in place, and a table without a
  heading row gets an empty one. A table that only lays out a page (a table inside it, a single column,
  `role="presentation"`) is written as the blocks in its cells.
- Only what a browser shows: `head`, `script`, `style`, `noscript`, `template`, comments, `svg` and form controls are
  left out. A tag gives itself with its content (`## Title` for an `h2`); a `title` asked for gives its text.
- Links and images are absolute when the document has a page URL, the same addresses as `fhp_href` / `fhp_src` give.
  An image that a script loads on scroll is taken from `data-src` (`data-lazy-src`, `data-original`); a link without
  an address, with `#` or with a script is written as its text. `fhp_html_to_markdown` has no page URL: links stay as
  written.
- Text gets a backslash only where Markdown would read it as its own: `snake_case`, `2 * 3`, `[1]` and `AT&T` stay as
  they are; `*text*`, or a line that starts with `#`, `-` or `1.`, is escaped. Emphasis that Markdown would not take
  for emphasis (`**Note:**text`) gets an empty comment next to it, two lists in a row get different markers, a link
  around several blocks becomes a link in each of them.
- One pass over the parsed tags, no allocation per tag, linear time on any markup (deep nesting, huge `colspan`, stray
  end tags). Lines end with LF; the result has no line break at its start or end and lives in the arena you pass.

Options are bits: `FHP_MARKDOWN_NO_LINKS` (.NET `MarkdownOptions.Links = false`: a link is written as its text) and
`FHP_MARKDOWN_NO_IMAGES` (`Images = false`: images are left out); 0 keeps both.

The conversion of a parsed page (`bench/`, MSVC, Ryzen 7 3800X): quotes 11 KB 32 µs, laptops 38 KB 53 µs, books 51 KB
96 µs (61 µs without links and images), books x10 510 KB 0.9 ms.

## Sanitize

`fhp_sanitize` makes untrusted HTML (comments, posts, e-mails, scraped pages) safe to put in a page: an allowlist
sanitizer whose result is byte for byte the one of the .NET `Sanitize()`.

```c
fhp_str safe = fhp_sanitize_html("<p onclick=\"steal()\">Hi <script>alert(1)</script></p>", 53, NULL, a);
/* "<p>Hi </p>" */

fhp_sanitize_options o;
fhp_sanitize_options_init(&o);                            /* the defaults */
o.link_rel = "nofollow noopener";                         /* every link gets this rel */
fhp_sanitize_remove(&o, FHP_SANITIZE_ATTRIBUTES, "style");
fhp_sanitize_add(&o, FHP_SANITIZE_TAGS, "iframe");        /* video embeds */
fhp_sanitize_remove(&o, FHP_SANITIZE_REMOVED_WITH_CONTENT, "iframe");

fhp_doc *doc = fhp_parse_url(html, len, "https://example.com/post/1");
fhp_str comment = fhp_sanitize(doc, FHP_NONE, &o, a);    /* relative links made absolute */
fhp_str part = fhp_sanitize(doc, fhp_select_first(doc, FHP_NONE, "article"), &o, a);  /* one tag with its content */
fhp_sanitize_options_free(&o);
```

- Only the allowed tags, attributes, URL schemes (`http`, `https`, `mailto`, `tel`, relative) and CSS properties with
  plain values are kept. A tag that is not allowed is left out and its text stays; `script`, `style`, form controls,
  frames and media go with their content.
- Never kept, whatever the options say: event handlers (`on*`), `srcdoc`, and the tags `script`, `style`,
  `template`, `noscript`, `noembed`, `noframes`, `xmp`, `plaintext`, `listing`, `base`, `meta`, `link`, `frame`,
  `frameset`, `svg` and `math`, whose content a browser does not read as HTML. Hidden schemes (`JaVaScRiPt:`,
  `jav&#x09;ascript:`, entities, control chars) are found; CSS with `url(`, `expression`, comments or escapes is
  dropped; `srcset` keeps only its candidates with an allowed URL.
- The result is written anew: lower-case tags, attributes in double quotes (of the same name only the first), every
  text and value decoded and escaped, every element closed and the end tags a browser would imply written where it
  would imply them. Sanitizing the result again changes nothing.
- One pass over the parsed tags, linear time on any markup (100,000 nested elements, thousands of unclosed ones). The
  result lives in the arena you pass; `fhp_sanitize_html` parses a fragment first (no page URL: links stay as
  written).

Options (.NET `SanitizeOptions`): the switches `allow_data_attributes` (keep `data-*`), `allow_data_images` (keep
`data:image/...` in `src` of `img`, not svg), `absolute_urls` (default 1) and `link_rel` (default NULL); the sets
`FHP_SANITIZE_TAGS`, `FHP_SANITIZE_ATTRIBUTES`, `FHP_SANITIZE_URL_ATTRIBUTES`, `FHP_SANITIZE_SCHEMES`,
`FHP_SANITIZE_CSS_PROPERTIES` and `FHP_SANITIZE_REMOVED_WITH_CONTENT`, changed with `fhp_sanitize_add`,
`fhp_sanitize_remove` and `fhp_sanitize_clear` and read with `fhp_sanitize_contains`, `fhp_sanitize_count` and
`fhp_sanitize_item` (names compare ignoring case). `fhp_sanitize_options_init` allocates nothing; a set is copied
from its defaults (`fhp_sanitize_defaults`) on its first change, and `fhp_sanitize_options_free` releases the copies.
`NULL` options are the defaults.

The pass over a parsed page with its URL (MSVC, Ryzen 7 3800X): quotes 11 KB 60 µs, laptops 38 KB 115 µs, books 51 KB
175 µs, books x10 510 KB 1.7 ms (the .NET version: 67, 160 and 276 µs for the first three).

## Structured data (JSON-LD)

`fhp_jsonld` reads the `<script type="application/ld+json">` blocks of a page: the products, offers, breadcrumbs,
articles and organizations it describes for search engines, with the same items and values as the .NET `JsonLd()`.

```c
fhp_doc *doc = fhp_parse_url(html, len, "https://shop.example.com/p/1");
const fhp_structured_data *data = fhp_jsonld(doc, a);    /* all in a: it does not need doc any more */

const fhp_item *product = fhp_structured_find(data, "Product", NULL); /* at the top, in "@graph" or in an item */
if (product) {
    const fhp_item *offer = fhp_item_item(product, "offers", NULL);
    fhp_str name = fhp_item_string(product, "name", NULL);
    fhp_str currency = fhp_item_string(offer, "priceCurrency", NULL);
    fhp_str image = fhp_item_url(product, "image", NULL); /* absolute, from a string or an ImageObject */
    fhp_decimal price;
    char text[FHP_DECIMAL_SIZE];
    if (fhp_item_decimal(offer, "price", &price)) {      /* 1990, "1990" and "1 990,00" alike */
        fhp_decimal_format(&price, text);                 /* "1990.00": the decimals as written */
        printf("%.*s: %s %.*s\n", (int)name.len, name.ptr, text, (int)currency.len, currency.ptr);
    }
}
```

- `data->items` are the items at the top of the blocks, in the order of the page: arrays and `"@graph"` are opened,
  an object with only `"@context"` is none. `fhp_structured_find` / `fhp_structured_find_all` find a type at any depth
  (without the schema.org prefix and the case: `"product"` finds `"https://schema.org/Product"`, not
  `"ProductGroup"`), `fhp_structured_find_by_id` an `"@id"`.
- An item (`fhp_item`) has its `value` (the JSON object, in the form of JSON-LD), `types` (`"@type"` without the
  schema.org prefixes), `id`, the `position` of its `<script` and the getters, which take the different ways sites
  write one thing: `fhp_item_string` / `fhp_item_strings` (a string trimmed with `&amp;` and the like decoded, a number
  as written, the first of an array, the `"@value"` of a value object), `fhp_item_decimal` (a JSON number or a string
  such as `"1 990,50"` or `"1,990.50"`), `fhp_item_url` / `fhp_item_urls` (absolute against the page URL; the `url`,
  `contentUrl` or `@id` of an item), `fhp_item_item` / `fhp_item_items` (a `{"@id"}` reference gives the item with
  that id). `fhp_item_is` and `fhp_item_has` test the type and a property.
- A block that is not JSON is read again with the usual mistakes put right: raw line breaks and tabs, `\'` and other
  bad escapes in strings, trailing commas and semicolons, comments, `<!-- -->` and CDATA, several objects in one
  block (`{...}{...}`, `{...},{...}`), a block escaped as HTML (`{&quot;@type&quot;:...}`). What still fails is in
  `data->errors` (the position of its `<script` and the reader's message), with the values read before the mistake
  kept. Hostile blocks (100,000 `[`, a million-char string, 50,000 `{`) are rejected in milliseconds.
- `fhp_jsonld(NULL, a)` gives empty data. The getters allocate in the arena they are given (`NULL`: the one of the
  data); `""`, `NULL` or 0 stand for the .NET null.

The JSON reader is public too: `fhp_json_parse` accepts and rejects what `System.Text.Json` does with the options of
`JsonLd()` (comments skipped, trailing commas, values one after another, nesting up to 64; no NaN, Infinity or single
quotes) and keeps the text of numbers, the order of the members and a name given twice (`fhp_json_get` gives the
last one, as `JsonElement` does). `fhp_json_write` writes a value back; `fhp_json_decimal` reads a number as a .NET
`decimal` (`fhp_decimal`: 96 bits and a scale, no floating point), and `fhp_decimal_format` writes it as
`decimal.ToString()` does.

`fhp_jsonld` on a parsed page (MSVC; in brackets the .NET 10 `JsonLd()` on the same machine and pages): BBC 375 KB
5 µs (25), Nike product page 797 KB 45 µs (390), New York Times 923 KB 10 µs (92), Wikipedia 1.0 MB 11 µs (42),
The Guardian 1.1 MB 4 µs (6); about 1 µs on pages without JSON-LD (books, quotes, laptops). With the parsing of the
page: 291, 535, 316, 1917 and 802 µs (.NET: 359, 931, 414, 1813 and 313).

## Conventions

- A tag (`fhp_node`) is its index in document order; `FHP_NONE` (-1) is "no tag". Search functions take the tag to
  search inside, or `FHP_NONE` for the whole document.
- Strings are `fhp_str` (pointer + length, **not** zero-terminated). A missing value is `""` (never a NULL pointer),
  a missing tag is `FHP_NONE`. Input strings (names, selectors, URLs) are zero-terminated UTF-8.
- Slices of the page (`fhp_body`, `fhp_source`, `fhp_attr_raw`, ...) live as long as the document. Built values
  (decoded text, lists, links) go to the `fhp_arena` you pass; `NULL` means the document's own arena, freed with the
  document. `fhp_arena_reset` makes an arena reusable, so a scraping loop allocates nothing in steady state.
- `fhp_parse` copies the page (invalid UTF-8 becomes U+FFFD, as Rust's `from_utf8_lossy`); `fhp_parse_borrowed`
  parses in place. Positions are byte offsets.
- A document is read-only: to read one document from several threads, call `fhp_doc_prepare(doc)` once and give each
  thread its own arena. Compiled `fhp_css` / `fhp_xpath` queries are immutable and shared freely. Per-thread scratch
  buffers are reused between calls; `fhp_thread_cleanup()` releases them.
- Errors: `fhp_css_compile` / `fhp_xpath_compile` return NULL and write a message; `fhp_xpath_nodes` returns -1 for an
  expression that gives a number or string (use `fhp_xpath_values` / `fhp_xpath_value`). The compile-and-run helpers
  (`fhp_select`, `fhp_select_first`, `fhp_xpath_select`, `fhp_xpath_string`) do the same in one call.

Queries (`fhp_query`): `tag` or `name`, then `cls`, `id`, `attr` + `attr_value`, `text`, `id_starts_with`,
`text_starts_with`, `body`, `body_starts_with`, `source`. `FHP_TAG_*` and `FHP_ATTR_*` cover about 250 tag and 230
attribute names (HTML, SVG, MathML, RSS, Atom, sitemap); any other name works as a string.

CSS: type, `*`, `#id`, `.class`, attribute selectors with all operators and the `i` / `s` flags, the four combinators,
selector lists, `:first-child`, `:last-child`, `:only-child`, `:*-of-type`, `:nth-child(An+B [of S])` and its relatives,
`:not()`, `:is()`, `:where()`, `:has()`, `:empty`, `:root`, `:scope`, `:link`, `:checked`, `:disabled`, `:enabled`,
`:required`, `:optional`, `:contains("text")`. XPath: all axes except namespace, predicates, `|`, the operators and all
XPath 1.0 functions, plus `ends-with()`, `lower-case()`, `upper-case()`. HTML rules apply: names are case-insensitive,
the string-value of an element is its visible text, attribute values and text are decoded.

## Same results as the .NET version

The conformance tests (`tests/main.c`) compare the C port with z3l.FastHtmlParser 1.4.1 (.NET) on the 121 pages of the
Go and Rust ports: the test fixtures, broken-markup snippets, edge cases (entities, raw text, comments, XML, custom
elements, 600-deep nesting, Unicode whitespace, links of every kind, line breaks), every fixture with `</li> </p> </td>
</tr>` left out, copies with random end tags dropped, names upper-cased and the page cut off, and copies saved with CR
LF and with a lone CR.

- `tags`: every tag (over 15,000): names, parents, depths, positions (UTF-8 byte offsets), visible text, text with line
  breaks, 10 attribute values, the opening tag source, next / previous tag and sibling, children, the resolved href and
  src, mailto: and tel: values, and the text after the tag must be identical.
- `compile` and `queries`: 569 queries. Whether each one compiles must be the same (119 are invalid); the 228 XPath and
  222 CSS queries that compile are run on every page, on the document and from three tags of the page, and every CSS
  selector is also matched against every tag: 252,447 checks of selected tags and values.
- `features`: `fhp_attributes` on every tag, and every form (action, method, enctype, controls, the fields without
  a submitter and with each control as the submitter) and the form of every tag, on the 121 pages and on 492 pages
  made from the .NET feature tests (`testdata/features`, written by the current .NET version): 13,310 tags with
  attributes, 204 forms, 873 tags with a form. `forms` has the cases of the .NET `FormTests`.
- `markdown`: on the same 613 pages, the Markdown of the page with the page URL (with links and images, without both,
  without images), of the source without a URL (`fhp_html_to_markdown`) and of up to six blocks of each page (647, with
  and without links and images) must be byte-identical to the .NET ones. Also the 121 cases of the .NET
  `MarkdownTests`, its API, link and option tests, the hostile markup of `MarkdownHardeningTests` (26 pages of 100,000
  nested quotes, lists, bold, tables of 1000 columns and 65,534 rows, ...; each converted twice in milliseconds), pages
  cut anywhere, 4000 pages of random markup, and the Markdown of the 14 fixture pages as the .NET tests save it.
- `sanitize`: on the same 613 pages, `fhp_sanitize` of the page with the default options and with the two option
  sets of the conformance tool (`SanitizeA`: `link_rel`, no `style`, `iframe` kept, `ftp`, no `color`; `SanitizeB`:
  `data-*`, data images, no absolute URLs), of the source without a URL (`fhp_sanitize_html`) and of the 647 blocks
  must be byte-identical to the .NET ones. Also the known cases and XSS vectors of the .NET `SanitizerTests`, its URL,
  style and option tests, the hostile markup of `ArticleAndSanitizerHardeningTests` (100,000 nested elements, each
  page sanitized in milliseconds and stable), 3000 pages of random broken markup (only allowed tags and attributes in
  the result, and a second pass changes nothing; `FHP_FUZZ_CASES` for more) and fixture pages that keep their text.
- `jsonld`: on the same 613 pages (47 with JSON-LD), every field the conformance tool writes: the items with their
  types, id, position and value (compared as JSON, numbers as written, members in order), what each of the six
  getters gives for every property, the positions of the errors, `fhp_structured_find_all` of every type and
  `fhp_structured_find_by_id` of every id on the page. Also the cases of the .NET `JsonLdTests` (hostile blocks
  within a time limit), the JSON reader on what `System.Text.Json` accepts and rejects, and decimals and addresses as
  .NET gives them. Checked besides against the .NET library on 5,500 pages of random, often broken blocks and on
  28,000 numbers (none differ).
- `mangled`: the pages cut, spliced and sprinkled with markup and multi-byte text; every function on every tag and a
  set of queries must run cleanly (`FASTHTML_FUZZ_ROUNDS=50` for a longer run; it passes under AddressSanitizer).

All pass with MSVC and gcc, with one documented exception, as in the other ports: on the page nested 600 levels deep,
where the .NET result depends on the order of an unstable sort (`snip039 //div/node()`).

Intended differences, as in the Go and Rust ports: `fhp_text_line_breaks` joins lines with `"\n"` on every OS, and a
missing value is `""` (or `FHP_NONE` for a tag) where the .NET version returns null. Links resolved against the page
are written as .NET's `System.Uri` writes them (host in lower case, no default port, readable escapes); absolute links
are returned as written. Like `System.Uri`, a relative link may have control characters or a `:` after what is no
scheme (`java script:x` is a path of the site), and a path is kept as written (`/a b/c(d)`, `a%2Fb c`). Also as
`System.Uri`: backslashes in a path are slashes (`a\..\b`), a `%` that starts no escape is `%25`, `%2E` is a dot in
dot segments, `https:x` on an https page is `x`, a numeric host is an IPv4 address (`//127.1/` gives `127.0.0.1`), a
host with characters such as `+`, `!`, `=` or an empty label leaves the link as written, and U+FFFD and the
noncharacters are written escaped. Not followed: what `System.Uri` does with Windows file paths in links (`C:\x`,
`\\host\share`, `x|y` give `file:` URLs on Windows), and the case it keeps in some non-ASCII hosts.

## Benchmarks

`bench/` builds against [lexbor](https://github.com/lexbor/lexbor) 3.0.1 (a fast HTML5 parser with CSS selectors) and
[Gumbo](https://codeberg.org/gumbo-parser/gumbo-parser) 0.14.1 (Google's HTML5 parser, no selectors: the tree is
walked by hand), fetched by CMake; the library itself does not depend on them. Same pages and tasks as the other ports;
every library must extract the same records before anything is timed.

```sh
cmake -S bench -B bench/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build bench/build
bench/build/fhp_bench
```

AMD Ryzen 7 3800X, Windows, MSVC 19.52 (full tables in [`bench-results.md`](bench-results.md): Windows with MSVC and
gcc 16, Linux with gcc 14 and clang 19 from `docker build -f bench/Dockerfile -t fhp-bench-c .`). Parse a page:

| Page | fasthtmlparser | lexbor | lexbor, document reused | Gumbo |
|---|---:|---:|---:|---:|
| quotes, 11 KB | 15 μs | 122 μs | 94 μs | 653 μs |
| laptops, 38 KB | 46 μs | 364 μs | 302 μs | 1,956 μs |
| books, 51 KB | 50 μs | 354 μs | 314 μs | 2,696 μs |
| books x10, 510 KB | 554 μs | 4,581 μs | 4,070 μs | 28,161 μs |
| books without `</li>` `</p>` | 50 μs | 305 μs | 295 μs | 2,726 μs |

Scrape a page: parse and extract the records. Books: 20 × title, price, rating; quotes: 10 × text, author, tags.

| Task | fasthtmlparser | Other |
|---|---:|---:|
| books, `find` | 70 μs | |
| books, CSS | 71 μs | lexbor 356 μs |
| books, XPath | 105 μs | |
| books, tree walk | | Gumbo 2,722 μs |
| quotes, `find` | 25 μs | |
| quotes, CSS | 24 μs | lexbor 123 μs |
| quotes, tree walk | | Gumbo 686 μs |

On Linux (same machine, gcc 14) the gaps are the same or wider: books 51 KB in 44 μs (fasthtmlparser) against 484 μs
(lexbor; 282 μs with the document reused) and 2,085 μs (Gumbo); the books scrape with CSS in 56 μs against 292 μs
(lexbor) and 2,020 μs (Gumbo).

These are different tools: lexbor and Gumbo build a full HTML5 DOM by the spec's tree-construction rules (implied
`<html>` / `<head>` / `<body>`, the adoption agency, foster parenting), which a scraper rarely needs and which this
parser does not do; it applies the HTML5 optional-end-tag rules and keeps the tags as written. The comparison is the
one a scraper sees: the same records out of the same pages.

## Layout

- `include/fasthtmlparser.h`: the whole API; `include/fasthtmlparser_names.h`: `FHP_TAG_*`, `FHP_ATTR_*` (generated)
- `src/parse.c`: the scanner and the HTML5 optional-end-tag rules (port of `ParsingCore.cs`)
- `src/attributes.c`, `src/decode.c`, `src/text.c`: attributes, character references, visible text, text with line
  breaks
- `src/document.c`: documents, reading tags, navigation, queries; `src/links.c`: href / src, mailto:, tel:
- `src/forms.c`: `fhp_attributes` and the forms
- `src/markdown.c`: HTML to Markdown (port of `MarkdownConverter`)
- `src/json.c`: the JSON reader and writer, .NET decimals; `src/jsonld.c`: JSON-LD (port of `JsonLdReader`,
  `StructuredItem`, `StructuredData`)
- `src/css.c`: CSS selectors; `src/xpath.c`: XPath 1.0; `src/shortcuts.c`: the one-call shortcuts
- `src/util.c`: arenas, byte search (SSE2), UTF-8 and Unicode helpers
- `src/tables_gen.c`, `src/unicode_gen.c`: generated by `python tools/gen.py ../fasthtmlparser-rs` from the tables of
  the Rust port (tag names, attribute names, entities) and Python's `unicodedata` (case mappings, letters, whitespace,
  punctuation)
- `tests/`: the conformance tests (with a small JSON reader and SHA-256 of their own); `tests/forms.c`: attributes
  and forms; `tests/jsonld.c`: JSON-LD; `tests/markdown.c`: Markdown (`tests/markdown_cases.h` is written by `tools/markdown_cases.py` from the
  .NET `MarkdownTests.cs`)
- `tools/conformance`: the .NET tool that writes the expected data of `testdata` (a copy of the canonical one in
  z3l.FastHtmlParser; how to run it is in its README)
- `bench/`: benchmarks in their own CMake project, so the library has no dependencies

## License

**Source-available.** Free for individuals and for companies with fewer than 100 people and under about USD 1 million
annual revenue, commercial use included. Larger organizations pay once: USD 1,000 for every z3l library, all versions
([commercial license](https://github.com/romanti3172/z3l.FastHtmlParser/blob/main/COMMERCIAL-LICENSE.md),
[pricing](https://fasthtmlparser.com/#pricing)).

The free part is the [PolyForm Small Business License 1.0.0](https://polyformproject.org/licenses/small-business/1.0.0)
(SPDX `PolyForm-Small-Business-1.0.0`) with additional permissions: see [LICENSE.md](LICENSE.md). It is not an
OSI open-source license.
