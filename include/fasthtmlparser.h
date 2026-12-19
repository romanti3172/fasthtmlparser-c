/*
 * fasthtmlparser: a fast HTML / XML parser for scraping, with XPath 1.0 and CSS selectors.
 * A C99 port of z3l.FastHtmlParser (https://github.com/romanti3172/z3l.FastHtmlParser).
 *
 * A document is a flat list of tags in document order; each tag holds only positions in the source. Text, attributes
 * and entities are read lazily, when they are asked for, and a value that needs no decoding is a slice of the page.
 *
 * Conventions
 * - A tag is an index (fhp_node) into the document's tag list; FHP_NONE (-1) is "no tag". Functions that search
 *   take a tag to search inside, or FHP_NONE for the whole document.
 * - Strings are fhp_str: a pointer and a length, NOT zero-terminated. A missing value is an empty string
 *   (len 0, ptr never NULL). Input strings (names, selectors, URLs) are zero-terminated UTF-8.
 * - Values that are slices of the page (fhp_body, fhp_attr_raw, ...) live as long as the document. Values that are
 *   built (decoded text, lists of tags, links) are allocated in an fhp_arena the caller passes; NULL means the
 *   document's own arena (freed with the document, or emptied by fhp_arena_reset(fhp_doc_arena(doc))).
 * - A document is read-only after parsing. To read one document from several threads at once, give each thread
 *   its own arena (not NULL) and call fhp_doc_prepare() once before sharing it. Compiled CSS / XPath queries are
 *   immutable and can be shared by any number of threads and documents.
 * - The library keeps per-thread scratch buffers (reused between calls, no allocation in steady state);
 *   fhp_thread_cleanup() releases them when a thread is done with the library.
 */
#ifndef FASTHTMLPARSER_H
#define FASTHTMLPARSER_H

#include <stddef.h>
#include <stdint.h>

#include "fasthtmlparser_names.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(FHP_SHARED) && defined(_WIN32)
#if defined(FHP_BUILDING)
#define FHP_API __declspec(dllexport)
#else
#define FHP_API __declspec(dllimport)
#endif
#elif defined(FHP_SHARED) && defined(__GNUC__)
#define FHP_API __attribute__((visibility("default")))
#else
#define FHP_API
#endif

#define FHP_VERSION "1.10.0"

typedef struct fhp_doc fhp_doc;
typedef struct fhp_arena fhp_arena;
typedef struct fhp_css fhp_css;
typedef struct fhp_xpath fhp_xpath;

/* A tag: its index in document order. */
typedef int32_t fhp_node;
#define FHP_NONE (-1)

typedef struct fhp_str {
    const char *ptr;
    size_t len;
} fhp_str;

typedef struct fhp_nodes {
    const fhp_node *items;
    size_t len;
} fhp_nodes;

typedef struct fhp_strs {
    const fhp_str *items;
    size_t len;
} fhp_strs;

/* ----- arenas ----- */

/* A bump allocator for results; chunk_size 0 picks a default (16 KB). */
FHP_API fhp_arena *fhp_arena_new(size_t chunk_size);
/* Makes all the memory reusable (everything allocated in it becomes invalid); keeps the chunks. */
FHP_API void fhp_arena_reset(fhp_arena *a);
FHP_API void fhp_arena_free(fhp_arena *a);
/* Bytes handed out since the last reset. */
FHP_API size_t fhp_arena_used(const fhp_arena *a);

/* ----- documents ----- */

/* Parses an HTML or XML page. The source is copied; invalid UTF-8 sequences become U+FFFD. NULL when out of memory. */
FHP_API fhp_doc *fhp_parse(const char *src, size_t len);
/* fhp_parse and records the page URL: relative links (fhp_href, fhp_src) are resolved against it. */
FHP_API fhp_doc *fhp_parse_url(const char *src, size_t len, const char *page_url);
/* Parses without copying: src must stay valid and unchanged while the document lives, and should be valid UTF-8
   (other bytes are safe, but are read as they are). page_url may be NULL. */
FHP_API fhp_doc *fhp_parse_borrowed(const char *src, size_t len, const char *page_url);
FHP_API void fhp_free(fhp_doc *doc);

FHP_API fhp_str fhp_doc_source(const fhp_doc *doc);
/* The page URL given to fhp_parse_url, or "". */
FHP_API fhp_str fhp_doc_url(const fhp_doc *doc);
/* The number of tags (comments included). */
FHP_API size_t fhp_doc_len(const fhp_doc *doc);
/* The document's own result arena (what NULL stands for). */
FHP_API fhp_arena *fhp_doc_arena(const fhp_doc *doc);
/* Builds the lazy per-document data of the CSS selectors now, so that the document is safe to share between threads. */
FHP_API void fhp_doc_prepare(const fhp_doc *doc);
/* Releases the scratch buffers of the calling thread. */
FHP_API void fhp_thread_cleanup(void);

/* ----- tag names ----- */

/* The lower-case name of a known tag ("div", "!--" for comments); "" for FHP_TAG_NONE. */
FHP_API const char *fhp_tag_name(int tag);
/* The FHP_TAG_* of a name (ASCII case-insensitive), or FHP_TAG_NONE. */
FHP_API int fhp_lookup_tag(const char *name);

/* ----- reading a tag ----- */

/* FHP_TAG_* of the tag, or FHP_TAG_NONE for a name that is not a known one. */
FHP_API int fhp_tag(const fhp_doc *doc, fhp_node n);
/* The lower-case tag name ("div", "!--" for comments, "custom-tag", ...). */
FHP_API fhp_str fhp_name(const fhp_doc *doc, fhp_node n);
/* The nesting depth: 0 for top-level tags. */
FHP_API int fhp_depth(const fhp_doc *doc, fhp_node n);
/* Byte offsets of the opening '<' and of the last '>' (of the end tag when there is one). */
FHP_API void fhp_pos(const fhp_doc *doc, fhp_node n, size_t *start, size_t *end);
/* The inner HTML (trimmed); "" for tags that are not closed. */
FHP_API fhp_str fhp_body(const fhp_doc *doc, fhp_node n);
/* The source of the whole element; "" for tags that are not closed. */
FHP_API fhp_str fhp_outer_html(const fhp_doc *doc, fhp_node n);
/* The opening tag without '<' and '>': the name and the attributes. */
FHP_API fhp_str fhp_source(const fhp_doc *doc, fhp_node n);
/* The visible text with entities decoded: tags, comments and the content of script, style, noscript, template,
   noframes, noembed removed, whitespace collapsed; without child tags the inner text as is (trimmed). */
FHP_API fhp_str fhp_text(const fhp_doc *doc, fhp_node n, fhp_arena *a);
/* The text with the visible line structure kept (<br>, block elements and paragraphs give line breaks). */
FHP_API fhp_str fhp_text_line_breaks(const fhp_doc *doc, fhp_node n, fhp_arena *a);
/* Whether another tag starts inside this one. */
FHP_API int fhp_has_children(const fhp_doc *doc, fhp_node n);

/* The decoded value of the first attribute with the name (case-insensitive); "" when it is missing or empty. */
FHP_API fhp_str fhp_attr(const fhp_doc *doc, fhp_node n, const char *name, fhp_arena *a);
/* The value as written in the source (without quotes); "" for a missing attribute or one without a value. */
FHP_API fhp_str fhp_attr_raw(const fhp_doc *doc, fhp_node n, const char *name);
/* Whether one of the space-separated classes equals cls (case-insensitive). */
FHP_API int fhp_has_class(const fhp_doc *doc, fhp_node n, const char *cls);

/* The attributes of the opening tag in source order: (name, raw value) pairs.
       fhp_attr_iter it; fhp_str name, value;
       fhp_attrs_begin(doc, n, &it);
       while (fhp_attrs_next(&it, &name, &value)) ...                                                              */
typedef struct fhp_attr_iter {
    const char *src;
    size_t pos, end;
} fhp_attr_iter;
FHP_API void fhp_attrs_begin(const fhp_doc *doc, fhp_node n, fhp_attr_iter *it);
FHP_API int fhp_attrs_next(fhp_attr_iter *it, fhp_str *name, fhp_str *raw_value);

/* An attribute as a browser reads it (fhp_attributes). */
typedef struct fhp_attribute {
    fhp_str name;  /* in lower case (DATA-ID: data-id) */
    fhp_str value; /* character references decoded, as fhp_attr gives it; "" for an attribute without a value */
    fhp_str body;  /* the value as written in the source, as fhp_attr_raw gives it */
    int has_value; /* 0 for <input disabled>, 1 for disabled="" */
} fhp_attribute;

typedef struct fhp_attrs {
    const fhp_attribute *items;
    size_t len;
} fhp_attrs;

/* All the attributes of the tag in source order, as a browser reads them: names in lower case, values decoded, and
   of attributes with the same name only the first one (<a id=1 ID=2> has one id, 1). Empty for a comment, a doctype
   or an XML declaration. */
FHP_API fhp_attrs fhp_attributes(const fhp_doc *doc, fhp_node n, fhp_arena *a);

/* The link a browser follows: href decoded and made absolute against the page URL; an empty or missing href gives
   the page URL. */
FHP_API fhp_str fhp_href(const fhp_doc *doc, fhp_node n, fhp_arena *a);
FHP_API fhp_str fhp_href_from(const fhp_doc *doc, fhp_node n, const char *base_url, fhp_arena *a);
FHP_API fhp_str fhp_src(const fhp_doc *doc, fhp_node n, fhp_arena *a);
FHP_API fhp_str fhp_src_from(const fhp_doc *doc, fhp_node n, const char *base_url, fhp_arena *a);
/* The address of a mailto: link / the number of a tel: link (after the first ':'), or "". */
FHP_API fhp_str fhp_href_mail_to(const fhp_doc *doc, fhp_node n, fhp_arena *a);
FHP_API fhp_str fhp_href_telephone(const fhp_doc *doc, fhp_node n, fhp_arena *a);

/* ----- forms -----
   A form is its <form> tag; the functions below take that tag (from fhp_form or fhp_forms) and give what a browser
   would send when the form is submitted. */

/* A name / value pair a form sends. */
typedef struct fhp_field {
    fhp_str name, value;
} fhp_field;

typedef struct fhp_fields {
    const fhp_field *items;
    size_t len;
} fhp_fields;

/* The form of a tag: the tag itself when it is a <form>; for a control with form="id" the form with that id;
   otherwise the nearest enclosing <form>. FHP_NONE when there is none. */
FHP_API fhp_node fhp_form(const fhp_doc *doc, fhp_node n);
/* The forms inside scope (FHP_NONE: the document), in document order. */
FHP_API fhp_nodes fhp_forms(const fhp_doc *doc, fhp_node scope, fhp_arena *a);
/* The URL the form is sent to: the action attribute decoded and made absolute against the page URL, or the page URL
   when the form has no action. */
FHP_API fhp_str fhp_form_action(const fhp_doc *doc, fhp_node form, fhp_arena *a);
/* "get" (the default), "post" or "dialog" (a static string). */
FHP_API fhp_str fhp_form_method(const fhp_doc *doc, fhp_node form);
/* "application/x-www-form-urlencoded" (the default), "multipart/form-data" or "text/plain" (a static string). */
FHP_API fhp_str fhp_form_enctype(const fhp_doc *doc, fhp_node form);
/* The controls of the form in document order: the input, select, textarea and button tags inside it, and those
   outside it that name it with form="id". */
FHP_API fhp_nodes fhp_form_controls(const fhp_doc *doc, fhp_node form, fhp_arena *a);
/* The name / value pairs a browser sends when the form is submitted, in document order. As in a browser:
   - controls without a name and disabled ones (disabled, or inside <fieldset disabled>) are left out;
   - a checkbox or radio button is sent only when checked, with its value or "on"; of the radio buttons with one
     name only the last checked one is;
   - a select sends its selected options; one without multiple sends its last selected option, or the first option
     that is not disabled when none is selected; an option without a value sends its text;
   - a textarea sends its text; line breaks are sent as CR LF (in every value);
   - submit buttons are sent only as the submitter: pass the button that is "clicked" (an ASP.NET postback often
     needs it), or FHP_NONE; an image button sends name.x=0 and name.y=0;
   - file inputs are left out. */
FHP_API fhp_fields fhp_form_fields(const fhp_doc *doc, fhp_node form, fhp_node submitter, fhp_arena *a);
/* The fields as an application/x-www-form-urlencoded body ("a=1&b=x+y"), in their order, encoded as a browser
   does: ASCII letters, digits and "*-._" stay, a space is '+', every other byte is %XX. a may not be NULL. */
FHP_API fhp_str fhp_fields_encode(fhp_fields fields, fhp_arena *a);

/* ----- navigation ----- */

FHP_API fhp_node fhp_parent(const fhp_doc *doc, fhp_node n);
/* The direct children: the tags inside this one, one level deeper. */
FHP_API fhp_nodes fhp_children(const fhp_doc *doc, fhp_node n, fhp_arena *a);
/* The tag that follows / precedes in document order. */
FHP_API fhp_node fhp_next(const fhp_doc *doc, fhp_node n);
FHP_API fhp_node fhp_previous(const fhp_doc *doc, fhp_node n);
/* The next / previous tag at the same level inside the same parent. */
FHP_API fhp_node fhp_next_sibling(const fhp_doc *doc, fhp_node n);
FHP_API fhp_node fhp_previous_sibling(const fhp_doc *doc, fhp_node n);
/* The source right after the tag up to the next '<' (or the end of the page). */
FHP_API fhp_str fhp_text_after_tag_until_next_one(const fhp_doc *doc, fhp_node n);
/* The same as visible text: entities decoded, whitespace collapsed. */
FHP_API fhp_str fhp_text_no_tags_after_tag_until_next_one(const fhp_doc *doc, fhp_node n, fhp_arena *a);

/* ----- search -----
   A query selects tags by name and, optionally, class, id, attribute value, visible text, inner HTML and the source
   of the opening tag. A NULL field is no criterion. Zero-initialized it selects every tag:
       fhp_query q = {FHP_TAG_ARTICLE};  q.cls = "product_pod";
       fhp_node pod = fhp_find(doc, FHP_NONE, &q);                                                                */
typedef struct fhp_query {
    int tag;                      /* FHP_TAG_*; FHP_TAG_NONE: any tag, or the one named by name */
    const char *name;             /* any name, case-insensitive (for names that are not in FHP_TAG_*) */
    const char *cls;              /* one of the classes, case-insensitive */
    const char *id;               /* the decoded id */
    const char *attr;             /* the decoded value of attribute attr equals attr_value */
    const char *attr_value;
    const char *text;             /* the visible text (fhp_text) */
    const char *id_starts_with;
    const char *text_starts_with;
    const char *body;             /* the inner HTML (trimmed) */
    const char *body_starts_with;
    const char *source;           /* the opening tag without '<' and '>' (fhp_source) */
} fhp_query;

/* A query by name: the FHP_TAG_* when the name is a known one, the name otherwise. */
FHP_API fhp_query fhp_by_name(const char *name);
FHP_API int fhp_matches(const fhp_doc *doc, fhp_node n, const fhp_query *q);
/* The first / all tags inside scope (FHP_NONE: the document) that match q. */
FHP_API fhp_node fhp_find(const fhp_doc *doc, fhp_node scope, const fhp_query *q);
FHP_API fhp_nodes fhp_find_all(const fhp_doc *doc, fhp_node scope, const fhp_query *q, fhp_arena *a);
/* The nearest enclosing tag / next sibling / previous sibling that matches q. */
FHP_API fhp_node fhp_parent_matching(const fhp_doc *doc, fhp_node n, const fhp_query *q);
FHP_API fhp_node fhp_next_sibling_matching(const fhp_doc *doc, fhp_node n, const fhp_query *q);
FHP_API fhp_node fhp_previous_sibling_matching(const fhp_doc *doc, fhp_node n, const fhp_query *q);
/* The first tag after the end of this one that matches q (tags inside it are skipped). */
FHP_API fhp_node fhp_next_matching(const fhp_doc *doc, fhp_node n, const fhp_query *q);
/* The source between the end of the tag and the next tag that matches q; "" when there is none. */
FHP_API fhp_str fhp_text_after_until(const fhp_doc *doc, fhp_node n, const fhp_query *q);

/* ----- one-call shortcuts of z3l.FastHtmlParser (name: any tag name; scope: a tag, or FHP_NONE) ----- */

FHP_API fhp_node fhp_find_by_id(const fhp_doc *doc, fhp_node scope, const char *id);
FHP_API fhp_node fhp_find_by_name(const fhp_doc *doc, fhp_node scope, const char *name);
FHP_API fhp_node fhp_find_by_name_class(const fhp_doc *doc, fhp_node scope, const char *name, const char *cls);
FHP_API fhp_node fhp_find_by_name_id(const fhp_doc *doc, fhp_node scope, const char *name, const char *id);
FHP_API fhp_node fhp_find_by_name_text(const fhp_doc *doc, fhp_node scope, const char *name, const char *text);
FHP_API fhp_node fhp_find_by_name_body(const fhp_doc *doc, fhp_node scope, const char *name, const char *body);
FHP_API fhp_node fhp_find_by_name_attribute(const fhp_doc *doc, fhp_node scope, const char *name,
                                            const char *attribute, const char *value);
FHP_API fhp_node fhp_find_by_name_itemprop(const fhp_doc *doc, fhp_node scope, const char *name, const char *itemprop);
/* class / id / text are skipped when NULL or empty */
FHP_API fhp_node fhp_find_by_name_class_text(const fhp_doc *doc, fhp_node scope, const char *name, const char *cls,
                                             const char *text);
FHP_API fhp_node fhp_find_by_name_id_text(const fhp_doc *doc, fhp_node scope, const char *name, const char *id,
                                          const char *text);
FHP_API fhp_node fhp_find_by_name_class_body(const fhp_doc *doc, fhp_node scope, const char *name, const char *cls,
                                             const char *body);
FHP_API fhp_node fhp_find_by_name_id_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                 const char *prefix);
FHP_API fhp_node fhp_find_by_name_body_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                   const char *prefix);
/* FHP_NONE for an empty prefix */
FHP_API fhp_node fhp_find_by_name_text_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                   const char *prefix);
FHP_API fhp_node fhp_find_by_name_class_text_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                         const char *cls, const char *prefix);
FHP_API fhp_nodes fhp_find_all_by_name(const fhp_doc *doc, fhp_node scope, const char *name, fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_class(const fhp_doc *doc, fhp_node scope, const char *name, const char *cls,
                                             fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_id(const fhp_doc *doc, fhp_node scope, const char *name, const char *id,
                                          fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_attribute(const fhp_doc *doc, fhp_node scope, const char *name,
                                                 const char *attribute, const char *value, fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_itemprop(const fhp_doc *doc, fhp_node scope, const char *name,
                                                const char *itemprop, fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_id_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                      const char *prefix, fhp_arena *a);
FHP_API fhp_nodes fhp_find_all_by_name_body_starts_with(const fhp_doc *doc, fhp_node scope, const char *name,
                                                        const char *prefix, fhp_arena *a);

FHP_API int fhp_is_name_class(const fhp_doc *doc, fhp_node n, const char *name, const char *cls);
FHP_API int fhp_is_name_id(const fhp_doc *doc, fhp_node n, const char *name, const char *id);
FHP_API int fhp_is_name_text(const fhp_doc *doc, fhp_node n, const char *name, const char *text);
FHP_API int fhp_is_name_body(const fhp_doc *doc, fhp_node n, const char *name, const char *body);
FHP_API int fhp_is_name_attribute(const fhp_doc *doc, fhp_node n, const char *name, const char *attribute,
                                  const char *value);
FHP_API int fhp_is_name_itemprop(const fhp_doc *doc, fhp_node n, const char *name, const char *itemprop);
FHP_API int fhp_is_name_source(const fhp_doc *doc, fhp_node n, const char *name, const char *source);
FHP_API int fhp_is_name_class_body(const fhp_doc *doc, fhp_node n, const char *name, const char *cls,
                                   const char *body);
/* class / id / text / body are skipped when NULL or empty */
FHP_API int fhp_is_name_class_text(const fhp_doc *doc, fhp_node n, const char *name, const char *cls,
                                   const char *text);
FHP_API int fhp_is_name_id_text(const fhp_doc *doc, fhp_node n, const char *name, const char *id, const char *text);
FHP_API int fhp_is_name_class_id_body(const fhp_doc *doc, fhp_node n, const char *name, const char *cls,
                                      const char *id, const char *body);
FHP_API int fhp_is_name_text_starts_with(const fhp_doc *doc, fhp_node n, const char *name, const char *prefix);
FHP_API int fhp_is_name_body_starts_with(const fhp_doc *doc, fhp_node n, const char *name, const char *prefix);
FHP_API int fhp_is_name_id_starts_with(const fhp_doc *doc, fhp_node n, const char *name, const char *prefix);
FHP_API int fhp_is_name_class_text_starts_with(const fhp_doc *doc, fhp_node n, const char *name, const char *cls,
                                               const char *prefix);

FHP_API fhp_node fhp_parent_by_name(const fhp_doc *doc, fhp_node n, const char *name);
FHP_API fhp_node fhp_parent_by_name_class(const fhp_doc *doc, fhp_node n, const char *name, const char *cls);
FHP_API fhp_node fhp_next_by_name(const fhp_doc *doc, fhp_node n, const char *name);
FHP_API fhp_node fhp_next_by_name_class(const fhp_doc *doc, fhp_node n, const char *name, const char *cls);
FHP_API fhp_node fhp_next_sibling_by_name(const fhp_doc *doc, fhp_node n, const char *name);
FHP_API fhp_node fhp_next_sibling_by_name_class(const fhp_doc *doc, fhp_node n, const char *name, const char *cls);
FHP_API fhp_node fhp_previous_sibling_by_name(const fhp_doc *doc, fhp_node n, const char *name);
FHP_API fhp_str fhp_text_after_until_tag_by_name(const fhp_doc *doc, fhp_node n, const char *name);
FHP_API fhp_str fhp_text_after_until_tag_by_name_class(const fhp_doc *doc, fhp_node n, const char *name,
                                                       const char *cls);

/* The tags of the list at the level of the first one (the outermost tags of a find_all result), optionally with
   the name (and the class). */
FHP_API fhp_nodes fhp_first_level(const fhp_doc *doc, fhp_nodes list, fhp_arena *a);
FHP_API fhp_nodes fhp_first_level_by_name(const fhp_doc *doc, fhp_nodes list, const char *name, fhp_arena *a);
FHP_API fhp_nodes fhp_first_level_by_name_class(const fhp_doc *doc, fhp_nodes list, const char *name, const char *cls,
                                                fhp_arena *a);

/* ----- CSS selectors -----
   Type, *, #id, .class, attribute selectors ([a], =, ~=, |=, ^=, $=, *=, with the i / s flags), the four
   combinators, selector lists, :first-child, :last-child, :only-child, :*-of-type, :nth-child(An+B [of S]) and its
   relatives, :not(), :is(), :where(), :has(), :empty, :root, :scope, :link, :checked, :disabled, :enabled,
   :required, :optional, :contains("text"). As querySelectorAll: a selector run on a tag returns the tags inside it
   while the whole selector is matched against the document; :scope is the tag, and a selector may start with '>'
   for its children. */

/* NULL on an invalid selector; the message goes to err (when not NULL). */
FHP_API fhp_css *fhp_css_compile(const char *selector, char *err, size_t err_size);
FHP_API void fhp_css_free(fhp_css *q);
FHP_API fhp_nodes fhp_css_all(const fhp_css *q, const fhp_doc *doc, fhp_node scope, fhp_arena *a);
FHP_API fhp_node fhp_css_first(const fhp_css *q, const fhp_doc *doc, fhp_node scope);
/* Whether the tag matches (as element.matches()); false for comments. */
FHP_API int fhp_css_matches(const fhp_css *q, const fhp_doc *doc, fhp_node n);
/* Compile-and-run in one call: 0, or -1 for an invalid selector (out is then empty). */
FHP_API int fhp_select(const fhp_doc *doc, fhp_node scope, const char *selector, fhp_arena *a, fhp_nodes *out);
/* The first match, or FHP_NONE (also for an invalid selector). */
FHP_API fhp_node fhp_select_first(const fhp_doc *doc, fhp_node scope, const char *selector);

/* ----- XPath 1.0 -----
   All axes except namespace, predicates, '|', the operators and the XPath 1.0 functions, plus ends-with(),
   lower-case() and upper-case(). HTML rules apply: names are case-insensitive, the string-value of an element is
   its visible text, attribute values and text are decoded. On a tag, relative paths start at it. */

FHP_API fhp_xpath *fhp_xpath_compile(const char *expression, char *err, size_t err_size);
FHP_API void fhp_xpath_free(fhp_xpath *q);
/* Whether the expression gives a node-set (and so fhp_xpath_nodes can be used). */
FHP_API int fhp_xpath_is_node_set(const fhp_xpath *q);
/* The selected tags (elements and comments) in document order: 0, or -1 when the expression is no node-set. */
FHP_API int fhp_xpath_nodes(const fhp_xpath *q, const fhp_doc *doc, fhp_node context, fhp_arena *a, fhp_nodes *out);
/* The string-values of the selected nodes, or the one value of an expression that gives a number, string or
   boolean. */
FHP_API fhp_strs fhp_xpath_values(const fhp_xpath *q, const fhp_doc *doc, fhp_node context, fhp_arena *a);
/* The first value: 1, or 0 when the expression selects no node (out is then ""). */
FHP_API int fhp_xpath_value(const fhp_xpath *q, const fhp_doc *doc, fhp_node context, fhp_arena *a, fhp_str *out);
/* Compile-and-run in one call: 0, or -1 for an invalid expression or one that gives no node-set. */
FHP_API int fhp_xpath_select(const fhp_doc *doc, fhp_node context, const char *expression, fhp_arena *a,
                             fhp_nodes *out);
/* The first value, or "" (also for an invalid expression). */
FHP_API fhp_str fhp_xpath_string(const fhp_doc *doc, fhp_node context, const char *expression, fhp_arena *a);

/* ----- text helpers ----- */

/* Decodes the character references of a text; CR LF and a lone CR become LF. a may not be NULL. */
FHP_API fhp_str fhp_decode_html(const char *s, size_t len, fhp_arena *a);
/* The visible text of an HTML fragment, as fhp_text gives it for a tag's content. */
FHP_API fhp_str fhp_html_to_text(const char *html, size_t len, fhp_arena *a);
/* The text of an HTML fragment with the line structure kept, as fhp_text_line_breaks. */
FHP_API fhp_str fhp_html_to_text_line_breaks(const char *html, size_t len, fhp_arena *a);

/* ----- Markdown -----
   A document or a tag as Markdown: headings, lists, links, images, tables, code blocks, quotes and emphasis
   (CommonMark with the GitHub tables, strikethrough and task lists), the same text as z3l.FastHtmlParser's Markdown().
   - Only what a browser shows is text: head, script, style, noscript, template, comments, svg and form controls are
     left out.
   - Whitespace is collapsed as a browser collapses it; lines end with LF, and the result has no line break at its
     start or end.
   - Text is escaped only where Markdown would read it as its own: snake_case, 2 * 3 and [1] stay as they are, *text*
     or a line that starts with # or 1. get a backslash.
   - Links and images are absolute when the document has a page URL, as fhp_href gives them; a link without an
     address, with "#" or with a script is written as its text. Lazy images (data-src, data-lazy-src, data-original)
     give their real address.
   - A table of data is written as a table (colspan and rowspan as empty cells, an empty heading row when it has none);
     a table used for the layout of a page as the blocks in its cells.
   The conversion reads the tags as the parser recorded them; its time grows linearly with the page on any markup. */

/* What Markdown keeps of a page besides its text (bits; 0: links and images). */
enum {
    FHP_MARKDOWN_NO_LINKS = 1, /* a link is written as its text (.NET MarkdownOptions.Links = false) */
    FHP_MARKDOWN_NO_IMAGES = 2 /* images are left out (MarkdownOptions.Images = false) */
};

/* The tag as Markdown: the tag itself with its content, so a heading gives "## Title", a link "[text](address)", a
   table a table; FHP_NONE: the whole document. "" when nothing in it is shown. */
FHP_API fhp_str fhp_markdown(const fhp_doc *doc, fhp_node n, unsigned options, fhp_arena *a);
/* An HTML fragment or page as Markdown (no page URL: links stay as written). a may not be NULL. */
FHP_API fhp_str fhp_html_to_markdown(const char *html, size_t len, unsigned options, fhp_arena *a);

/* ----- Sanitize -----
   Untrusted HTML made safe to put in a page (comments, posts, e-mails, scraped content): only the allowed tags,
   attributes, URL schemes and CSS properties are kept, the same result as z3l.FastHtmlParser's Sanitize().
   - The result is written anew, never copied: kept tags by their lower-case names with their kept attributes in
     double quotes, text and attribute values decoded and escaped, every opened element closed. Comments, end tags
     without a start and broken markup give nothing.
   - Scripts, event handlers (on*), srcdoc, javascript: and other URLs with a scheme that is not allowed, CSS with
     url() or expression(), and the tags script, style, template, noscript, noembed, noframes, xmp, plaintext,
     listing, base, meta, link, frame, frameset, svg and math are never written, whatever the options say: in a
     browser their content is not read as HTML, so escaping it does not make it safe.
   - A tag that is not allowed is left out and its text stays; script, style, forms controls, frames, media and the
     like are left out with their content (FHP_SANITIZE_REMOVED_WITH_CONTENT).
   - With a page URL (fhp_parse_url) relative links and images are made absolute.
   One pass over the tags as the parser recorded them; the time grows linearly with the size of the HTML. */

/* The sets of the options (.NET SanitizeOptions); names in them are compared ignoring case. */
enum {
    FHP_SANITIZE_TAGS = 0,               /* AllowedTags: tags that are kept (default: text, lists, tables, links,
                                            images, page sections; no forms, frames or media) */
    FHP_SANITIZE_ATTRIBUTES = 1,         /* AllowedAttributes: kept on every allowed tag (href, src, alt, title,
                                            class, id, style, table and list attributes, old presentation ones) */
    FHP_SANITIZE_URL_ATTRIBUTES = 2,     /* UrlAttributes: attributes that hold a URL, checked for its scheme;
                                            srcset URL by URL */
    FHP_SANITIZE_SCHEMES = 3,            /* AllowedSchemes: http, https, mailto, tel; a relative URL is kept */
    FHP_SANITIZE_CSS_PROPERTIES = 4,     /* AllowedCssProperties: properties kept in a style attribute */
    FHP_SANITIZE_REMOVED_WITH_CONTENT = 5 /* RemovedWithContent: tags left out with their content (script, style,
                                            form controls, frames, objects, media, title, svg, math) */
};
#define FHP_SANITIZE_SET_COUNT 6

struct fhp_sanitize_list;

/* What fhp_sanitize keeps. Start with fhp_sanitize_options_init (the defaults), change the switches and the sets
   (fhp_sanitize_add, fhp_sanitize_remove), and release with fhp_sanitize_options_free. NULL options: the defaults. */
typedef struct fhp_sanitize_options {
    int allow_data_attributes; /* keeps data-* attributes; default 0 */
    int allow_data_images;     /* keeps data:image/... URLs (png, gif, jpeg, webp, avif, bmp, ico; not svg) in src of
                                  img; default 0 */
    int absolute_urls;         /* relative URLs are made absolute when the document has a page URL; default 1 */
    const char *link_rel;      /* when set, every kept link (a with href) gets this rel, in place of its own:
                                  "nofollow noopener" for links in comments; default NULL (the link's own rel) */
    struct fhp_sanitize_list *sets[FHP_SANITIZE_SET_COUNT]; /* NULL: the default set; made by the first change */
} fhp_sanitize_options;

/* The defaults; allocates nothing. */
FHP_API void fhp_sanitize_options_init(fhp_sanitize_options *o);
/* Releases the changed sets (the options are the defaults again; the switches are kept). */
FHP_API void fhp_sanitize_options_free(fhp_sanitize_options *o);
/* Adds a name to a set: 1 added, 0 already there, -1 out of memory or a bad argument. */
FHP_API int fhp_sanitize_add(fhp_sanitize_options *o, int set, const char *name);
/* Removes a name from a set: 1 removed, 0 not there, -1 out of memory or a bad argument. */
FHP_API int fhp_sanitize_remove(fhp_sanitize_options *o, int set, const char *name);
/* Empties a set: 0, or -1 out of memory or a bad argument. */
FHP_API int fhp_sanitize_clear(fhp_sanitize_options *o, int set);
/* Whether a set has the name (o may be NULL: the defaults). */
FHP_API int fhp_sanitize_contains(const fhp_sanitize_options *o, int set, const char *name);
/* The names in a set (o may be NULL: the defaults), and the default names of a set. */
FHP_API size_t fhp_sanitize_count(const fhp_sanitize_options *o, int set);
FHP_API const char *fhp_sanitize_item(const fhp_sanitize_options *o, int set, size_t i);
FHP_API const char *const *fhp_sanitize_defaults(int set, size_t *count);

/* The tag with its content, sanitized; FHP_NONE: the whole document. The tag itself is kept only when it is allowed
   (a body gives its content). */
FHP_API fhp_str fhp_sanitize(const fhp_doc *doc, fhp_node n, const fhp_sanitize_options *options, fhp_arena *a);
/* An HTML fragment or page, sanitized (no page URL: links stay as written). a may not be NULL. */
FHP_API fhp_str fhp_sanitize_html(const char *html, size_t len, const fhp_sanitize_options *options, fhp_arena *a);

/* ----- JSON -----
   A JSON reader with the rules of System.Text.Json as JsonLd() uses it: comments are skipped, trailing commas are
   allowed, values may follow one another ({...}{...}), nesting goes up to 64; no NaN, Infinity, single quotes or
   other extensions. The values keep what the text says: numbers as written ("1.50", "1e3"), the members of an object
   in their order, a name given twice twice. */

enum { FHP_JSON_NULL, FHP_JSON_FALSE, FHP_JSON_TRUE, FHP_JSON_NUMBER, FHP_JSON_STRING, FHP_JSON_ARRAY, FHP_JSON_OBJECT };

typedef struct fhp_json {
    int kind;                     /* FHP_JSON_* */
    fhp_str str;                  /* a string, its escapes decoded (UTF-8; "\u0000" gives a 0 byte, a lone surrogate
                                     U+FFFD); a number as written */
    const struct fhp_json *items; /* an array: its values; an object: the values of its members */
    const fhp_str *names;         /* an object: the names of its members (escapes decoded) */
    size_t len;                   /* the number of values / members */
} fhp_json;

typedef struct fhp_jsons {
    const fhp_json *items;
    size_t len;
} fhp_jsons;

/* Reads the JSON values of a text (copied into a, which may not be NULL). 0, or -1 when the text is not JSON: out
   holds then the values read before the mistake, and err (when not NULL) what is wrong and where. */
FHP_API int fhp_json_parse(const char *text, size_t len, fhp_arena *a, fhp_jsons *out, fhp_str *err);
/* The value of the member of an object; of a name given twice the last one (as JsonElement.GetProperty). NULL when
   there is none or when the value is no object. */
FHP_API const fhp_json *fhp_json_get(const fhp_json *object, const char *name);
/* The value as compact JSON (numbers as written). a may not be NULL. */
FHP_API fhp_str fhp_json_write(const fhp_json *value, fhp_arena *a);

/* A .NET decimal: (-1)^negative * (hi:mid:lo) / 10^scale, scale 0..28; the scale says how many decimals were
   written ("1.50" has 2). */
typedef struct fhp_decimal {
    uint32_t lo, mid, hi;
    uint8_t scale;
    uint8_t negative;
} fhp_decimal;
#define FHP_DECIMAL_SIZE 32 /* the longest text of a decimal and its terminating 0 */

/* A JSON number as a decimal (JsonElement.TryGetDecimal: 29 significant digits, rounded half to even): 1, or 0 when it
   is no number or too large. */
FHP_API int fhp_json_decimal(const fhp_json *number, fhp_decimal *out);
/* The text of a decimal as decimal.ToString(CultureInfo.InvariantCulture) writes it ("1990.50", "-5", "0.001");
   buf holds FHP_DECIMAL_SIZE bytes. The length. */
FHP_API size_t fhp_decimal_format(const fhp_decimal *d, char *buf);
/* The nearest double. */
FHP_API double fhp_decimal_to_double(const fhp_decimal *d);

/* ----- structured data (JSON-LD) -----
   The schema.org items a page describes for search engines in <script type="application/ld+json"> blocks: products,
   offers, breadcrumbs, articles, organizations, the same as z3l.FastHtmlParser's JsonLd().
   - The items are those at the top of the blocks: an array and "@graph" are opened, so
     {"@graph":[{"@type":"WebPage"},{"@type":"Product"}]} gives two items; an object with only "@context" is none.
     The items inside them (the offers of a product) are read with fhp_item_items or found anywhere with
     fhp_structured_find_all.
   - The getters take the different ways sites write one thing: 1990, "1990" and "1 990,50" give the same decimal,
     a value or an array of them, an item or a {"@id"} reference to it; "&amp;" in strings is decoded.
   - A block that is not JSON is read again with the usual mistakes put right (raw line breaks and \' in strings,
     trailing commas and semicolons, comments, CDATA, several objects in one block, a block escaped as HTML); what still
     fails is in errors, with the items read before the mistake kept.
   Everything is allocated in the arena given to fhp_jsonld (NULL: the document's) and does not need the document;
   the getters take an arena for what they make (NULL: that same arena). */

enum { FHP_SOURCE_JSONLD = 0, FHP_SOURCE_MICRODATA = 1, FHP_SOURCE_OPENGRAPH = 2 }; /* only JSON-LD is read yet */

typedef struct fhp_structured_data fhp_structured_data;

/* One item: a product, an offer, a breadcrumb list... in the form of JSON-LD. */
typedef struct fhp_item {
    const fhp_json *value;             /* the item: an object with "@type", maybe "@id", and its properties */
    fhp_strs types;                    /* "@type" without the schema.org prefix: "https://schema.org/Product" gives
                                          "Product"; empty when it has none */
    fhp_str id;                        /* "@id" as written (trimmed); "" when there is none */
    size_t position;                   /* the byte offset of the <script of its block (of an item inside another one:
                                          that of the outer one) */
    int source;                        /* FHP_SOURCE_* */
    const fhp_structured_data *data;   /* where references and relative addresses are looked up */
} fhp_item;

typedef struct fhp_items {
    const fhp_item *items;
    size_t len;
} fhp_items;

/* A block that could not be read. */
typedef struct fhp_structured_error {
    size_t position; /* the byte offset of its <script */
    int source;      /* FHP_SOURCE_* */
    fhp_str message; /* what the JSON reader said */
} fhp_structured_error;

struct fhp_structured_data {
    fhp_items items; /* the items at the top of the blocks, in the order of the page */
    const fhp_structured_error *errors;
    size_t error_count;
    /* internal */
    fhp_arena *arena;
    const void *base;         /* the page URL, parsed */
    const void *ids;          /* the items with an "@id", sorted */
    size_t id_count;
};

/* The JSON-LD of a document (NULL: no items). NULL only when out of memory. */
FHP_API const fhp_structured_data *fhp_jsonld(const fhp_doc *doc, fhp_arena *a);
/* Every item of the type at the top or inside another one, in the order of the page. The type is compared without
   the schema.org prefix and the case: "product" finds "https://schema.org/Product", not "ProductGroup". */
FHP_API fhp_items fhp_structured_find_all(const fhp_structured_data *data, const char *type, fhp_arena *a);
/* The first of them, or NULL. */
FHP_API const fhp_item *fhp_structured_find(const fhp_structured_data *data, const char *type, fhp_arena *a);
/* The item with the "@id" (as written) at the top or inside another one; a reference ({"@id":...} alone) is none.
   NULL when there is none. */
FHP_API const fhp_item *fhp_structured_find_by_id(const fhp_structured_data *data, const char *id, fhp_arena *a);

/* Whether the item is of the type (compared as in fhp_structured_find_all; a NewsArticle is no Article). */
FHP_API int fhp_item_is(const fhp_item *item, const char *type);
/* Whether the item has the property, whatever its value. */
FHP_API int fhp_item_has(const fhp_item *item, const char *property);
/* The property as text: a string trimmed with its HTML entities decoded, a number as written, true or false, the
   first one of an array, the "@value" of a value object. "" when it is missing, empty or an item. */
FHP_API fhp_str fhp_item_string(const fhp_item *item, const char *property, fhp_arena *a);
/* Every value of the property as text: one for a single value, those of an array. */
FHP_API fhp_strs fhp_item_strings(const fhp_item *item, const char *property, fhp_arena *a);
/* The property as a number: a JSON number, or a string such as "1990", "1 990,50" or "1,990.50" (spaces and the
   thousands separator are dropped; the separator that comes last is the decimal one, "1,990" is a thousand). The first
   one of an array. 1, or 0 when it is missing or no number. */
FHP_API int fhp_item_decimal(const fhp_item *item, const char *property, fhp_decimal *out);
/* The property as an address, absolute against the page URL when the document has one: a string, or the "url",
   "contentUrl" or "@id" of an item (of the item a reference points to). The first one of an array; "" when missing. */
FHP_API fhp_str fhp_item_url(const fhp_item *item, const char *property, fhp_arena *a);
/* Every address of the property, such as all the images of a product. */
FHP_API fhp_strs fhp_item_urls(const fhp_item *item, const char *property, fhp_arena *a);
/* The items of the property: one for an object, those of an array; a reference ({"@id":"#offer"}) gives the item with
   that id when the page has one. Strings and numbers are no items. */
FHP_API fhp_items fhp_item_items(const fhp_item *item, const char *property, fhp_arena *a);
/* The first of them, or NULL. */
FHP_API const fhp_item *fhp_item_item(const fhp_item *item, const char *property, fhp_arena *a);

#ifdef __cplusplus
}
#endif

#endif /* FASTHTMLPARSER_H */
