/* JSON-LD: the cases of JsonLdTests.cs of z3l.FastHtmlParser (the blocks of shops, the mistakes put right, the
 * getters, hostile blocks within a time limit), the JSON reader against what System.Text.Json accepts, decimals as
 * .NET reads and writes them, and JsonLd() of the conformance pages as the .NET version gives it. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* clock_gettime */
#endif
#include <stdarg.h>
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

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) fail("%s:%d: check failed: %s", __FILE__, __LINE__, #cond); \
    } while (0)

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

static fhp_arena *A;

/* ----- helpers ----- */

static const fhp_structured_data *read_html(const char *html, const char *url) {
    fhp_doc *doc = url ? fhp_parse_url(html, strlen(html), url) : fhp_parse(html, strlen(html));
    const fhp_structured_data *data = fhp_jsonld(doc, A);
    fhp_free(doc); /* the data does not need the document */
    return data;
}

/* A page with the blocks (n of them) in <script type="application/ld+json">. */
static const fhp_structured_data *read_blocks_url(const char *url, int n, ...) {
    va_list ap;
    size_t len = 64, k;
    char *html;
    const fhp_structured_data *data;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) len += strlen(va_arg(ap, const char *)) + 64;
    va_end(ap);
    html = (char *)malloc(len);
    strcpy(html, "<html><head>");
    k = strlen(html);
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        const char *b = va_arg(ap, const char *);
        size_t bl = strlen(b);
        memcpy(html + k, "<script type=\"application/ld+json\">", 35);
        k += 35;
        memcpy(html + k, b, bl);
        k += bl;
        memcpy(html + k, "</script>", 9);
        k += 9;
    }
    va_end(ap);
    strcpy(html + k, "</head><body></body></html>");
    data = read_html(html, url);
    free(html);
    return data;
}

#define read_blocks(...) read_blocks_url(NULL, __VA_ARGS__)

static void str_is(int line, fhp_str got, const char *want) {
    if (!eq(got, want ? want : "")) fail("jsonld.c:%d: got \"%.*s\", want \"%s\"", line, (int)got.len, got.ptr, want ? want : "");
}
#define STR_IS(got, want) str_is(__LINE__, got, want)

static void strs_are(int line, fhp_strs got, int n, ...) {
    va_list ap;
    int i;
    if (got.len != (size_t)n) {
        fail("jsonld.c:%d: %u values, want %d", line, (unsigned)got.len, n);
        return;
    }
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        const char *want = va_arg(ap, const char *);
        if (!eq(got.items[i], want))
            fail("jsonld.c:%d: value %d is \"%.*s\", want \"%s\"", line, i, (int)got.items[i].len, got.items[i].ptr, want);
    }
    va_end(ap);
}
#define STRS_ARE(got, ...) strs_are(__LINE__, got, __VA_ARGS__)

/* The first types of the items, in order. */
static void first_types_are(int line, fhp_items items, int n, ...) {
    va_list ap;
    int i;
    if (items.len != (size_t)n) {
        fail("jsonld.c:%d: %u items, want %d", line, (unsigned)items.len, n);
        return;
    }
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        const char *want = va_arg(ap, const char *);
        if (items.items[i].types.len == 0 || !eq(items.items[i].types.items[0], want))
            fail("jsonld.c:%d: item %d is no %s", line, i, want);
    }
    va_end(ap);
}
#define FIRST_TYPES_ARE(items, ...) first_types_are(__LINE__, items, __VA_ARGS__)

static void decimal_is(int line, const fhp_item *item, const char *property, const char *want) {
    fhp_decimal d;
    char buf[FHP_DECIMAL_SIZE];
    int found = fhp_item_decimal(item, property, &d);
    if (!want) {
        if (found) {
            fhp_decimal_format(&d, buf);
            fail("jsonld.c:%d: %s is %s, want none", line, property, buf);
        }
        return;
    }
    if (!found) {
        fail("jsonld.c:%d: %s is no number, want %s", line, property, want);
        return;
    }
    fhp_decimal_format(&d, buf);
    if (strcmp(buf, want) != 0) fail("jsonld.c:%d: %s is %s, want %s", line, property, buf, want);
}
#define DECIMAL_IS(item, property, want) decimal_is(__LINE__, item, property, want)

static fhp_str get_string(const fhp_item *item, const char *property) { return fhp_item_string(item, property, NULL); }

/* ----- what the shops write ----- */

static void test_product_with_an_offer(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@context\":\"https://schema.org\",\"@type\":\"Product\",\"name\":\"X\",\"offers\":{\"@type\":\"Offer\",\"price\":\"21699\",\"priceCurrency\":\"RUB\"}}");
    const fhp_item *product, *offer;
    CHECK(data->items.len == 1);
    CHECK(data->error_count == 0);
    product = &data->items.items[0];
    CHECK(product->source == FHP_SOURCE_JSONLD);
    STRS_ARE(product->types, 1, "Product");
    CHECK(fhp_item_is(product, "Product"));
    CHECK(fhp_item_is(product, "product"));
    CHECK(fhp_item_is(product, "https://schema.org/Product"));
    CHECK(!fhp_item_is(product, "Offer"));
    STR_IS(get_string(product, "name"), "X");
    offer = fhp_item_item(product, "offers", NULL);
    CHECK(offer && fhp_item_is(offer, "Offer"));
    DECIMAL_IS(offer, "price", "21699");
    STR_IS(get_string(offer, "price"), "21699");
    STR_IS(get_string(offer, "priceCurrency"), "RUB");
    CHECK(fhp_structured_find(data, "Product", NULL) == product);
    DECIMAL_IS(fhp_structured_find(data, "Offer", NULL), "price", "21699");
}

static void test_graph_is_opened(void) {
    const fhp_structured_data *data = read_blocks(1,
        "{\"@context\":\"https://schema.org/\",\"@graph\":[{\"@type\":\"BreadcrumbList\",\"itemListElement\":[{\"@type\":\"ListItem\",\"position\":1,\"name\":\"Главная\",\"item\":\"https://www.mvideo.ru/\"}]},\n"
        "{\"@type\":\"Product\",\"name\":\"Смартфон Apple iPhone 16 128GB Black (без RuStore)\",\"sku\":\"30074323\",\"brand\":{\"@type\":\"Brand\",\"name\":\"Apple\"},\n"
        "\"offers\":{\"@type\":\"Offer\",\"url\":\"https://www.mvideo.ru/products/30074323\",\"price\":69999,\"priceCurrency\":\"RUB\",\"availability\":\"https://schema.org/InStock\"}}]}");
    const fhp_item *product = fhp_structured_find(data, "Product", NULL), *offer;
    FIRST_TYPES_ARE(data->items, 2, "BreadcrumbList", "Product");
    CHECK(product != NULL);
    if (!product) return;
    STR_IS(get_string(fhp_item_item(product, "brand", NULL), "name"), "Apple");
    STR_IS(get_string(product, "sku"), "30074323");
    offer = fhp_item_item(product, "offers", NULL);
    DECIMAL_IS(offer, "price", "69999");
    STR_IS(get_string(offer, "price"), "69999");
    STR_IS(get_string(offer, "availability"), "https://schema.org/InStock");
    STR_IS(get_string(fhp_structured_find(data, "ListItem", NULL), "name"), "Главная");
}

static void test_array_at_the_top(void) {
    const fhp_structured_data *data = read_blocks(1,
        "[{\"@context\":\"https://schema.org\",\"@type\":\"ProductGroup\",\"@id\":\"https://www.nike.com/t/air-force-1#group\",\"name\":\"Air Force 1 Low Men's Shoes\",\"productGroupID\":\"XVPIszaq\",\n"
        "\"hasVariant\":[{\"@type\":\"Product\",\"name\":\"Size 6\",\"size\":\"6\",\"offers\":{\"@type\":\"Offer\",\"price\":73.97,\"priceCurrency\":\"USD\"}},\n"
        "{\"@type\":\"Product\",\"name\":\"Size 6.5\",\"size\":\"6.5\",\"offers\":{\"@type\":\"Offer\",\"price\":\"73.97\",\"priceCurrency\":\"USD\",\"availability\":\"https://schema.org/OutOfStock\"}}]}]");
    fhp_items variants;
    CHECK(data->items.len == 1);
    if (data->items.len != 1) return;
    CHECK(eq(data->items.items[0].id, "https://www.nike.com/t/air-force-1#group"));
    CHECK(!fhp_item_is(&data->items.items[0], "Product"));
    variants = fhp_structured_find_all(data, "Product", NULL);
    CHECK(variants.len == 2);
    if (variants.len != 2) return;
    STR_IS(get_string(&variants.items[0], "size"), "6");
    STR_IS(get_string(&variants.items[1], "size"), "6.5");
    DECIMAL_IS(fhp_item_item(&variants.items[0], "offers", NULL), "price", "73.97");
    DECIMAL_IS(fhp_item_item(&variants.items[1], "offers", NULL), "price", "73.97");
    CHECK(fhp_item_items(&data->items.items[0], "hasVariant", NULL).len == 2);
    CHECK(fhp_structured_find_by_id(data, "https://www.nike.com/t/air-force-1#group", NULL) == &data->items.items[0]);
}

static void test_trailing_comma_after_the_block(void) {
    const fhp_structured_data *data = read_html(
        "<script type=\"application/ld+json\">\n"
        "{\"@context\":\"https://schema.org\",\"@type\":\"BreadcrumbList\",\"itemListElement\":[\n"
        "{\"@type\":\"ListItem\",\"position\":1,\"item\":{\"@id\":\"https://kaspi.kz/shop/\",\"name\":\"Kaspi Магазин\"}},\n"
        "{\"@type\":\"ListItem\",\"position\":2,\"item\":{\"@id\":\"https://kaspi.kz/shop/c/smartphones%20and%20gadgets\",\"name\":\"Телефоны и гаджеты\"}},\n"
        "{\"@type\":\"ListItem\",\"position\":3,\"item\":{\"@id\":\"https://kaspi.kz/shop/c/smartphones\",\"name\":\"Смартфоны\"}}]},\n"
        "</script>",
        NULL);
    fhp_items crumbs;
    CHECK(data->error_count == 0);
    crumbs = fhp_item_items(fhp_structured_find(data, "BreadcrumbList", NULL), "itemListElement", NULL);
    CHECK(crumbs.len == 3);
    if (crumbs.len != 3) return;
    /* "item" has a name of its own: a crumb, not a reference to follow */
    STR_IS(get_string(fhp_item_item(&crumbs.items[0], "item", NULL), "name"), "Kaspi Магазин");
    STR_IS(get_string(fhp_item_item(&crumbs.items[1], "item", NULL), "name"), "Телефоны и гаджеты");
    STR_IS(get_string(fhp_item_item(&crumbs.items[2], "item", NULL), "name"), "Смартфоны");
    STR_IS(get_string(&crumbs.items[0], "position"), "1");
    STR_IS(get_string(&crumbs.items[2], "position"), "3");
    STR_IS(fhp_item_url(&crumbs.items[2], "item", NULL), "https://kaspi.kz/shop/c/smartphones");
}

static void test_relative_addresses(void) {
    const char *block =
        "{\"@context\":\"https://schema.org\",\"@type\":\"BreadcrumbList\",\"itemListElement\":[\n"
        "{\"@type\":\"ListItem\",\"position\":1,\"name\":\"Главная\",\"item\":\"/\"},\n"
        "{\"@type\":\"ListItem\",\"position\":2,\"name\":\"Электроника\",\"item\":\"/c/el\"},\n"
        "{\"@type\":\"ListItem\",\"position\":3,\"item\":{\"@id\":\"/c/phones\",\"name\":\"Смартфоны\"}}]}";
    const fhp_structured_data *data = read_blocks_url("https://shop.example.com/p/iphone-16", 1, block);
    fhp_items crumbs = fhp_item_items(fhp_structured_find(data, "BreadcrumbList", NULL), "itemListElement", NULL);
    CHECK(crumbs.len == 3);
    if (crumbs.len != 3) return;
    STR_IS(fhp_item_url(&crumbs.items[0], "item", NULL), "https://shop.example.com/");
    STR_IS(fhp_item_url(&crumbs.items[1], "item", NULL), "https://shop.example.com/c/el");
    STR_IS(fhp_item_url(&crumbs.items[2], "item", NULL), "https://shop.example.com/c/phones");
    /* without the address of the page they stay as written */
    data = read_blocks(1, block);
    crumbs = fhp_item_items(fhp_structured_find(data, "BreadcrumbList", NULL), "itemListElement", NULL);
    CHECK(crumbs.len == 3);
    if (crumbs.len == 3) STR_IS(fhp_item_url(&crumbs.items[1], "item", NULL), "/c/el");
}

static void test_images(void) {
    const fhp_structured_data *data = read_blocks_url("https://example.com/p/1", 1,
        "{\"@type\":\"Product\",\"name\":\"x\",\n"
        " \"image\":[\"/i/1.jpg\",{\"@type\":\"ImageObject\",\"url\":\"https://cdn.example.com/2.jpg\"},{\"@type\":\"ImageObject\",\"contentUrl\":\"3.jpg\"}],\n"
        " \"logo\":{\"@type\":\"ImageObject\",\"url\":\"/logo.png\"}}");
    const fhp_item *product = &data->items.items[0];
    STR_IS(fhp_item_url(product, "image", NULL), "https://example.com/i/1.jpg");
    STRS_ARE(fhp_item_urls(product, "image", NULL), 3, "https://example.com/i/1.jpg", "https://cdn.example.com/2.jpg", "https://example.com/p/3.jpg");
    STR_IS(fhp_item_url(product, "logo", NULL), "https://example.com/logo.png");
    STR_IS(fhp_item_url(product, "video", NULL), NULL);
    CHECK(fhp_item_urls(product, "video", NULL).len == 0);
}

static void test_html_entities_in_strings(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":\"Product\",\"name\":\"Сметана 15%, 250&nbsp;г\",\"brand\":\"Tom &amp; Jerry\",\"description\":\"AT&T  \"}");
    const fhp_item *product = &data->items.items[0];
    STR_IS(get_string(product, "name"), "Сметана 15%, 250\xC2\xA0г");
    STR_IS(get_string(product, "brand"), "Tom & Jerry");
    STR_IS(get_string(product, "description"), "AT&T");
    /* the value itself is as the page wrote it */
    STR_IS(fhp_json_get(product->value, "brand")->str, "Tom &amp; Jerry");
}

static void test_references_by_id(void) {
    const fhp_structured_data *data = read_blocks(1,
        "{\"@context\":\"https://schema.org\",\"@graph\":[\n"
        " {\"@type\":\"WebPage\",\"@id\":\"https://example.com/p/#webpage\",\"name\":\"Page\",\"breadcrumb\":{\"@id\":\"https://example.com/p/#breadcrumb\"},\"isPartOf\":{\"@id\":\"https://example.com/#website\"}},\n"
        " {\"@type\":\"BreadcrumbList\",\"@id\":\"https://example.com/p/#breadcrumb\",\"itemListElement\":[{\"@type\":\"ListItem\",\"position\":1,\"name\":\"Home\"}]},\n"
        " {\"@type\":\"WebSite\",\"@id\":\"https://example.com/#website\",\"name\":\"Example\",\"publisher\":{\"@id\":\"https://example.com/#org\"}},\n"
        " {\"@type\":\"Organization\",\"@id\":\"https://example.com/#org\",\"name\":\"Example Inc.\",\"logo\":{\"@type\":\"ImageObject\",\"@id\":\"https://example.com/#logo\",\"url\":\"https://example.com/logo.png\"}}]}");
    const fhp_item *page = fhp_structured_find(data, "WebPage", NULL), *missing, *logo, *crumbs;
    CHECK(page != NULL);
    if (!page) return;
    CHECK(fhp_item_item(page, "breadcrumb", NULL)->value == fhp_structured_find(data, "BreadcrumbList", NULL)->value);
    STR_IS(get_string(fhp_item_item(fhp_item_item(page, "isPartOf", NULL), "publisher", NULL), "name"), "Example Inc.");
    /* an id that is nowhere on the page: the reference itself */
    missing = fhp_item_item(&read_blocks(1, "{\"@type\":\"WebPage\",\"breadcrumb\":{\"@id\":\"#none\"}}")->items.items[0], "breadcrumb", NULL);
    CHECK(missing && eq(missing->id, "#none") && missing->types.len == 0);
    /* nested items are found by id too; references are not items */
    logo = fhp_structured_find_by_id(data, "https://example.com/#logo", NULL);
    CHECK(logo != NULL);
    if (logo) STR_IS(fhp_item_url(logo, "url", NULL), "https://example.com/logo.png");
    crumbs = fhp_structured_find_by_id(data, "https://example.com/p/#breadcrumb", NULL);
    CHECK(crumbs && fhp_item_is(crumbs, "BreadcrumbList"));
    CHECK(fhp_structured_find_by_id(data, "#none", NULL) == NULL);
}

static void test_url_of_a_reference(void) {
    const fhp_structured_data *data = read_blocks(1,
        "{\"@context\":\"https://schema.org\",\"@graph\":[\n"
        " {\"@type\":\"Article\",\"@id\":\"https://example.com/p/#article\",\"image\":{\"@id\":\"https://example.com/p/#primaryimage\"},\"thumbnailUrl\":\"https://example.com/t.jpg\"},\n"
        " {\"@type\":\"ImageObject\",\"@id\":\"https://example.com/p/#primaryimage\",\"url\":\"https://example.com/photo.jpg\",\"contentUrl\":\"https://example.com/photo.jpg\"}]}");
    const fhp_item *article = fhp_structured_find(data, "Article", NULL);
    STR_IS(fhp_item_url(article, "image", NULL), "https://example.com/photo.jpg");
    STRS_ARE(fhp_item_urls(article, "image", NULL), 1, "https://example.com/photo.jpg");
    /* an id that is nowhere on the page: the id itself, as before */
    STR_IS(fhp_item_url(&read_blocks(1, "{\"@type\":\"Article\",\"image\":{\"@id\":\"https://example.com/#none\"}}")->items.items[0], "image", NULL),
           "https://example.com/#none");
}

static void test_blocks_in_order_with_positions(void) {
    const char *first = "<script type=\"application/ld+json\">{\"@type\":\"Organization\",\"name\":\"A\"}</script>";
    const char *second = "<script type=\"application/ld+json\">[{\"@type\":\"WebSite\"},{\"@type\":\"Product\",\"name\":\"B\"}]</script>";
    char html[1024];
    const fhp_structured_data *data;
    snprintf(html, sizeof html,
             "<html><head><title>t</title>%s<script>var x = {\"@type\":\"Product\"};</script>"
             "<script type=\"application/json\">{\"@type\":\"Product\"}</script></head><body><p>text</p>%s</body></html>",
             first, second);
    data = read_html(html, NULL);
    FIRST_TYPES_ARE(data->items, 3, "Organization", "WebSite", "Product");
    if (data->items.len != 3) return;
    CHECK(data->items.items[0].position == (size_t)(strstr(html, first) - html));
    CHECK(data->items.items[1].position == (size_t)(strstr(html, second) - html));
    CHECK(data->items.items[2].position == data->items.items[1].position);
}

static void test_type_attribute(void) {
    static const char *const yes[] = {"application/ld+json", "APPLICATION/LD+JSON", " application/ld+json ",
                                      "application/ld+json; charset=utf-8"};
    static const char *const no[] = {"application/json", "text/javascript", "application/ld+json2", ""};
    char html[256];
    size_t i;
    for (i = 0; i < 4; i++) {
        snprintf(html, sizeof html, "<script type=\"%s\">{\"@type\":\"Thing\"}</script>", yes[i]);
        if (read_html(html, NULL)->items.len != 1) fail("jsonld: type \"%s\" is JSON-LD", yes[i]);
        snprintf(html, sizeof html, "<script type=\"%s\">{\"@type\":\"Thing\"}</script>", no[i]);
        if (read_html(html, NULL)->items.len != 0) fail("jsonld: type \"%s\" is no JSON-LD", no[i]);
    }
    CHECK(read_html("<script>{\"@type\":\"Thing\"}</script>", NULL)->items.len == 0);
}

static void test_types(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":[\"http://schema.org/Product\",\"schema:Thing\",\"https://example.com/vocab/Widget\",\"\",\" \"]}");
    const fhp_item *item = &data->items.items[0], *untyped;
    STRS_ARE(item->types, 3, "Product", "Thing", "https://example.com/vocab/Widget");
    CHECK(fhp_item_is(item, "thing"));
    untyped = &read_blocks(1, "{\"name\":\"no type\"}")->items.items[0];
    CHECK(untyped->types.len == 0);
    STR_IS(get_string(untyped, "name"), "no type");
    /* FindAll compares the whole type */
    data = read_blocks(1, "{\"@type\":\"NewsArticle\",\"author\":{\"@type\":\"Person\",\"name\":\"A\"}}");
    CHECK(fhp_structured_find(data, "Article", NULL) == NULL);
    STR_IS(get_string(fhp_structured_find(data, "person", NULL), "name"), "A");
}

static void test_context_only_is_no_item(void) {
    const fhp_structured_data *data = read_blocks(6, "{\"@context\":\"https://schema.org\"}",
                                                  "{\"@context\":\"https://schema.org\",\"@graph\":[]}", "[]", "{}", "42", "\"text\"");
    CHECK(data->items.len == 0);
    CHECK(data->error_count == 0);
    CHECK(read_html("<script type=\"application/ld+json\"></script><script type=\"application/ld+json\">  </script>", NULL)->items.len == 0);
}

static void test_graph_root_with_a_type(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":\"WebPage\",\"name\":\"page\",\"@graph\":[{\"@type\":\"Product\",\"name\":\"p\"}]}");
    FIRST_TYPES_ARE(data->items, 2, "WebPage", "Product");
    CHECK(fhp_structured_find_all(data, "Product", NULL).len == 1); /* the graph is not walked twice */
}

/* ----- mistakes put right ----- */

static void test_raw_line_breaks(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":\"Product\",\"name\":\"Line one\nline two\",\"description\":\"a\tb\r\nc\x01\"}");
    CHECK(data->error_count == 0);
    CHECK(data->items.len == 1);
    if (data->items.len != 1) return;
    STR_IS(get_string(&data->items.items[0], "name"), "Line one\nline two");
    /* the parser keeps the CR of the page as it is */
    STR_IS(get_string(&data->items.items[0], "description"), "a\tb\r\nc\x01");
}

static void test_bad_escapes(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":\"Product\",\"name\":\"Men\\'s shoes\",\"sku\":\"A\\B\\x\",\"ok\":\"A\\\"\\\\\\/\",\"half\":\"\\u12\"}");
    const fhp_item *item;
    CHECK(data->items.len == 1);
    if (data->items.len != 1) return;
    item = &data->items.items[0];
    STR_IS(get_string(item, "name"), "Men's shoes");
    STR_IS(get_string(item, "sku"), "A\\B\\x");
    STR_IS(get_string(item, "ok"), "A\"\\/");
    STR_IS(get_string(item, "half"), "\\u12");
}

static void test_wrappers(void) {
    static const char *const blocks[] = {
        "<![CDATA[{\"@type\":\"Thing\",\"name\":\"a\"}]]>",
        "//<![CDATA[\n{\"@type\":\"Thing\",\"name\":\"a\"}\n//]]>",
        "<!--{\"@type\":\"Thing\",\"name\":\"a\"}-->",
        "{\"@type\":\"Thing\",\"name\":\"a\"};",
        " {\"@type\":\"Thing\",\"name\":\"a\",} ; ",
        "/* made by a plugin */ {\"@type\":\"Thing\", // a comment\n  \"name\":\"a\"}",
        "[{\"@type\":\"Thing\",\"name\":\"a\"},]",
    };
    size_t i;
    for (i = 0; i < sizeof blocks / sizeof blocks[0]; i++) {
        const fhp_structured_data *data = read_blocks(1, blocks[i]);
        if (data->error_count != 0 || data->items.len != 1 || !eq(get_string(&data->items.items[0], "name"), "a"))
            fail("jsonld: block %s", blocks[i]);
    }
}

static void test_several_objects(void) {
    static const char *const blocks[] = {
        "{\"@type\":\"Organization\"}{\"@type\":\"Product\"}",
        "{\"@type\":\"Organization\"} {\"@type\":\"Product\"}",
        "{\"@type\":\"Organization\"},{\"@type\":\"Product\"}",
        "{\"@type\":\"Organization\",\"name\":\"a\nb\"},\n{\"@type\":\"Product\"}",
    };
    size_t i;
    for (i = 0; i < sizeof blocks / sizeof blocks[0]; i++) {
        const fhp_structured_data *data = read_blocks(1, blocks[i]);
        if (data->error_count != 0) fail("jsonld: block %s has errors", blocks[i]);
        FIRST_TYPES_ARE(data->items, 2, "Organization", "Product");
    }
}

static void test_block_escaped_as_html(void) {
    const fhp_structured_data *data = read_blocks(2, "{&quot;@type&quot;:&quot;Product&quot;,&quot;name&quot;:&quot;Tom &amp;amp; Jerry&quot;}",
                                                  "{&#34;@type&#34;:&#34;Thing&#34;}");
    CHECK(data->error_count == 0);
    STR_IS(get_string(fhp_structured_find(data, "Product", NULL), "name"), "Tom & Jerry");
    CHECK(fhp_structured_find(data, "Thing", NULL) != NULL);
    /* mangled beyond that (seen on a page of the Telegraph): an error */
    CHECK(read_blocks(1, "{ & #34;@type&# 34;: & #34;Thing&# 34;}")->error_count == 1);
}

static void test_broken_block(void) {
    const char *blocks[] = {"{\"@type\":\"Organization\",\"name\":\"A\"}", "{\"@type\":\"Product\",\"name\":\"B\" \"price\":1}",
                            "undefined", "{\"@type\":\"Thing\"}"};
    char html[1024];
    const char *p;
    size_t scripts[4], n = 0, k;
    const fhp_structured_data *data;
    snprintf(html, sizeof html, "<html><head>");
    for (k = 0; k < 4; k++) {
        size_t len = strlen(html);
        snprintf(html + len, sizeof html - len, "<script type=\"application/ld+json\">%s</script>", blocks[k]);
    }
    for (p = strstr(html, "<script"); p; p = strstr(p + 1, "<script")) scripts[n++] = (size_t)(p - html);
    data = read_html(html, NULL);
    FIRST_TYPES_ARE(data->items, 2, "Organization", "Thing");
    CHECK(data->error_count == 2);
    if (data->error_count == 2) {
        CHECK(data->errors[0].position == scripts[1] && data->errors[1].position == scripts[2]);
        CHECK(data->errors[0].source == FHP_SOURCE_JSONLD && data->errors[0].message.len > 0);
        CHECK(data->errors[1].message.len > 0);
    }
    /* what was read before the mistake is kept */
    data = read_blocks(1, "{\"@type\":\"Organization\"}{\"@type\":\"Product\" \"name\":\"x\"}");
    FIRST_TYPES_ARE(data->items, 1, "Organization");
    CHECK(data->error_count == 1);
}

static char *repeat(const char *s, size_t n) {
    size_t len = strlen(s), i;
    char *out = (char *)malloc(len * n + 1);
    for (i = 0; i < n; i++) memcpy(out + i * len, s, len);
    out[len * n] = 0;
    return out;
}

static char *concat(int n, ...) {
    va_list ap;
    size_t len = 0;
    int i;
    char *out;
    va_start(ap, n);
    for (i = 0; i < n; i++) len += strlen(va_arg(ap, const char *));
    va_end(ap);
    out = (char *)malloc(len + 1);
    out[0] = 0;
    va_start(ap, n);
    for (i = 0; i < n; i++) strcat(out, va_arg(ap, const char *));
    va_end(ap);
    return out;
}

static void test_hostile_blocks(void) {
    char *open = repeat("[", 100000), *keys = repeat("{\"a\":", 70), *ends = repeat("}", 70), *slashes = repeat("\\", 99999),
         *xs = repeat("x", 1000000), *braces = repeat("{", 50000), *closes = repeat("}", 50000), *arrays = repeat("[", 7),
         *arrays_end = repeat("]", 7), *deep_keys = repeat("{\"a\":", 60), *deep_ends = repeat("}", 60);
    char *b1 = concat(3, keys, "1", ends), *b2 = concat(3, "{\"a\":\"", slashes, "\"}"), *b3 = concat(2, "\"", xs),
         *b4 = concat(2, braces, closes), *b5 = concat(3, arrays, "{\"@type\":\"Deep\"}", arrays_end),
         *deep = concat(3, deep_keys, "{\"@type\":\"Thing\"}", deep_ends);
    double start = now(), elapsed;
    const fhp_structured_data *data = read_blocks(6, open, b1, b2, b3, b4, b5), *d;
    elapsed = now() - start;
    if (elapsed > 10) fail("jsonld: hostile blocks took %.1f s", elapsed);
    FIRST_TYPES_ARE(data->items, 1, "Deep");
    CHECK(data->error_count == 5);
    /* deep but legal: found within the limits, not walked past them */
    d = read_blocks(1, deep);
    CHECK(d->error_count == 0);
    CHECK(fhp_structured_find_all(d, "Thing", NULL).len == 1);
    printf("jsonld hostile blocks: %.1f ms\n", elapsed * 1000);
    free(open), free(keys), free(ends), free(slashes), free(xs), free(braces), free(closes), free(arrays);
    free(arrays_end), free(deep_keys), free(deep_ends), free(b1), free(b2), free(b3), free(b4), free(b5), free(deep);
}

/* ----- values ----- */

static void test_strings_from_any_value(void) {
    const fhp_structured_data *data = read_blocks(1,
        "{\"@type\":\"Thing\",\"s\":\"  a  \",\"n\":1.50,\"t\":true,\"f\":false,\"z\":null,\"e\":\"\",\"w\":\"   \",\"arr\":[\"\", \"first\", \"second\"],\n"
        " \"nums\":[1, \"2\", null, {\"@value\":\"3\"}, {\"x\":1}, [4]],\"v\":{\"@value\":\"value\",\"@language\":\"ru\"},\"o\":{\"name\":\"x\"}}");
    const fhp_item *item = &data->items.items[0];
    STR_IS(get_string(item, "s"), "a");
    STR_IS(get_string(item, "n"), "1.50");
    STR_IS(get_string(item, "t"), "true");
    STR_IS(get_string(item, "f"), "false");
    STR_IS(get_string(item, "z"), NULL);
    STR_IS(get_string(item, "e"), NULL);
    STR_IS(get_string(item, "w"), NULL);
    STR_IS(get_string(item, "arr"), "first");
    STRS_ARE(fhp_item_strings(item, "arr", NULL), 2, "first", "second");
    STRS_ARE(fhp_item_strings(item, "nums", NULL), 4, "1", "2", "3", "4");
    STRS_ARE(fhp_item_strings(item, "s", NULL), 1, "a");
    CHECK(fhp_item_strings(item, "missing", NULL).len == 0);
    STR_IS(get_string(item, "v"), "value");
    STR_IS(get_string(item, "o"), NULL);
    STR_IS(get_string(item, "missing"), NULL);
    CHECK(fhp_item_has(item, "z"));
    CHECK(!fhp_item_has(item, "missing"));
    CHECK(fhp_item_items(item, "s", NULL).len == 0);
    CHECK(fhp_item_items(item, "o", NULL).len == 1);
    CHECK(fhp_item_items(item, "nums", NULL).len == 2);
    CHECK(fhp_item_item(item, "missing", NULL) == NULL);
}

static void test_numbers(void) {
    const fhp_structured_data *data = read_blocks(1,
        "{\"@type\":\"Offer\",\"a\":2599000,\"b\":\"86.99\",\"c\":\"1 990\",\"d\":\"1 990,50\",\"e\":\"1,990.50\",\"f\":\"1.990,50\",\"g\":\"1,990\",\"h\":\"12,5\",\n"
        " \"i\":\"1,000,000\",\"j\":\"1.000.000\",\"k\":\"-5\",\"l\":\"$86.99\",\"m\":\"\",\"n\":\"abc\",\"o\":[\"\", \"7\"],\"p\":{\"@value\":\"8.5\"},\"q\":true,\"r\":\"1'990\",\"s\":\"+3\",\"t\":1e3,\"u\":\"0.0\"}");
    const fhp_item *item = &data->items.items[0];
    /* decimal.ToString() keeps the decimals as written: 1990.50 (the .NET test compares values: 1990.5m) */
    DECIMAL_IS(item, "a", "2599000");
    DECIMAL_IS(item, "b", "86.99");
    DECIMAL_IS(item, "c", "1990");
    DECIMAL_IS(item, "d", "1990.50");
    DECIMAL_IS(item, "e", "1990.50");
    DECIMAL_IS(item, "f", "1990.50");
    DECIMAL_IS(item, "g", "1990");
    DECIMAL_IS(item, "h", "12.5");
    DECIMAL_IS(item, "i", "1000000");
    DECIMAL_IS(item, "j", "1000000");
    DECIMAL_IS(item, "k", "-5");
    DECIMAL_IS(item, "l", NULL);
    DECIMAL_IS(item, "m", NULL);
    DECIMAL_IS(item, "n", NULL);
    DECIMAL_IS(item, "o", "7");
    DECIMAL_IS(item, "p", "8.5");
    DECIMAL_IS(item, "q", NULL);
    DECIMAL_IS(item, "r", "1990");
    DECIMAL_IS(item, "s", "3");
    DECIMAL_IS(item, "t", "1000");
    DECIMAL_IS(item, "u", "0.0");
    DECIMAL_IS(item, "missing", NULL);
    {
        fhp_decimal d;
        CHECK(fhp_item_decimal(item, "d", &d) && fhp_decimal_to_double(&d) == 1990.5);
    }
}

/* ----- the document ----- */

static void test_null_document(void) {
    const fhp_structured_data *data = fhp_jsonld(NULL, A);
    CHECK(data && data->items.len == 0 && data->error_count == 0);
    CHECK(fhp_structured_find(data, "Product", A) == NULL);
    CHECK(fhp_structured_find_by_id(data, "x", A) == NULL);
    CHECK(read_html("", NULL)->items.len == 0);
    CHECK(read_html("<p>no data</p>", NULL)->items.len == 0);
}

static void test_items_outlive_the_document(void) {
    const char *html = "<script type=\"application/ld+json\">{\"@type\":\"Product\",\"name\":\"kept\"}</script>";
    fhp_arena *own = fhp_arena_new(0);
    fhp_doc *doc = fhp_parse(html, strlen(html));
    const fhp_structured_data *data = fhp_jsonld(doc, own);
    fhp_free(doc);
    STR_IS(get_string(&data->items.items[0], "name"), "kept");
    CHECK(data->items.items[0].value->kind == FHP_JSON_OBJECT);
    fhp_arena_free(own);
}

static void test_non_ascii_and_surrogates(void) {
    const fhp_structured_data *data = read_blocks(1, "{\"@type\":\"Thing\",\"name\":\"Ёлка 🎄 \\ud83c\\udf84\",\"bad\":\"\xED\xA0\x80x\"}");
    const fhp_item *item = &data->items.items[0];
    STR_IS(get_string(item, "name"), "Ёлка 🎄 🎄");
    /* a lone surrogate in the page: the parser made it U+FFFD; an escaped one is U+FFFD too (.NET throws) */
    STR_IS(get_string(item, "bad"), "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBDx");
    data = read_blocks(1, "{\"@type\":\"Thing\",\"a\":\"\\ud800x\",\"b\":\"\\udc00\",\"c\":\"\\ud83c\\u0041\"}");
    STR_IS(get_string(&data->items.items[0], "a"), "\xEF\xBF\xBDx");
    STR_IS(get_string(&data->items.items[0], "b"), "\xEF\xBF\xBD");
    STR_IS(get_string(&data->items.items[0], "c"), "\xEF\xBF\xBD" "A");
}

static void test_fixtures(void) {
    static const char *const pages[] = {"books/books.html", "quotes/quotes.html", "webscraper/laptops.html"};
    size_t i, k, len;
    for (i = 0; i < sizeof pages / sizeof pages[0]; i++) {
        char path[1024];
        char *src;
        fhp_doc *doc;
        const fhp_structured_data *data;
        snprintf(path, sizeof path, "%s/%s", FHP_TESTDATA, pages[i]);
        src = read_file(path, &len);
        if (!src) continue;
        doc = fhp_parse_url(src, len, PAGE_URL);
        data = fhp_jsonld(doc, A);
        for (k = 0; k < data->items.len; k++) CHECK(data->items.items[k].value->kind == FHP_JSON_OBJECT);
        fhp_free(doc);
        free(src);
    }
}

/* The example of the README. */
static void test_readme_example(void) {
    const char *html = "<script type=\"application/ld+json\">{\"@context\":\"https://schema.org\",\"@type\":\"Product\","
                       "\"name\":\"Kettle\",\"image\":{\"@type\":\"ImageObject\",\"url\":\"/i/kettle.jpg\"},"
                       "\"offers\":{\"@type\":\"Offer\",\"price\":\"1 990,00\",\"priceCurrency\":\"RUB\"}}</script>";
    fhp_arena *a = fhp_arena_new(0);
    fhp_doc *doc = fhp_parse_url(html, strlen(html), "https://shop.example.com/p/1");
    const fhp_structured_data *data = fhp_jsonld(doc, a);
    const fhp_item *product, *offer;
    fhp_free(doc);
    product = fhp_structured_find(data, "Product", NULL);
    CHECK(product != NULL);
    if (product) {
        fhp_decimal price;
        char text[FHP_DECIMAL_SIZE];
        offer = fhp_item_item(product, "offers", NULL);
        STR_IS(fhp_item_string(product, "name", NULL), "Kettle");
        STR_IS(fhp_item_string(offer, "priceCurrency", NULL), "RUB");
        STR_IS(fhp_item_url(product, "image", NULL), "https://shop.example.com/i/kettle.jpg");
        CHECK(fhp_item_decimal(offer, "price", &price));
        fhp_decimal_format(&price, text);
        CHECK(strcmp(text, "1990.00") == 0);
    }
    fhp_arena_free(a);
}

/* ----- the JSON reader: what System.Text.Json reads (values: their lengths as written; -1: an error after them) */

static void test_json_reader(void) {
    static const struct {
        const char *text;
        int values; /* the values read */
        int ok;
    } cases[] = {
        {"", 0, 1}, {" ", 0, 1}, {"/* x */", 0, 1}, {"// x", 0, 1}, {"/", 0, 0}, {"1", 1, 1}, {"1 2", 2, 1},
        {"1{}", 0, 0}, {"true{}", 2, 1}, {"true1", 2, 1}, {"\"a\"{}", 2, 1}, {"{}{}", 2, 1}, {"{}1", 2, 1},
        {"[1,]", 1, 1}, {"[,]", 0, 0}, {"[1,,]", 0, 0}, {"{\"a\":1,}", 1, 1}, {"{,}", 0, 0}, {"{\"a\":1,,}", 0, 0},
        {"01", 0, 0}, {"-", 0, 0}, {"-0", 1, 1}, {"1.", 0, 0}, {".5", 0, 0}, {"1e", 0, 0}, {"1e+", 0, 0},
        {"1E5", 1, 1}, {"1/**/", 1, 1}, {"1//x", 1, 1}, {"[1/**/,2]", 1, 1}, {"{\"a\"/**/:1}", 0, 0}, {"nul", 0, 0},
        {"nullx", 1, 0}, {"null x", 1, 0}, {"\"\\x\"", 0, 0}, {"\"a\tb\"", 0, 0}, {"\"\x7f\"", 1, 1}, {"[1]]", 1, 0},
        {"]", 0, 0}, {"}", 0, 0}, {"{\"a\" 1}", 0, 0}, {"{1:2}", 0, 0}, {"{\"a\":}", 0, 0}, {"[1 2]", 0, 0},
        {"1 ,2", 1, 0}, {"1,2", 1, 0}, {"{}/", 1, 0}, {"{} /* ", 1, 0}, {"{}/*x*/", 1, 1}, {"\xEF\xBB\xBF{}", 0, 0},
        {"{}\xC2\xA0", 1, 0}, {"\xC2\xA0{}", 0, 0}, {"\"\xE2\x80\xA8\"", 1, 1}, {"1\xC2\xA0", 0, 0},
        {"[true,false,null]", 1, 1}, {"tRue", 0, 0}, {"1.5e-3", 1, 1}, {"-01", 0, 0}, {"2.e3", 0, 0}, {"+1", 0, 0},
        {"Infinity", 0, 0}, {"NaN", 0, 0}, {"'a'", 0, 0}, {"{/**/\"a\":1}", 1, 1}, {"{\"a\":/**/1}", 1, 1},
        {"{\"a\":1/**/}", 1, 1}, {"{\"a\":1/**/,\"b\":2}", 1, 1}, {"{\"a\":1,/**/\"b\":2}", 1, 1}, {"[/**/1]", 1, 1},
        {"[1,/**/]", 1, 1}, {"{\"a\":1,/**/}", 1, 1}, {"{\"a\"//x\n:1}", 0, 0}, {"{\"a\": //x\n1}", 1, 1},
        {"{//x\n}", 1, 1}, {"1]", 1, 0}, {"1}", 1, 0}, {"[1}", 0, 0}, {"{\"a\":1]", 0, 0}, {"\f1", 0, 0},
        {"1\f", 0, 0}, {"\v1", 0, 0}, {"\"a\"//", 1, 1}, {"/*/", 0, 0}, {"/**", 0, 0}, {"/*a*", 0, 0},
        {"//\r1", 1, 1}, {"/x", 0, 0}, {"{}  //x\n {}", 2, 1}, {"{\"a\":1,}x", 1, 0}, {"{\"a\":[1,],}", 1, 1},
        {"[{},]", 1, 1}, {"{\"a\":1 ,}", 1, 1}, {"\"\\u00\"", 0, 0}, {"\"\\u00zz\"", 0, 0}, {"\"\\U0041\"", 0, 0},
        {"\"\\'\"", 0, 0}, {"\"\x01\"", 0, 0}, {"-1.0e+10", 1, 1}, {"1e999999999999", 1, 1},
        {"//a\xE2\x80\xA8 1", 0, 0}, {"//a\xE2\x80\xA9 1", 0, 0}, {"//a\xC2\x85 1", 0, 1}, {"/* /* */ 1", 1, 1},
        {"/* */*/ 1", 0, 0}, {"1x", 0, 0}, {"\"a\"x", 1, 0}, {"{}x", 1, 0}, {"1-", 0, 0}, {"[1]1", 2, 1},
        {"1\"a\"", 0, 0}, {"1[", 0, 0}, {"1/", 1, 0}, {"1/*", 1, 0}, {"/*\xE2\x80\xA8*/1", 1, 1},
        {"//\x01\n1", 1, 1}, {"{\"a\" :1}", 1, 1}, {"{\"a\"\n:1}", 1, 1},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        fhp_jsons values;
        fhp_str err;
        int status = fhp_json_parse(cases[i].text, strlen(cases[i].text), A, &values, &err);
        if ((status == 0) != cases[i].ok || values.len != (size_t)cases[i].values)
            fail("json: \"%s\" gives %u values, %s; want %d, %s", cases[i].text, (unsigned)values.len,
                 status ? "an error" : "ok", cases[i].values, cases[i].ok ? "ok" : "an error");
        if (status && err.len == 0) fail("json: \"%s\" has no message", cases[i].text);
    }
    /* nesting: 64 levels, not 65 */
    {
        char *o64 = repeat("[", 64), *c64 = repeat("]", 64), *o65 = repeat("[", 65), *c65 = repeat("]", 65);
        char *ok = concat(2, o64, c64), *bad = concat(2, o65, c65);
        fhp_jsons values;
        CHECK(fhp_json_parse(ok, strlen(ok), A, &values, NULL) == 0 && values.len == 1);
        CHECK(fhp_json_parse(bad, strlen(bad), A, &values, NULL) != 0 && values.len == 0);
        free(o64), free(c64), free(o65), free(c65), free(ok), free(bad);
    }
    /* values: order, members given twice, numbers as written, escapes */
    {
        const char *text = "{\"b\":1.50,\"a\":[true,null,-0e+1],\"b\":\"x\\ty\\u00e9\\ud83c\\udf84\\/\",\"\\u0041\":{}}";
        fhp_jsons values;
        const fhp_json *v;
        CHECK(fhp_json_parse(text, strlen(text), A, &values, NULL) == 0 && values.len == 1);
        v = &values.items[0];
        CHECK(v->kind == FHP_JSON_OBJECT && v->len == 4);
        CHECK(eq(v->names[0], "b") && eq(v->items[0].str, "1.50") && v->items[0].kind == FHP_JSON_NUMBER);
        CHECK(eq(fhp_json_get(v, "b")->str, "x\ty\xC3\xA9\xF0\x9F\x8E\x84/"));
        CHECK(eq(v->names[3], "A"));
        CHECK(fhp_json_get(v, "a")->len == 3 && eq(fhp_json_get(v, "a")->items[2].str, "-0e+1"));
        CHECK(fhp_json_get(v, "none") == NULL && fhp_json_get(fhp_json_get(v, "a"), "b") == NULL);
        STR_IS(fhp_json_write(v, A), "{\"b\":1.50,\"a\":[true,null,-0e+1],\"b\":\"x\\ty\xC3\xA9\xF0\x9F\x8E\x84/\",\"A\":{}}");
    }
}

/* decimals as .NET reads them (JsonElement.TryGetDecimal: "n"; decimal.TryParse of GetDecimal for strings: "s") and
   writes them; NULL: none. The results come from .NET 10. */
static void test_decimals(void) {
    static const char *const cases[][2] = {
        {"n 1.50", "1.50"}, {"n 1.500000", "1.500000"}, {"n 0.0", "0.0"}, {"n -0", "0"}, {"n -0.0", "0.0"},
        {"n 0e5", "0"}, {"n 0e-5", "0.00000"}, {"n 0.000e-30", "0.0000000000000000000000000000"}, {"n 1e3", "1000"},
        {"n 1.5e1", "15"}, {"n 100e-2", "1.00"}, {"n 1E-28", "0.0000000000000000000000000001"},
        {"n 1E-29", "0.0000000000000000000000000000"}, {"n 1E-30", "0.0000000000000000000000000000"},
        {"n 5E-29", "0.0000000000000000000000000000"}, {"n 6E-29", "0.0000000000000000000000000001"},
        {"n 1E28", "10000000000000000000000000000"}, {"n 1E29", NULL},
        {"n 79228162514264337593543950335", "79228162514264337593543950335"},
        {"n 79228162514264337593543950336", NULL},
        {"n 7.9228162514264337593543950335E28", "79228162514264337593543950335"},
        {"n 0.1234567890123456789012345678901", "0.1234567890123456789012345679"},
        {"n 1.0000000000000000000000000005", "1.0000000000000000000000000005"},
        {"n 1.0000000000000000000000000015", "1.0000000000000000000000000015"},
        {"n 123456789012345678901234567890123456789", NULL}, {"n 1e999999999999", NULL},
        {"n 1e-999999999999", "0.0000000000000000000000000000"},
        {"n 12345678901234567890.12345678901234567890", "12345678901234567890.123456789"},
        {"n 0.00000000000000000000000000000000000001", "0.0000000000000000000000000000"},
        {"n 1.00000000000000000000000000000000000001", "1.0000000000000000000000000000"},
        {"s 1.50", "1.50"}, {"s -0", "0"}, {"s -0.0", "0.0"}, {"s 0.0", "0.0"}, {"s .5", "0.5"}, {"s 5.", "5"},
        {"s -.5", "-0.5"}, {"s 79228162514264337593543950335", "79228162514264337593543950335"},
        {"s 79228162514264337593543950336", NULL},
        {"s 0.1234567890123456789012345678901", "0.1234567890123456789012345679"},
        {"s 0.00000000000000000000000000000000000001", "0.0000000000000000000000000000"},
        {"s 12345678901234567890.12345678901234567890", "12345678901234567890.123456789"},
        /* a half at the 30th digit: JsonElement.TryGetDecimal (Utf8Parser) rounds it up, decimal.TryParse to even */
        {"n 1.22222222222222222222222222225", "1.2222222222222222222222222223"},
        {"s 1.22222222222222222222222222225", "1.2222222222222222222222222222"},
        {"n 2222222222222222222222222222.25", "2222222222222222222222222222.3"},
        {"s 2222222222222222222222222222.25", "2222222222222222222222222222.2"},
        {"n -0.080634552019007033850709052505E+9", "-80634552.01900703385070905251"},
        {"n 80634552.019007033850709052505", "80634552.01900703385070905250"},
        {"n 0.122222222222222222222222222250", "0.1222222222222222222222222222"},
        {"n 0.0000000000000000000000000000122222222222222222222222222225E30", "12.222222222222222222222222223"},
        {"n -450E-30", "-0.0000000000000000000000000004"},
        {"s 1 990,50", "1990.50"}, {"s -", NULL}, {"s +", NULL}, {"s .", NULL}, {"s 1,990", "1990"},
        {"s 1,99", "1.99"}, {"s 1.2.3,4", "123.4"}, {"s \xD9\xA3", NULL}, {"s \xEF\xBC\x95", NULL},
        {"s 1\xC2\xA0" "000", "1000"},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char html[512];
        const char *text = cases[i][0] + 2;
        const fhp_structured_data *data;
        if (cases[i][0][0] == 'n')
            snprintf(html, sizeof html, "<script type=\"application/ld+json\">{\"@type\":\"T\",\"x\":%s}</script>", text);
        else
            snprintf(html, sizeof html, "<script type=\"application/ld+json\">{\"@type\":\"T\",\"x\":\"%s\"}</script>", text);
        data = read_html(html, NULL);
        if (data->items.len != 1)
            fail("decimal %s: no item", cases[i][0]);
        else
            DECIMAL_IS(&data->items.items[0], "x", cases[i][1]);
    }
}

/* Addresses made absolute as System.Uri makes them (the results come from .NET 10 on Windows, page URL PAGE_URL). Not
   followed: the Windows file paths System.Uri reads in links ("C:\x", "c:/x", "x:/y", "\\host\share", "x|y"), and the
   case System.Uri keeps in some non-ASCII hosts ("//É/x" stays "É", "//ÉXAMPLE.com/x" is "éxample.com"). */
static void test_urls_as_system_uri(void) {
    static const char *const cases[][2] = {
        {"A\\B\\x", "https://example.com/catalog/A/B/x"},
        {"a/b\\c?d\\e#f\\g", "https://example.com/catalog/a/b/c?d\\e#f\\g"},
        {"\\x", "https://example.com/x"},
        {"/\\x", "https://example.com//x"},
        {"/\\/x", "https://example.com///x"},
        {"\\\\", "https://example.com//"},
        {"\\/x", "https://x/"},
        {"a\\..\\b", "https://example.com/catalog/b"},
        {"%", "https://example.com/catalog/%25"},
        {"%%41", "https://example.com/catalog/%25A"},
        {"100%", "https://example.com/catalog/100%25"},
        {"%ZZ?%ZZ#%ZZ", "https://example.com/catalog/%25ZZ?%25ZZ#%25ZZ"},
        {"/%zz/", "https://example.com/%25zz/"},
        {"\xEF\xBF\xBD?\xEF\xBF\xBD#\xEF\xBF\xBD", "https://example.com/catalog/%EF%BF%BD?%EF%BF%BD#%EF%BF%BD"},
        {"%ef%bf%bd", "https://example.com/catalog/%ef%bf%bd"},
        {"\xEF\xBF\xBF", "https://example.com/catalog/%EF%BF%BF"},
        {"\xF4\x8F\xBF\xBF", "https://example.com/catalog/%F4%8F%BF%BF"},
        {"\xEF\xB7\x90", "https://example.com/catalog/%EF%B7%90"},
        {"Главная", "https://example.com/catalog/Главная"},
        {"%D0%93", "https://example.com/catalog/Г"},
        {".%2E/x", "https://example.com/x"},
        {"%2e", "https://example.com/catalog/"},
        {"x/%2e%2E/y", "https://example.com/catalog/y"},
        {"https:x", "https://example.com/catalog/x"},
        {"HTTPS:x", "https://example.com/catalog/x"},
        {"https:/x", "https://example.com/x"},
        {"https:../x", "https://example.com/x"},
        {"https:", "https://example.com/catalog/page-1.html?sort=asc#top"},
        {"https:?q", "https://example.com/catalog/?q"},
        {"https:#f", "https://example.com/catalog/#f"},
        {"https:\\x", "https://example.com/x"},
        {"https:\\\\x", "https:\\\\x"},
        {"http:x", "http:x"},
        {"a:", "https://example.com/catalog/a:"},
        {":x", "https://example.com/catalog/:x"},
        {"ab:", "ab:"},
        {"javascript:", "javascript:"},
        {"//", "//"},
        {"///x", "///x"},
        {"//a%zz.com/", "//a%zz.com/"},
        {"//ho\\st/x", "//ho\\st/x"},
        {"//[::1]/", "https://[::1]/"},
        {"//[1]/x", "//[1]/x"},
        {"//1/x", "https://0.0.0.1/x"},
        {"//127.1:8080/x", "https://127.0.0.1:8080/x"},
        {"//0x7f.1/x", "https://127.0.0.1/x"},
        {"//010.1/x", "https://8.0.0.1/x"},
        {"//1.2.65535/x", "https://1.2.255.255/x"},
        {"//4294967296/x", "https://4294967296/x"},
        {"//08/x", "https://08/x"},
        {"//1./x", "https://1./x"},
        {"//1..2/x", "//1..2/x"},
        {"//.a/x", "//.a/x"},
        {"//a+b/x", "//a+b/x"},
        {"//a=b/x", "//a=b/x"},
        {"//:80/x", "//:80/x"},
        {"//a_b/x", "https://a_b/x"},
        {"//u:p@h/x", "https://u:p@h/x"},
        {"a#b#c", "https://example.com/catalog/a#b#c"},
        {"x#\\y", "https://example.com/catalog/x#\\y"},
        {"%5C", "https://example.com/catalog/%5C"},
        {"a%20b", "https://example.com/catalog/a b"},
        {"a%2Fb", "https://example.com/catalog/a%2Fb"},
        {"p%3Cq?a%3Cb#c%3Cd", "https://example.com/catalog/p<q?a<b#c<d"},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char html[512], json[256];
        size_t k, n = 0;
        const fhp_structured_data *data;
        const char *s = cases[i][0];
        for (k = 0; s[k] && n < sizeof json - 3; k++) { /* as a JSON string */
            if (s[k] == '\\' || s[k] == '"') json[n++] = '\\';
            json[n++] = s[k];
        }
        json[n] = 0;
        snprintf(html, sizeof html, "<script type=\"application/ld+json\">{\"@type\":\"T\",\"u\":\"%s\"}</script>", json);
        {
            fhp_doc *doc = fhp_parse_url(html, strlen(html), PAGE_URL);
            data = fhp_jsonld(doc, A);
            fhp_free(doc);
        }
        if (data->items.len != 1) {
            fail("url of %s: no item", s);
            continue;
        }
        {
            fhp_str got = fhp_item_url(&data->items.items[0], "u", NULL);
            if (!eq(got, cases[i][1])) fail("url of \"%s\": \"%.*s\", want \"%s\"", s, (int)got.len, got.ptr, cases[i][1]);
        }
    }
}

/* ----- JsonLd() of the conformance pages as .NET gives it ----- */

static size_t n_items, n_getters, n_found, n_errors;
static int max_diffs = 5; /* reported per page */

typedef struct ctx {
    const char *page;
    int failed;
} ctx;

static void differ(ctx *c, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (c->failed < max_diffs) fail("%s: %s", c->page, buf);
    c->failed++;
}

static int same_value(const fhp_json *v, const jvalue *w) {
    size_t i;
    if (!w) return 0;
    switch (v->kind) {
    case FHP_JSON_NULL: return w->type == J_NULL;
    case FHP_JSON_TRUE: return w->type == J_BOOL && w->b;
    case FHP_JSON_FALSE: return w->type == J_BOOL && !w->b;
    case FHP_JSON_NUMBER:
    case FHP_JSON_STRING:
        return w->type == (v->kind == FHP_JSON_NUMBER ? J_NUMBER : J_STRING) && w->len == v->str.len &&
               (v->str.len == 0 || memcmp(w->str, v->str.ptr, v->str.len) == 0);
    case FHP_JSON_ARRAY:
        if (w->type != J_ARRAY || w->count != v->len) return 0;
        for (i = 0; i < v->len; i++)
            if (!same_value(&v->items[i], w->items[i])) return 0;
        return 1;
    default:
        if (w->type != J_OBJECT || w->count != v->len) return 0;
        for (i = 0; i < v->len; i++) {
            if (w->key_lens[i] != v->names[i].len || (v->names[i].len && memcmp(w->keys[i], v->names[i].ptr, v->names[i].len)))
                return 0;
            if (!same_value(&v->items[i], w->items[i])) return 0;
        }
        return 1;
    }
}

/* A string field: JSON null is "". */
static int same_str(fhp_str s, const jvalue *w) {
    if (!w || w->type == J_NULL) return s.len == 0;
    return w->type == J_STRING && w->len == s.len && (s.len == 0 || memcmp(w->str, s.ptr, s.len) == 0);
}

static int same_strs(fhp_strs s, const jvalue *w) {
    size_t i;
    if (!w || w->type != J_ARRAY || w->count != s.len) return 0;
    for (i = 0; i < s.len; i++)
        if (!same_str(s.items[i], w->items[i])) return 0;
    return 1;
}

static int same_short(const fhp_item *it, const jvalue *w) {
    return w && w->type == J_OBJECT && same_strs(it->types, json_get(w, "types")) && same_str(it->id, json_get(w, "id")) &&
           same_value(it->value, json_get(w, "value"));
}

static int same_items(fhp_items items, const jvalue *w) {
    size_t i;
    if (!w || w->type != J_ARRAY || w->count != items.len) return 0;
    for (i = 0; i < items.len; i++)
        if (!same_short(&items.items[i], w->items[i])) return 0;
    return 1;
}

/* The name as a C string (NULL when it holds a 0 byte: the C API cannot ask for it). */
static const char *zname(const char *s, size_t len, char *buf, size_t size) {
    if (len >= size || memchr(s, 0, len)) return NULL;
    memcpy(buf, s, len);
    buf[len] = 0;
    return buf;
}

static void print_json(char *buf, size_t size, fhp_str s) { snprintf(buf, size, "%.*s", (int)(s.len < 300 ? s.len : 300), s.ptr); }

/* The types and ids of the values, as Features.cs collects them (sorted sets: only the count is compared). */
static void collect(const fhp_json *v, int depth, size_t *types, size_t *ids) {
    size_t i;
    if (depth > 64) return;
    if (v->kind == FHP_JSON_ARRAY) {
        for (i = 0; i < v->len; i++) collect(&v->items[i], depth + 1, types, ids);
        return;
    }
    if (v->kind != FHP_JSON_OBJECT) return;
    for (i = 0; i < v->len; i++) {
        const fhp_json *x = &v->items[i];
        if (eq(v->names[i], "@type")) {
            if (x->kind == FHP_JSON_STRING) (*types)++;
            else if (x->kind == FHP_JSON_ARRAY) {
                size_t k;
                for (k = 0; k < x->len; k++) *types += x->items[k].kind == FHP_JSON_STRING;
            }
        } else if (eq(v->names[i], "@id") && x->kind == FHP_JSON_STRING) {
            (*ids)++;
        } else {
            collect(x, depth + 1, types, ids);
        }
    }
}

static void compare_jsonld(ctx *c, const fhp_structured_data *data, const jvalue *want) {
    const jvalue *items = json_get(want, "items"), *errors = json_get(want, "errors"), *find = json_get(want, "findAll"),
                 *by_id = json_get(want, "findById");
    size_t i, k;
    char name[4096], buf[1024];
    if (!items || !errors || !find || !by_id) {
        differ(c, "no jsonLd in the expected data");
        return;
    }
    if (items->count != data->items.len) {
        differ(c, "%u items, want %u", (unsigned)data->items.len, (unsigned)items->count);
        return;
    }
    for (i = 0; i < data->items.len; i++) {
        const fhp_item *it = &data->items.items[i];
        const jvalue *w = items->items[i], *getters = json_get(w, "getters"), *pos = json_get(w, "position");
        size_t distinct = 0;
        n_items++;
        if (!same_strs(it->types, json_get(w, "types"))) differ(c, "item %u: types", (unsigned)i);
        if (!same_str(it->id, json_get(w, "id"))) differ(c, "item %u: id \"%.*s\"", (unsigned)i, (int)it->id.len, it->id.ptr);
        if (!pos || pos->type != J_NUMBER || (size_t)pos->num != it->position)
            differ(c, "item %u: position %u", (unsigned)i, (unsigned)it->position);
        if (!same_value(it->value, json_get(w, "value"))) {
            print_json(buf, sizeof buf, fhp_json_write(it->value, A));
            differ(c, "item %u: value %s", (unsigned)i, buf);
        }
        /* the getters of every property (of one given twice: once, the getters read the last one) */
        for (k = 0; k < it->value->len; k++) {
            size_t j;
            int seen = 0;
            for (j = 0; j < k; j++)
                seen |= it->value->names[j].len == it->value->names[k].len &&
                        memcmp(it->value->names[j].ptr, it->value->names[k].ptr, it->value->names[k].len) == 0;
            distinct += !seen;
        }
        if (!getters || getters->type != J_OBJECT || getters->count != distinct) {
            differ(c, "item %u: getters of %u properties", (unsigned)i, (unsigned)distinct);
            continue;
        }
        for (k = 0; k < getters->count; k++) {
            const jvalue *g = getters->items[k], *dec = json_get(g, "decimal");
            const char *p = zname(getters->keys[k], getters->key_lens[k], name, sizeof name);
            fhp_decimal d;
            int has_dec;
            fhp_str s;
            if (!p) continue;
            n_getters++;
            s = fhp_item_string(it, p, A);
            if (!same_str(s, json_get(g, "string")))
                differ(c, "item %u, %s: string \"%.*s\"", (unsigned)i, p, (int)s.len, s.ptr);
            if (!same_strs(fhp_item_strings(it, p, A), json_get(g, "strings"))) differ(c, "item %u, %s: strings", (unsigned)i, p);
            has_dec = fhp_item_decimal(it, p, &d);
            if (has_dec) fhp_decimal_format(&d, buf);
            if (!dec || (dec->type == J_NULL ? has_dec : !has_dec || dec->type != J_STRING || strcmp(dec->str, buf) != 0))
                differ(c, "item %u, %s: decimal %s, want %s", (unsigned)i, p, has_dec ? buf : "none",
                       dec && dec->type == J_STRING ? dec->str : "none");
            s = fhp_item_url(it, p, A);
            if (!same_str(s, json_get(g, "url"))) {
                const jvalue *u = json_get(g, "url");
                differ(c, "item %u, %s: url \"%.*s\", want \"%s\"", (unsigned)i, p, (int)s.len, s.ptr,
                       u && u->type == J_STRING ? u->str : "null");
            }
            if (!same_strs(fhp_item_urls(it, p, A), json_get(g, "urls"))) differ(c, "item %u, %s: urls", (unsigned)i, p);
            if (!same_items(fhp_item_items(it, p, A), json_get(g, "items"))) differ(c, "item %u, %s: items", (unsigned)i, p);
        }
    }
    if (errors->count != data->error_count) {
        differ(c, "%u errors, want %u", (unsigned)data->error_count, (unsigned)errors->count);
    } else {
        for (i = 0; i < errors->count; i++) {
            n_errors++;
            if ((size_t)errors->items[i]->num != data->errors[i].position)
                differ(c, "error %u at %u", (unsigned)i, (unsigned)data->errors[i].position);
        }
    }
    {
        size_t types = 0, ids = 0;
        for (i = 0; i < data->items.len; i++) collect(data->items.items[i].value, 0, &types, &ids);
        /* the expected keys are a set: there are at most as many as the types written */
        if (find->count > types || by_id->count > ids) differ(c, "findAll / findById: more keys than types / ids");
        if ((find->count == 0) != (types == 0) || (by_id->count == 0) != (ids == 0)) differ(c, "findAll / findById keys");
    }
    for (i = 0; i < find->count; i++) {
        const char *t = zname(find->keys[i], find->key_lens[i], name, sizeof name);
        if (!t) continue;
        n_found++;
        if (!same_items(fhp_structured_find_all(data, t, A), find->items[i])) differ(c, "findAll(\"%s\")", t);
    }
    for (i = 0; i < by_id->count; i++) {
        const char *id = zname(by_id->keys[i], by_id->key_lens[i], name, sizeof name);
        const fhp_item *it;
        if (!id) continue;
        n_found++;
        it = fhp_structured_find_by_id(data, id, A);
        if (by_id->items[i]->type == J_NULL ? it != NULL : !it || !same_short(it, by_id->items[i]))
            differ(c, "findById(\"%s\")", id);
    }
}

static double jsonld_time;

/* The pages of input/ against expected/ (the dump of Features.cs: {"jsonLd": ...}). */
static void compare_dir(const char *input, const char *expected, size_t *pages, size_t *pages_failed, size_t *bytes,
                        size_t *with_data) {
    size_t count, f;
    char **names = list_dir(expected, ".json", &count);
    if (count == 0) fail("no expected data in %s", expected);
    for (f = 0; f < count; f++) {
        char path[1024];
        size_t len, elen;
        char *src, *exp;
        jvalue *want;
        snprintf(path, sizeof path, "%s/%s.html", input, names[f]);
        src = read_file(path, &len);
        snprintf(path, sizeof path, "%s/%s.json", expected, names[f]);
        exp = read_file(path, &elen);
        want = exp ? json_parse(exp, elen) : NULL;
        if (!src || !want || want->type != J_OBJECT) {
            fail("%s: cannot read the page or the expected data", path);
        } else if (json_get(want, "jsonLd")) {
            fhp_doc *doc = fhp_parse_url(src, len, PAGE_URL);
            ctx c;
            double t0 = now();
            const fhp_structured_data *data = fhp_jsonld(doc, A);
            jsonld_time += now() - t0;
            c.page = path;
            c.failed = 0;
            compare_jsonld(&c, data, json_get(want, "jsonLd"));
            if (c.failed) (*pages_failed)++;
            if (data->items.len || data->error_count) (*with_data)++;
            fhp_free(doc);
            (*pages)++;
            *bytes += len;
        }
        fhp_arena_reset(A);
        json_free(want);
        free(exp);
        free(src);
        free(names[f]);
    }
    free(names);
}

void test_jsonld_as_dotnet(void) {
    static const char *const sets[][2] = {
        {"conformance/input", "features/expected-conformance"},
        {"features/input", "features/expected"},
    };
    size_t s, pages = 0, pages_failed = 0, bytes = 0, with_data = 0;
    const char *in = getenv("FHP_JSONLD_INPUT"), *out = getenv("FHP_JSONLD_EXPECTED");
    A = fhp_arena_new(0);
    n_items = n_getters = n_found = n_errors = 0;
    jsonld_time = 0;
    if (getenv("FHP_JSONLD_MAX_DIFFS")) max_diffs = atoi(getenv("FHP_JSONLD_MAX_DIFFS"));
    if (in && out) { /* another set of pages, dumped by the .NET tool (differential tests) */
        compare_dir(in, out, &pages, &pages_failed, &bytes, &with_data);
    } else {
        for (s = 0; s < 2; s++) {
            char input[1024], expected[1024];
            snprintf(input, sizeof input, "%s/%s", FHP_TESTDATA, sets[s][0]);
            snprintf(expected, sizeof expected, "%s/%s", FHP_TESTDATA, sets[s][1]);
            compare_dir(input, expected, &pages, &pages_failed, &bytes, &with_data);
        }
    }
    fhp_arena_free(A);
    A = NULL;
    printf("jsonld_as_dotnet: %u pages (%u differ), %u with JSON-LD: %u items, %u x 6 getters, %u findAll / findById, "
           "%u errors; JsonLd() of the pages %.1f ms (%.1f MB)\n",
           (unsigned)pages, (unsigned)pages_failed, (unsigned)with_data, (unsigned)n_items, (unsigned)n_getters,
           (unsigned)n_found, (unsigned)n_errors, jsonld_time * 1000, bytes / 1e6);
}

void test_jsonld(void) {
    A = fhp_arena_new(0);
    test_readme_example();
    test_product_with_an_offer();
    test_graph_is_opened();
    test_array_at_the_top();
    test_trailing_comma_after_the_block();
    test_relative_addresses();
    test_images();
    test_html_entities_in_strings();
    test_references_by_id();
    test_url_of_a_reference();
    test_blocks_in_order_with_positions();
    test_type_attribute();
    test_types();
    test_context_only_is_no_item();
    test_graph_root_with_a_type();
    test_raw_line_breaks();
    test_bad_escapes();
    test_wrappers();
    test_several_objects();
    test_block_escaped_as_html();
    test_broken_block();
    test_hostile_blocks();
    test_strings_from_any_value();
    test_numbers();
    test_null_document();
    test_items_outlive_the_document();
    test_non_ascii_and_surrogates();
    test_fixtures();
    test_json_reader();
    test_decimals();
    test_urls_as_system_uri();
    fhp_arena_free(A);
    A = NULL;
}
