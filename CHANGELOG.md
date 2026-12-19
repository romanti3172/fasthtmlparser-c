# Changelog

Releases before this file are described in the GitHub releases and tags of the repository.

## 1.10.0 (2026-12-19)

The port catches up with z3l.FastHtmlParser and takes its version number: from 1.10.0 the .NET library and every
port are released together, with the same features and the same results on the same conformance data.

### Added

- `fhp_attributes`: every attribute of a tag in source order, as a browser reads them: names in lower case, values
  decoded, of duplicate names only the first. Each `fhp_attribute` has `name`, `value`, `body` (as written) and
  `has_value`. `fhp_attrs_begin` / `fhp_attrs_next` (raw names and values) stay as they were.
- Forms: `fhp_form` (the form of a tag), `fhp_forms`, `fhp_form_action`, `fhp_form_method`, `fhp_form_enctype`,
  `fhp_form_controls` and `fhp_form_fields(doc, form, submitter, arena)`: the name / value pairs a browser submits,
  by the HTML form-submission rules (disabled controls and fieldsets, checkboxes and radio buttons, selects,
  textareas, `form="id"`, the submitter, image buttons, CR LF line breaks). `fhp_fields_encode` writes them as an
  urlencoded body, as a browser does, in their order.
- Conformance with the .NET version for these features (`test_features_as_dotnet` in `tests/forms.c`) on 613 pages,
  and the cases of the .NET `FormTests` (`test_forms`). The conformance tool is now in `tools/conformance` (a copy of
  the canonical one in z3l.FastHtmlParser), and `testdata/features` holds the .NET data of all features (Markdown,
  Sanitize, JSON-LD and Article too, for the next stages).
- Markdown: `fhp_markdown(doc, n, options, arena)` (a tag with its content, or `FHP_NONE` for the document) and
  `fhp_html_to_markdown`, a port of the .NET `Markdown()` / `HtmlText.ToMarkdown`: headings, emphasis, links and
  images (absolute against the page URL, lazy images), lists and task lists, definition lists, quotes, code spans and
  fenced code blocks with their language, GitHub tables (colspan / rowspan, layout tables as blocks), escaping only
  where Markdown would read the text as its own. Options `FHP_MARKDOWN_NO_LINKS`, `FHP_MARKDOWN_NO_IMAGES`. One pass
  over the tags, linear time on hostile markup. The output is byte-identical to the .NET one on the 613 conformance
  pages (page, options, no page URL, 647 blocks); the cases of the .NET `MarkdownTests` and `MarkdownHardeningTests`
  and the saved Markdown of the fixture pages are in `tests/markdown.c`.
- Sanitize: `fhp_sanitize(doc, n, options, arena)` (a tag with its content, or `FHP_NONE` for the document) and
  `fhp_sanitize_html`, a port of the .NET `Sanitize()` / `HtmlText.Sanitize`: an allowlist HTML sanitizer that writes
  the result anew (lower-case tags, quoted and escaped attributes, every element closed, the end tags a browser
  implies), keeps only allowed tags, attributes, URL schemes and plain CSS, never writes event handlers, `srcdoc`,
  `script`, `style`, `template`, `svg`, `math` and the other raw-text or foreign tags, and makes relative links
  absolute against the page URL. Options in `fhp_sanitize_options`: the switches `allow_data_attributes`,
  `allow_data_images`, `absolute_urls`, `link_rel` and six sets changed with `fhp_sanitize_add` / `fhp_sanitize_remove`
  / `fhp_sanitize_clear`. One pass, linear time on hostile markup. The output is byte-identical to the .NET one on the
  613 conformance pages (three option sets, no page URL, 647 blocks); the cases of the .NET `SanitizerTests` and
  `ArticleAndSanitizerHardeningTests`, random markup (safe and stable on a second pass) are in `tests/sanitize.c`.

- JSON-LD: `fhp_jsonld(doc, arena)`, a port of the .NET `JsonLd()`: the schema.org items of the
  `<script type="application/ld+json">` blocks (arrays and `"@graph"` opened) as `fhp_item` (value in the form of
  JSON-LD, types without the schema.org prefix, id, position), `fhp_structured_find` / `_find_all` / `_find_by_id`,
  and the getters `fhp_item_string(s)`, `fhp_item_decimal`, `fhp_item_url(s)`, `fhp_item_item(s)` (references
  followed), `fhp_item_is`, `fhp_item_has`. Broken blocks are read again with the usual mistakes put right (line breaks
  and bad escapes in strings, wrappers, several objects, a block escaped as HTML); what still fails is in `errors`.
  The data lives in the arena and does not need the document. Identical to the .NET data on the 613 conformance
  pages (every getter of every property, errors, find / find-by-id); the cases of the .NET `JsonLdTests` are in
  `tests/jsonld.c`.
- A JSON reader, `fhp_json_parse` / `fhp_json_get` / `fhp_json_write` (`fhp_json` values that keep number text,
  member order and repeated names), with the rules of `System.Text.Json` as `JsonLd()` uses it, and .NET decimals:
  `fhp_decimal`, `fhp_json_decimal`, `fhp_decimal_format`, `fhp_decimal_to_double`.

### Changed

- A link `#` resolves to the page URL with an empty fragment (`page.html?q#`), as `System.Uri` gives it; it kept the
  fragment of the page (`page.html?q#top`), as net/url does.
- Markdown: a link with a second `#` in its fragment is resolved as `fhp_href` resolves it; the fast path for plain
  links left it as written.
- Links resolve as `System.Uri` does in more cases (found by comparing the JSON-LD addresses with .NET on random
  text): backslashes in a path are slashes, a `%` that starts no escape is `%25`, `%2E` is a dot in dot segments,
  `https:x` with the scheme of the page is relative, `x:` and `:x` are paths, `//` and `///x` (no host) and hosts with
  characters such as `+`, `!`, `=` or an empty label stay as written, a numeric host is an IPv4 address
  (`//127.1/x`), an IPv6 host keeps its brackets, a second `#` or a `\` in the fragment and raw control characters
  stay as written, and U+FFFD and the noncharacters are written escaped (`%EF%BF%BD`).

- Links (`fhp_href`, `fhp_src`, form actions, Markdown) resolve as `System.Uri` does where the net/url rules of the
  port differed: a relative link with control characters (`jav\tascript:x`) or with a `:` after what is no scheme
  (`java script:x`) is resolved against the page instead of being returned as written, and a path with spaces or
  non-ASCII text keeps the rest as written (`/a b/c(d)` gave `/a b/c%28d%29`, `a%2Fb c` gave `a/b c`).
