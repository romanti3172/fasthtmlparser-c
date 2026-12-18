/* What the test files share (defined in main.c). */
#ifndef FHP_TEST_UTIL_H
#define FHP_TEST_UTIL_H

#include <stddef.h>

#ifndef FHP_TESTDATA
#define FHP_TESTDATA "testdata"
#endif

/* The page URL the .NET dump uses. */
extern const char *PAGE_URL;
extern int failures;
void fail(const char *fmt, ...);
/* The bytes of a file (zero-terminated), or NULL. */
char *read_file(const char *path, size_t *len);
/* The sorted stems of the files with the extension in dir. */
char **list_dir(const char *dir, const char *ext, size_t *count);

/* tests/forms.c */
void test_forms(void);
void test_features_as_dotnet(void);

/* tests/markdown.c */
void test_markdown(void);
void test_markdown_as_dotnet(void);

/* tests/jsonld.c */
void test_jsonld(void);
void test_jsonld_as_dotnet(void);

/* tests/sanitize.c */
void test_sanitize(void);
void test_sanitize_as_dotnet(void);

#endif
