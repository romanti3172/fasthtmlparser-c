# Changelog

Releases before this file are described in the GitHub releases and tags of the repository.

## Unreleased

Bringing the port up to z3l.FastHtmlParser 1.9 (to be released as 1.10.0 with the .NET version and the other ports).

### Added

- `fhp_attributes`: every attribute of a tag in source order, as a browser reads them: names in lower case, values
  decoded, of duplicate names only the first. Each `fhp_attribute` has `name`, `value`, `body` (as written) and
  `has_value`. `fhp_attrs_begin` / `fhp_attrs_next` (raw names and values) stay as they were.
- Forms: `fhp_form` (the form of a tag), `fhp_forms`, `fhp_form_action`, `fhp_form_method`, `fhp_form_enctype`,
  `fhp_form_controls` and `fhp_form_fields(doc, form, submitter, arena)`: the name / value pairs a browser submits,
  by the HTML form-submission rules (disabled controls and fieldsets, checkboxes and radio buttons, selects,
  textareas, `form="id"`, the submitter, image buttons, CR LF line breaks). `fhp_fields_encode` writes them as an
  urlencoded body, in their order.
- Conformance with the .NET version for these features (`test_features_as_dotnet` in `tests/forms.c`) on 613 pages,
  and the cases of the .NET `FormTests` (`test_forms`). The conformance tool is now in `tools/conformance` (a copy of
  the canonical one in z3l.FastHtmlParser), and `testdata/features` holds the .NET data of all features (Markdown,
  Sanitize, JSON-LD and Article too, for the next stages).
