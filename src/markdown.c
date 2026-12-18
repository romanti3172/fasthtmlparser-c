/* HTML -> Markdown (CommonMark with the GitHub tables, strikethrough and task lists) in one pass over the tag list:
 * a port of MarkdownConverter of z3l.FastHtmlParser, with the same output byte for byte.
 *
 * The tags are read as the parser recorded them, in document order; the text is what the source has between them.
 * Elements that end with something (a block, a list item, "**") are kept on a stack of frames, by their position in
 * the source; all others (span, font, custom tags) need nothing: their end tags are skipped as markup in the text.
 * What is written before a piece of content (a line break, a blank line, the indent of a list, its marker, "**") is
 * only noted and written when the content comes, so empty elements give nothing and no line ends with a space.
 * The time and the size of the result grow linearly with the page on any markup.
 *
 * .NET reads the text as UTF-16 chars; here it is UTF-8. Where a rule looks at one char, a code point above U+FFFF
 * is what .NET sees of it: a surrogate (no letter, no space, punctuation for the rules of emphasis). */
#include <limits.h>
#include <setjmp.h>
#include <stdlib.h>

#include "internal.h"

/* What a tag is in Markdown. */
enum {
    MD_INLINE, /* span, font, label, custom tags, ...: only its content counts */
    MD_SKIP,   /* script, style, head, svg, select, ...: nothing of it is text of the page */
    MD_BLOCK,  /* div, p, section, ...: a paragraph of its own */
    MD_HEADING,
    /* inline pairs, in this order */
    MD_STRONG,
    MD_EM,
    MD_DEL,
    MD_SUB,
    MD_SUP,
    MD_QUOTE,
    MD_LINK,
    MD_IMAGE,
    MD_CODE, /* code, kbd, samp, tt */
    MD_PRE,  /* pre, listing, xmp, plaintext */
    MD_BR,
    MD_HR,
    MD_LIST, /* ul, menu, dir */
    MD_ORDERED_LIST,
    MD_LIST_ITEM,
    MD_BLOCKQUOTE,
    MD_TERM,       /* dt */
    MD_DEFINITION, /* dd */
    MD_TABLE,
    MD_TABLE_ROW,
    MD_TABLE_CELL, /* td, th */
    MD_TABLE_PART, /* thead, tbody, tfoot */
    MD_CAPTION,
    MD_INPUT
};

static int kind_of(int key) {
    switch (key + 1) {
    /* not shown by a browser */
    case FHP_TAG_HEAD: case FHP_TAG_TITLE: case FHP_TAG_SCRIPT: case FHP_TAG_STYLE: case FHP_TAG_NOSCRIPT:
    case FHP_TAG_TEMPLATE: case FHP_TAG_NOFRAMES: case FHP_TAG_NOEMBED: case FHP_TAG_COMMENT: case FHP_TAG_DOCTYPE:
    case FHP_TAG_XML_DECLARATION: case FHP_TAG_META: case FHP_TAG_LINK: case FHP_TAG_BASE: case FHP_TAG_BASEFONT:
    case FHP_TAG_BGSOUND: case FHP_TAG_PARAM: case FHP_TAG_SOURCE: case FHP_TAG_TRACK: case FHP_TAG_COL:
    case FHP_TAG_COLGROUP: case FHP_TAG_DATALIST: case FHP_TAG_WBR: case FHP_TAG_AREA: case FHP_TAG_MAP:
    case FHP_TAG_FRAME: case FHP_TAG_FRAMESET: case FHP_TAG_NEXTID: case FHP_TAG_SPACER:
    /* shown, but not as text: pictures, players, form controls */
    case FHP_TAG_SVG: case FHP_TAG_CANVAS: case FHP_TAG_IFRAME: case FHP_TAG_EMBED: case FHP_TAG_OBJECT:
    case FHP_TAG_APPLET: case FHP_TAG_AUDIO: case FHP_TAG_VIDEO: case FHP_TAG_SELECT: case FHP_TAG_OPTION:
    case FHP_TAG_OPTGROUP: case FHP_TAG_TEXTAREA: case FHP_TAG_KEYGEN: case FHP_TAG_ISINDEX: case FHP_TAG_PROGRESS:
    case FHP_TAG_METER:
        return MD_SKIP;
    case FHP_TAG_HTML: case FHP_TAG_BODY: case FHP_TAG_P: case FHP_TAG_DIV: case FHP_TAG_SECTION:
    case FHP_TAG_ARTICLE: case FHP_TAG_ASIDE: case FHP_TAG_NAV: case FHP_TAG_HEADER: case FHP_TAG_FOOTER:
    case FHP_TAG_MAIN: case FHP_TAG_ADDRESS: case FHP_TAG_FIGURE: case FHP_TAG_FIGCAPTION: case FHP_TAG_FORM:
    case FHP_TAG_FIELDSET: case FHP_TAG_LEGEND: case FHP_TAG_DETAILS: case FHP_TAG_SUMMARY: case FHP_TAG_DIALOG:
    case FHP_TAG_DL: case FHP_TAG_HGROUP: case FHP_TAG_SEARCH: case FHP_TAG_CENTER: case FHP_TAG_MARQUEE:
    case FHP_TAG_MULTICOL:
        return MD_BLOCK;
    case FHP_TAG_H1: case FHP_TAG_H2: case FHP_TAG_H3: case FHP_TAG_H4: case FHP_TAG_H5: case FHP_TAG_H6:
        return MD_HEADING;
    case FHP_TAG_STRONG: case FHP_TAG_B:
        return MD_STRONG;
    case FHP_TAG_EM: case FHP_TAG_I: case FHP_TAG_CITE: case FHP_TAG_DFN: case FHP_TAG_VAR:
        return MD_EM;
    case FHP_TAG_DEL: case FHP_TAG_S: case FHP_TAG_STRIKE:
        return MD_DEL;
    case FHP_TAG_SUB: return MD_SUB;
    case FHP_TAG_SUP: return MD_SUP;
    case FHP_TAG_Q: return MD_QUOTE;
    case FHP_TAG_A: return MD_LINK;
    case FHP_TAG_IMG: return MD_IMAGE;
    case FHP_TAG_CODE: case FHP_TAG_KBD: case FHP_TAG_SAMP: case FHP_TAG_TT:
        return MD_CODE;
    case FHP_TAG_PRE: case FHP_TAG_LISTING: case FHP_TAG_XMP: case FHP_TAG_PLAINTEXT:
        return MD_PRE;
    case FHP_TAG_BR: return MD_BR;
    case FHP_TAG_HR: return MD_HR;
    case FHP_TAG_UL: case FHP_TAG_MENU: case FHP_TAG_DIR:
        return MD_LIST;
    case FHP_TAG_OL: return MD_ORDERED_LIST;
    case FHP_TAG_LI: return MD_LIST_ITEM;
    case FHP_TAG_BLOCKQUOTE: return MD_BLOCKQUOTE;
    case FHP_TAG_DT: return MD_TERM;
    case FHP_TAG_DD: return MD_DEFINITION;
    case FHP_TAG_TABLE: return MD_TABLE;
    case FHP_TAG_TR: return MD_TABLE_ROW;
    case FHP_TAG_TD: case FHP_TAG_TH:
        return MD_TABLE_CELL;
    case FHP_TAG_THEAD: case FHP_TAG_TBODY: case FHP_TAG_TFOOT:
        return MD_TABLE_PART;
    case FHP_TAG_CAPTION: return MD_CAPTION;
    case FHP_TAG_INPUT: return MD_INPUT;
    default:
        return MD_INLINE;
    }
}

/* What separates the next content from what is written, in rising order. */
enum { BR_NONE = 0, BR_HARD = 1 /* <br> */, BR_LINE = 2 /* the next line */, BR_BLANK = 3 /* the next block */ };

/* Deeper lists and quotes are not indented any more: every line of a page starts with at most this much. */
#define MAX_PREFIX_DEPTH 32
#define MAX_PREFIX_WIDTH 64
#define MARKER_BULLET 1
#define MARKER_DEFINITION 2
#define MARKER_NUMBER 3 /* + the number */
#define MAX_LIST_NUMBER 999999999 /* CommonMark: at most nine digits */

/* What makes "**" before or after it count as emphasis where the text alone would not; nothing of it is shown. */
static const char EMPTY_COMMENT[] = "<!---->";

typedef struct md_frame {
    int end;       /* the last byte of the element */
    int inner_end; /* the last byte of its content */
    int kind;
    int a, b, c; /* what its kind needs: a list its next number (-1: bullets), the list around it, its marker */
} md_frame;

typedef struct md_prefix {
    int width;  /* of a list item: its indent; 0: a quote, "> " */
    int marker; /* the marker that takes the place of the indent on the first line; 0 when it is written */
    int other;  /* "*" and "1)" in place of "-" and "1.": the list comes right after another one of its kind */
} md_prefix;

typedef struct md_wrapper {
    int kind;
    int opened; /* its start is written */
} md_wrapper;

typedef struct md_table {
    int end;     /* the last byte of the table */
    int columns; /* of its widest row */
    int rows;    /* rows written */
    int column;  /* in the open row: where the next cell goes */
    int row_end; /* the last byte of the open row */
    int row_open, header_row, spans;
} md_table;

typedef struct md_scan {
    int rows, columns, cells;
    int column, row_end, row_cells;
    int row_open, row_in_head, row_all_headings;
    int header_row, blocks, spans;
} md_scan;

typedef struct md {
    /* the page */
    const fhp_doc *doc;
    const char *src;
    int links, images;
    fhp_arena *tmp; /* decoded attributes and resolved links, released at the end */
    int page_read;
    const fhp_url *page_uri;
    fhp_str page_site, page_folder; /* what a link that starts with "/" or with a name is put after */
    int has_site, has_folder;
    int range_start, range_end; /* the source converted: for the padding budget */
    int budget_set;
    jmp_buf *oom; /* where to go when out of memory */

    /* the result, and text taken out of markup on its way there */
    char *buf;
    size_t len, cap;
    char *scratch;
    size_t scratch_cap;

    /* the open elements */
    md_frame *frames;
    int frame_count, frame_cap;
    int list_frame;           /* the innermost open list, or -1 */
    ptrdiff_t last_list_end;  /* the length of the result when the last list ended */
    int last_list_depth;      /* the prefixes around that list */
    int last_list_ordered;
    int last_list_other; /* it had the other marker */

    /* what is written before the next content */
    int brk;
    int break_depth;     /* how many of the prefixes the blank line keeps */
    int pending_space;   /* whitespace seen: one space before the next text */
    int line_empty;      /* nothing is written on the line (in the table cell) yet */
    int block_start;     /* the next char is where Markdown looks for "#", "-", "1." and the like */
    int heading_pending; /* the level of a heading whose "## " is not written yet */
    ptrdiff_t heading_start;
    int in_heading;

    /* the prefixes of the lines: lists and quotes */
    md_prefix prefixes[MAX_PREFIX_DEPTH];
    int prefix_count;
    int prefix_width;
    int marker_pending;
    int cell_prefix_base; /* the prefixes from here on are of lists inside the open table cell */

    /* the open inline pairs, outermost first */
    md_wrapper wraps[8];
    int wrap_count, wraps_opened, wraps_to_open;
    int active; /* a bit per kind */
    int last_close;
    ptrdiff_t last_close_position;
    int link_depth;
    ptrdiff_t bracket; /* where the last plain ']' is in the result */
    int close_risk;
    ptrdiff_t close_position;
    char close_marker;
    fhp_str link_url, link_prefix;
    int has_link_prefix;
    int title_start, title_len;

    /* one table at a time */
    md_table table;
    int in_table;
    int gap; /* in a table, outside its cells */
    int cell_depth;
    int *covered; /* per column, the rows below the current one that a cell with a rowspan covers */
    int covered_count, covered_cap;
    long long pad_budget;
} md;

/* ----- memory ----- */

static void *md_grow(md *m, void *p, size_t *cap, size_t need, size_t item) {
    size_t c = *cap ? *cap : 16;
    void *q;
    while (c < need) {
        if (c > ((size_t)-1) / 4 / item) longjmp(*m->oom, 1);
        c *= 2;
    }
    q = realloc(p, c * item);
    if (!q) longjmp(*m->oom, 1);
    *cap = c;
    return q;
}

static void ensure(md *m, size_t extra) {
    if (m->cap - m->len < extra) m->buf = (char *)md_grow(m, m->buf, &m->cap, m->len + extra, 1);
}

static void put(md *m, char c) {
    ensure(m, 1);
    m->buf[m->len++] = c;
}

static void put_n(md *m, const char *s, size_t n) {
    ensure(m, n);
    memcpy(m->buf + m->len, s, n);
    m->len += n;
}

#define PUTS(m, lit) put_n((m), (lit), sizeof(lit) - 1)

static void put_repeat(md *m, char c, int count) {
    if (count <= 0) return;
    ensure(m, (size_t)count);
    memset(m->buf + m->len, c, (size_t)count);
    m->len += (size_t)count;
}

static void ensure_scratch(md *m, size_t n) {
    if (m->scratch_cap < n) m->scratch = (char *)md_grow(m, m->scratch, &m->scratch_cap, n, 1);
}

/* ----- chars ----- */

FHP_INLINE int is_space(uint32_t c) { return c <= ' ' || fhp_is_white_space(c); }

/* A punctuation char for the rules of emphasis: Unicode punctuation and symbols, and a surrogate (an emoji). */
FHP_INLINE int is_punctuation(uint32_t c) { return c > 0xFFFF || fhp_is_punctuation_bmp(c); }

/* The code point at s[i], 0 past the end (as .NET's '\0' for "not known"). */
static uint32_t cp_at(const char *s, size_t n, size_t i) {
    size_t size;
    if (i >= n) return 0;
    if ((unsigned char)s[i] < 0x80) return (unsigned char)s[i];
    return fhp_utf8_decode(s + i, n - i, &size);
}

/* The last code point written. */
static uint32_t last_cp(const md *m) {
    size_t k, size;
    uint32_t c;
    if (m->len == 0) return 0;
    if ((unsigned char)m->buf[m->len - 1] < 0x80) return (unsigned char)m->buf[m->len - 1];
    k = m->len - 1;
    while (k > 0 && m->len - k < 4 && ((unsigned char)m->buf[k] & 0xC0) == 0x80) k--;
    c = fhp_utf8_decode(m->buf + k, m->len - k, &size);
    return k + size == m->len ? c : 0xFFFD;
}

/* Whether s starts with the lower-case ASCII word as .NET OrdinalIgnoreCase compares (U+0131 is 'i', U+017F 's');
   *used: the bytes of s it takes. */
static int ci_prefix(fhp_str s, const char *word, size_t *used) {
    size_t i = 0;
    for (; *word; word++) {
        unsigned char c;
        if (i >= s.len) return 0;
        c = (unsigned char)s.ptr[i];
        if (c < 0x80) {
            if (fhp_lower_ascii(c) != (unsigned char)*word) return 0;
            i++;
        } else if (i + 1 < s.len && c == 0xC4 && (unsigned char)s.ptr[i + 1] == 0xB1 && *word == 'i') {
            i += 2;
        } else if (i + 1 < s.len && c == 0xC5 && (unsigned char)s.ptr[i + 1] == 0xBF && *word == 's') {
            i += 2;
        } else {
            return 0;
        }
    }
    if (used) *used = i;
    return 1;
}

static int ci_eq(fhp_str s, const char *word) {
    size_t used;
    return ci_prefix(s, word, &used) && used == s.len;
}

/* ----- forward declarations ----- */

static void text(md *m, int from, int to);
static void write_text(md *m, const char *t, size_t n);
static void write_url(md *m, int has_prefix, fhp_str prefix, fhp_str url);
static void write_title(md *m, fhp_str raw);
static void open_table(md *m, int index, const fhp_nodedata *node, int container);
static void close_table(md *m);
static void open_row(md *m, const fhp_nodedata *node, int container);
static void open_cell(md *m, const fhp_nodedata *node, int container);
static void close_cell(md *m, int colspan, int rowspan);
static int open_caption(md *m, const fhp_nodedata *node, int container);
static void end_row(md *m);

/* ----- breaks ----- */

static void close_wrappers(md *m);

/* Asks for a break before the next content. Nothing is written until that content comes. */
static void brk(md *m, int level) {
    /* not between the cells of a table, and not before the first content of a list item */
    if (m->gap || m->marker_pending > 0) return;

    if (m->in_heading) {
        /* a heading is one line */
        if (m->heading_pending == 0) m->pending_space = 1;
        return;
    }

    /* "**" and "[...](...)" do not reach over blocks: they end here and start again with the next text */
    if (level >= BR_LINE && m->wraps_opened > 0) close_wrappers(m);

    /* <br><br> is a paragraph; where a block starts or ends anyway, a <br> adds nothing */
    if (level == BR_HARD && m->brk != BR_NONE) level = m->brk == BR_HARD ? BR_BLANK : m->brk;

    if (level > m->brk) m->brk = level;
    if (m->prefix_count < m->break_depth) m->break_depth = m->prefix_count;
    m->pending_space = 0;
}

static void write_marker(md *m, md_prefix *prefix) {
    switch (prefix->marker) {
    case MARKER_BULLET:
        if (prefix->other)
            PUTS(m, "* ");
        else
            PUTS(m, "- ");
        break;
    case MARKER_DEFINITION:
        PUTS(m, ": ");
        break;
    default: {
        char digits[16];
        int n = 0, v = prefix->marker - MARKER_NUMBER;
        do {
            digits[n++] = (char)('0' + v % 10);
            v /= 10;
        } while (v);
        ensure(m, (size_t)n + 2);
        while (n) m->buf[m->len++] = digits[--n];
        if (prefix->other)
            PUTS(m, ") ");
        else
            PUTS(m, ". ");
        break;
    }
    }
    prefix->marker = 0;
    m->marker_pending--;
}

static void write_prefix(md *m) {
    int p;
    for (p = 0; p < m->prefix_count; p++) {
        md_prefix *prefix = &m->prefixes[p];
        if (prefix->marker != 0)
            write_marker(m, prefix);
        else if (prefix->width == 0)
            PUTS(m, "> ");
        else
            put_repeat(m, ' ', prefix->width);
    }
}

static void write_markers(md *m, int from) {
    int p;
    for (p = from; p < m->prefix_count; p++)
        if (m->prefixes[p].marker != 0) write_marker(m, &m->prefixes[p]);
}

/* The blank line between two blocks: a quote goes on over it (">"), an indent is not needed. */
static void write_blank_line(md *m) {
    int depth = m->break_depth < m->prefix_count ? m->break_depth : m->prefix_count, p;
    size_t start = m->len;
    for (p = 0; p < depth; p++) {
        if (m->prefixes[p].width == 0)
            PUTS(m, "> ");
        else
            put_repeat(m, ' ', m->prefixes[p].width);
    }
    while (m->len > start && m->buf[m->len - 1] == ' ') m->len--;
}

static void flush_block_start(md *m) {
    int level = m->brk;
    m->brk = BR_NONE;
    m->pending_space = 0;

    if (m->cell_depth > 0) {
        /* a table cell is one line: a break in it is <br>, and of a list only the markers are left */
        if (level != BR_NONE && !m->line_empty) PUTS(m, "<br>");
        write_markers(m, m->cell_prefix_base);
        m->line_empty = 1;
        m->break_depth = INT_MAX;
        return;
    }

    if (m->len > 0) {
        switch (level) {
        case BR_HARD:
            PUTS(m, "  \n");
            break;
        case BR_LINE:
            put(m, '\n');
            break;
        case BR_BLANK:
            put(m, '\n');
            write_blank_line(m);
            put(m, '\n');
            break;
        }
    }

    if (m->len == 0 || level != BR_NONE) {
        write_prefix(m);
        m->line_empty = 1;
        m->block_start = 1;
    } else {
        write_markers(m, 0); /* no new line (a list in a heading) */
    }

    if (m->heading_pending != 0) {
        put_repeat(m, '#', m->heading_pending);
        put(m, ' ');
        m->heading_pending = 0;
        m->heading_start = (ptrdiff_t)m->len;
        m->block_start = 0;
    }

    m->break_depth = INT_MAX;
}

static void open_wrappers(md *m, uint32_t next);

/* Writes what was put off until some content comes: the break, the prefixes, a space, the inline pairs. next is the
   first char of that content. */
static void begin_content_slow(md *m, uint32_t next) {
    if ((m->brk | m->marker_pending | m->heading_pending) != 0) {
        flush_block_start(m);
    } else if (m->pending_space) {
        if (!m->line_empty) put(m, ' ');
        m->pending_space = 0;
    }

    if (m->close_risk != 0) {
        /* "**" after a punctuation char ends the emphasis only before whitespace or punctuation ("right-flanking"):
           in "**Note:**text" it would stay two asterisks. An empty comment after it is such punctuation. */
        if (m->close_position == (ptrdiff_t)m->len && !is_space(next) && !is_punctuation(next))
            PUTS(m, EMPTY_COMMENT);
        m->close_risk = 0;
    }

    if (m->wraps_to_open != 0) open_wrappers(m, next);
}

/* Before any content that is not text; next is its first char. */
static void begin_content(md *m, uint32_t next) {
    if ((m->brk | m->marker_pending | m->heading_pending | m->wraps_to_open | m->close_risk) != 0 || m->pending_space)
        begin_content_slow(m, next);
}

/* The same for what is not inline: a rule, a code block, a table row. */
static void start_line(md *m) {
    if ((m->brk | m->marker_pending | m->heading_pending) != 0) flush_block_start(m);
    m->pending_space = 0;
}

/* A line break inside a block that is written as a whole (a code block, a table). */
static void new_line(md *m, int blank) {
    size_t start;
    put(m, '\n');
    start = m->len;
    write_prefix(m);
    if (blank)
        while (m->len > start && m->buf[m->len - 1] == ' ') m->len--;
}

/* "## C #" would lose its "#": a run of '#' at the end, after a space, closes the heading. */
static void escape_heading_end(md *m) {
    ptrdiff_t last = (ptrdiff_t)m->len - 1, run;
    if (last < m->heading_start || m->buf[last] != '#') return;
    run = last;
    while (run > m->heading_start && m->buf[run - 1] == '#') run--;
    if (run > m->heading_start && m->buf[run - 1] != ' ') return;
    ensure(m, 1);
    memmove(m->buf + run + 1, m->buf + run, m->len - (size_t)run);
    m->buf[run] = '\\';
    m->len++;
}

/* ----- prefixes ----- */

static int can_indent(const md *m, int width) {
    return m->prefix_count < MAX_PREFIX_DEPTH && m->prefix_width + width <= MAX_PREFIX_WIDTH;
}

static void push_prefix(md *m, int width, int marker, int other) {
    md_prefix *p = &m->prefixes[m->prefix_count++];
    p->width = width;
    p->marker = marker;
    p->other = other;
    m->prefix_width += width == 0 ? 2 : width;
    if (marker != 0) m->marker_pending++;
}

/* 0 when the marker was never written: the item had no content. */
static int pop_prefix(md *m) {
    md_prefix *p = &m->prefixes[--m->prefix_count];
    m->prefix_width -= p->width == 0 ? 2 : p->width;
    if (p->marker == 0) return 1;
    m->marker_pending--;
    return 0;
}

/* ----- inline pairs: ** * ~~ <sub> <sup> " and links ----- */

#define BIT(kind) (1 << ((kind) - MD_STRONG))

static int activate(md *m, int kind) {
    int bit = BIT(kind);
    if (m->active & bit) return 0;
    m->active |= bit;
    m->wraps[m->wrap_count].kind = kind;
    m->wraps[m->wrap_count].opened = 0;
    m->wrap_count++;
    m->wraps_to_open++;
    return 1;
}

static void write_close(md *m, int kind);

static void deactivate(md *m, int kind) {
    int opened = m->wraps[--m->wrap_count].opened;
    m->active &= ~BIT(kind);
    if (opened) {
        m->wraps_opened--;
        write_close(m, kind); /* right after the last text: a space seen since then goes after it */
    } else {
        m->wraps_to_open--;
    }
}

static char first_char(int kind) {
    switch (kind) {
    case MD_STRONG:
    case MD_EM:
        return '*';
    case MD_DEL:
        return '~';
    case MD_QUOTE:
        return '"';
    case MD_LINK:
        return '[';
    default:
        return '<';
    }
}

static void write_open(md *m, int kind) {
    switch (kind) {
    case MD_SUB:
        PUTS(m, "<sub>");
        break;
    case MD_SUP:
        PUTS(m, "<sup>");
        break;
    case MD_QUOTE:
        put(m, '"');
        break;
    default: /* a link */
        /* "Look!" right before a link would make an image of it */
        if (m->len > 0 && m->buf[m->len - 1] == '!') {
            m->buf[m->len - 1] = '\\';
            put(m, '!');
        }
        put(m, '[');
        m->link_depth++;
        break;
    }
}

/* Starts "**", "*" or "~~"; after is the char that follows the run of markers it starts. 0 when nothing is written:
   the pair goes on from the same one that has just ended. */
static int open_pair(md *m, int kind, const char *marker, uint32_t after) {
    size_t n = strlen(marker);
    /* <b>a</b><b>b</b>: "**a****b**" is not read as two bold words; the two are written as one, "**ab**" */
    if (m->last_close == kind && m->last_close_position == (ptrdiff_t)m->len - (ptrdiff_t)n) {
        m->len -= n;
        m->last_close = MD_INLINE;
        return 0;
    }

    /* "**" before a punctuation char starts emphasis only after whitespace or punctuation ("left-flanking"):
       in "text**(x)**" it would stay two asterisks. An empty comment before it is such punctuation. */
    if (!m->line_empty && m->len > 0 && is_punctuation(after)) {
        uint32_t before = last_cp(m);
        if (before > 0xFFFF || (!is_space(before) && !fhp_is_punctuation_bmp(before))) PUTS(m, EMPTY_COMMENT);
    }

    put_n(m, marker, n);
    return 1;
}

/* Starts the pairs that are not written yet; next is the first char of the content after them. */
static void open_wrappers(md *m, uint32_t next) {
    int in_run = 0; /* the last thing written is "*" or "**" of this call: the next one goes on the same run */
    int w;
    for (w = 0; w < m->wrap_count; w++) {
        md_wrapper *wrapper = &m->wraps[w];
        int kind, star, after;
        const char *marker;
        if (wrapper->opened) continue;

        wrapper->opened = 1;
        m->wraps_opened++;

        kind = wrapper->kind;
        if (kind != MD_STRONG && kind != MD_EM && kind != MD_DEL) {
            write_open(m, kind);
            in_run = 0;
            continue;
        }

        marker = kind == MD_STRONG ? "**" : kind == MD_EM ? "*" : "~~";
        star = kind != MD_DEL;
        if (star && in_run) {
            put_n(m, marker, strlen(marker));
            continue;
        }

        /* the char after the run of markers that starts here: "**" and "*" in a row are one run */
        after = w + 1;
        if (star)
            while (after < m->wrap_count && (m->wraps[after].kind == MD_STRONG || m->wraps[after].kind == MD_EM))
                after++;

        in_run = open_pair(m, kind, marker,
                           after < m->wrap_count ? (uint32_t)(unsigned char)first_char(m->wraps[after].kind) : next) &&
                 star;
    }
    m->wraps_to_open = 0;
}

static void close_wrappers(md *m) {
    int w;
    for (w = m->wrap_count - 1; w >= 0; w--) {
        md_wrapper *wrapper = &m->wraps[w];
        if (!wrapper->opened) continue;
        wrapper->opened = 0;
        m->wraps_to_open++;
        write_close(m, wrapper->kind);
    }
    m->wraps_opened = 0;
}

static void close_pair(md *m, int kind, const char *marker) {
    /* What decides whether the run of markers this one is part of ends the emphasis is the char before the run. */
    int same_run = m->close_position == (ptrdiff_t)m->len && m->close_marker == marker[0];
    int risk = same_run ? m->close_risk != 0 : m->len > 0 && is_punctuation(last_cp(m));

    m->last_close = kind;
    m->last_close_position = (ptrdiff_t)m->len;
    put_n(m, marker, strlen(marker));

    m->close_position = (ptrdiff_t)m->len;
    m->close_marker = marker[0];
    m->close_risk = risk ? 1 : 0;
}

static void write_close(md *m, int kind) {
    switch (kind) {
    case MD_STRONG:
        close_pair(m, kind, "**");
        break;
    case MD_EM:
        close_pair(m, kind, "*");
        break;
    case MD_DEL:
        close_pair(m, kind, "~~");
        break;
    case MD_SUB:
        PUTS(m, "</sub>");
        break;
    case MD_SUP:
        PUTS(m, "</sup>");
        break;
    case MD_QUOTE:
        put(m, '"');
        break;
    default: /* a link */
        m->link_depth--;
        PUTS(m, "](");
        write_url(m, m->has_link_prefix, m->link_prefix, m->link_url);
        if (m->title_len > 0) write_title(m, fhp_s(m->src + m->title_start, (size_t)m->title_len));
        put(m, ')');
        break;
    }
}

/* How many "(" are open after url; -1 when a ")" has none. */
static int count_parentheses(fhp_str url, int open) {
    size_t i;
    for (i = 0; i < url.len; i++) {
        if (url.ptr[i] == '(')
            open++;
        else if (url.ptr[i] == ')' && --open < 0)
            return -1;
    }
    return open;
}

static void write_url_part(md *m, fhp_str url, int paired) {
    size_t i;
    char *b;
    ensure(m, url.len * 3);
    b = m->buf;
    for (i = 0; i < url.len; i++) {
        unsigned char c = (unsigned char)url.ptr[i];
        const char *esc = NULL;
        switch (c) {
        case ' ': esc = "%20"; break;
        case '<': esc = "%3C"; break;
        case '>': esc = "%3E"; break;
        case '\\': esc = "%5C"; break;
        case '(': if (!paired) esc = "%28"; break;
        case ')': if (!paired) esc = "%29"; break;
        default: break;
        }
        if (esc) {
            memcpy(b + m->len, esc, 3);
            m->len += 3;
        } else if (c > ' ') {
            b[m->len++] = (char)c; /* tabs and line breaks are not part of an address */
        }
    }
}

/* The address of a link, prefix and url in a row: without spaces, and with parentheses only when they pair up. */
static void write_url(md *m, int has_prefix, fhp_str prefix, fhp_str url) {
    int open = 0, paired;
    if (has_prefix) open = count_parentheses(prefix, open);
    if (open >= 0) open = count_parentheses(url, open);
    paired = open == 0;
    if (has_prefix) write_url_part(m, prefix, paired);
    write_url_part(m, url, paired);
}

static fhp_str decoded(md *m, fhp_str raw) { return fhp_needs_decoding(raw) ? fhp_decode(m->tmp, raw, 1) : raw; }

/* The title of a link or of an image: ' "title"' after its address. */
static void write_title(md *m, fhp_str raw) {
    fhp_str title = fhp_trim(decoded(m, raw));
    size_t i;
    if (title.len == 0) return;
    ensure(m, title.len * 2 + 3);
    m->buf[m->len++] = ' ';
    m->buf[m->len++] = '"';
    for (i = 0; i < title.len; i++) {
        unsigned char c = (unsigned char)title.ptr[i];
        if (c == '"' || c == '\\') m->buf[m->len++] = '\\';
        m->buf[m->len++] = c < ' ' ? ' ' : (char)c; /* one line */
    }
    m->buf[m->len++] = '"';
}

/* ----- text ----- */

/* The chars that may need a backslash wherever they stand. '#', '-', '+', '>', '=' and digits only start something
   at the start of a block: see block_start. */
static int is_special(unsigned char c) {
    switch (c) {
    case '\\': case '`': case '*': case '_': case '[': case ']': case '<': case '&': case '|': case '~':
        return 1;
    default:
        return 0;
    }
}

/* An ASCII char that is written as it is when it does not start a block: no space, no special char. */
static int is_plain(char ch) {
    unsigned char c = (unsigned char)ch;
    return c > ' ' && c < 0x80 && !is_special(c);
}

/* Whether the text from i on has only what a rule ("---"), a heading underline ("===") or the second line of a table
   ("--- | ---") is made of. */
static int is_rule_line(const char *t, size_t n, size_t i) {
    for (; i < n; i++) {
        switch (t[i]) {
        case '-': case '=': case '_': case '*': case '|': case ':': case ' ': case '\t':
            break;
        default:
            return 0;
        }
    }
    return 1;
}

/* Whether the '[' at i starts "[ ]" or "[x]". */
static int is_task_box(const char *t, size_t n, size_t i) {
    size_t end = i + 1;
    if (end < n && (t[end] == 'x' || t[end] == 'X')) {
        end++;
    } else {
        for (;;) { /* written as one space */
            size_t size = 1;
            uint32_t c;
            if (end >= n) break;
            if ((unsigned char)t[end] >= 0x80)
                c = fhp_utf8_decode(t + end, n - end, &size);
            else
                c = (unsigned char)t[end];
            if (!is_space(c)) break;
            end += size;
        }
        if (end == i + 1) return 0;
    }
    return end < n && t[end] == ']';
}

/* Whether the '&' at i starts what looks like a character reference: "&copy;", "&#169;". */
static int is_reference(const char *t, size_t n, size_t i) {
    size_t start = i + 1, end;
    if (start < n && t[start] == '#') start++;
    end = start;
    while (end < n && end - start < 32 &&
           (fhp_is_alpha_ascii((unsigned char)t[end]) || fhp_is_digit((unsigned char)t[end])))
        end++;
    return end > start && end < n && t[end] == ';';
}

/* Writes one of the special chars, with a backslash where it would not be plain text. */
static void escape(md *m, const char *t, size_t n, size_t i, unsigned char c) {
    uint32_t next = cp_at(t, n, i + 1); /* 0: not known, the text goes on in another tag */
    uint32_t previous = m->len > 0 ? last_cp(m) : '\n';
    int esc;

    switch (c) {
    case '\\':
        /* a backslash is plain text unless it stands before something it could escape */
        esc = next == 0 || (next < 128 && fhp_is_punctuation_bmp(next));
        break;
    case '*':
        /* emphasis needs a "*" that touches a word: "2 * 3" is plain text */
        esc = m->line_empty || previous != ' ' || next == 0 || !is_space(next);
        break;
    case '_':
        /* inside a word "_" is plain text: snake_case */
        esc = !fhp_is_letter_or_digit_bmp(previous) || !fhp_is_letter_or_digit_bmp(next);
        break;
    case '[':
        /* in a list item "[ ]" and "[x]" would be read as the checkbox of a task */
        esc = m->link_depth > 0 || (m->prefix_count > 0 && is_task_box(t, n, i));
        break;
    case ']':
        esc = m->link_depth > 0;
        if (!esc) m->bracket = (ptrdiff_t)m->len;
        break;
    case '<':
        /* a tag or an autolink: "2 < 3" is plain text */
        esc = next == 0 || (next < 128 && fhp_is_alpha_ascii((unsigned char)next)) || next == '/' || next == '!' ||
              next == '?';
        break;
    case '&':
        esc = is_reference(t, n, i);
        break;
    case '|':
        esc = m->cell_depth > 0;
        break;
    case '~':
        /* strikethrough is "~~": "~5 minutes" is plain text */
        esc = next == '~' || previous == '~';
        break;
    default: /* '`' */
        esc = 1;
        break;
    }

    if (esc) m->buf[m->len++] = '\\';
    m->buf[m->len++] = (char)c;
}

/* The first char of a block: what would start a heading, a list, a quote, a rule or a table there gets a backslash.
   Returns the index of the last char written when more than the backslash was written, otherwise -1. */
static ptrdiff_t block_start(md *m, const char *t, size_t n, size_t i) {
    unsigned char c = (unsigned char)t[i];
    uint32_t next = cp_at(t, n, i + 1);

    switch (c) {
    case '#': {
        /* "# heading": up to six '#' and a space */
        size_t end = i + 1;
        while (end < n && t[end] == '#') end++;
        if (end - i <= 6 && (end == n || is_space(cp_at(t, n, end)))) m->buf[m->len++] = '\\';
        break;
    }
    case '>':
        m->buf[m->len++] = '\\';
        break;
    case '+':
        if (next == 0 || is_space(next)) m->buf[m->len++] = '\\';
        break;
    case '-':
        if (next == 0 || is_space(next) || is_rule_line(t, n, i)) m->buf[m->len++] = '\\';
        break;
    case '=':
    case '|':
    case ':':
        if (is_rule_line(t, n, i)) m->buf[m->len++] = '\\';
        break;
    default:
        if (fhp_is_digit(c)) {
            /* "1. item", "1) item": up to nine digits */
            size_t end = i + 1;
            while (end < n && end - i < 9 && fhp_is_digit((unsigned char)t[end])) end++;
            if (end < n && (t[end] == '.' || t[end] == ')') && (end + 1 == n || is_space(cp_at(t, n, end + 1)))) {
                memcpy(m->buf + m->len, t + i, end - i);
                m->len += end - i;
                m->buf[m->len++] = '\\';
                m->buf[m->len++] = t[end];
                return (ptrdiff_t)end;
            }
        }
        break;
    }
    return -1;
}

/* Writes text (no markup, references decoded): whitespace collapsed to single spaces, and a backslash before every
   char that Markdown would read as its own where it stands. Chars that are safe there are left alone: "snake_case",
   "a * b", "2 < 3", "AT&T", "[1]". */
static void write_text(md *m, const char *t, size_t n) {
    size_t i;
    ensure(m, n * 3 + 16); /* at most a backslash and one more char per char */

    for (i = 0; i < n; i++) {
        unsigned char b = (unsigned char)t[i];
        uint32_t c = b;
        size_t size = 1;
        if (b >= 0x80) c = fhp_utf8_decode(t + i, n - i, &size);

        if (c <= ' ' || (c >= 0x80 && fhp_is_white_space(c))) {
            m->pending_space = 1;
            i += size - 1;
            /* the indent of the source (a line break and a run of spaces between two tags) is passed over at once */
            while (i + 1 < n && (unsigned char)t[i + 1] <= ' ') i++;
            continue;
        }

        if ((m->brk | m->marker_pending | m->heading_pending | m->wraps_to_open | m->close_risk) != 0) {
            begin_content_slow(m, c);
            ensure(m, (n - i) * 3 + 16);
        } else if (m->pending_space) {
            if (!m->line_empty) m->buf[m->len++] = ' ';
            m->pending_space = 0;
        }

        if (c < 128) {
            if (m->block_start) {
                ptrdiff_t last = block_start(m, t, n, i);
                if (last >= 0) {
                    i = (size_t)last;
                    m->line_empty = 0;
                    m->block_start = 0;
                    continue;
                }
            }

            /* "[text]" is plain text until "(", "[" or ":" comes right after it */
            if (m->bracket == (ptrdiff_t)m->len - 1 && (c == '(' || c == '[' || c == ':')) {
                m->buf[m->len - 1] = '\\';
                m->buf[m->len++] = ']';
            }

            if (is_special(b)) {
                escape(m, t, n, i, b);
                m->line_empty = 0;
                m->block_start = 0;
                continue;
            }
            m->buf[m->len++] = (char)b;
            {
                /* the rest of the word: ASCII chars that are written as they are (none of them is special, so none
                   follows a ']' written as plain text) */
                size_t j = i + 1;
                while (j < n && is_plain(t[j])) j++;
                memcpy(m->buf + m->len, t + i + 1, j - i - 1);
                m->len += j - i - 1;
                i = j - 1;
            }
        } else {
            memcpy(m->buf + m->len, t + i, size);
            m->len += size;
            i += size - 1;
        }
        m->line_empty = 0;
        m->block_start = 0;
    }
}

/* The text without what is left of the markup in it (end tags, a tag cut off by the next one) and with its character
   references decoded: its length in the scratch buffer. */
static size_t clean(md *m, const char *t, size_t n) {
    size_t i, len = 0;
    ensure_scratch(m, n + 16);
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)t[i];
        if (c == '<') {
            if (fhp_is_markup_start(t, n, i)) {
                const char *close = (const char *)fhp_memchr(t + i + 1, '>', n - i - 1);
                if (!close) break; /* an unfinished tag: the rest is markup */
                i = (size_t)(close - t);
                continue;
            }
        } else if (c == '&') {
            size_t consumed = 0;
            if (i + 1 < n && t[i + 1] == '#') {
                uint32_t cp;
                consumed = fhp_match_numeric(t + i + 1, n - i - 1, &cp);
                if (consumed) {
                    ensure_scratch(m, len + (n - i) + 8);
                    len += fhp_utf8_encode(cp, m->scratch + len);
                }
            } else {
                fhp_str value;
                consumed = fhp_match_named(t + i + 1, n - i - 1, 0, &value);
                if (consumed) {
                    ensure_scratch(m, len + (n - i) + value.len);
                    memcpy(m->scratch + len, value.ptr, value.len);
                    len += value.len;
                }
            }
            if (consumed) {
                i += consumed;
                continue;
            }
        }
        m->scratch[len++] = (char)c;
    }
    return len;
}

/* Writes the source text [from, to): what is between two tags. */
static void text(md *m, int from, int to) {
    const char *t;
    size_t n;
    if (to <= from || m->gap) return;
    t = m->src + from;
    n = (size_t)(to - from);
    if (fhp_memchr2(t, n, '<', '&')) {
        n = clean(m, t, n);
        t = m->scratch;
    }
    write_text(m, t, n);
}

/* Whether the tag at i is a <br>. */
static int is_line_break_tag(const char *t, size_t n, size_t i) {
    uint32_t c;
    if (i + 3 >= n || (t[i + 1] | 0x20) != 'b' || (t[i + 2] | 0x20) != 'r') return 0;
    c = cp_at(t, n, i + 3);
    return c == '>' || c == '/' || fhp_is_white_space(c);
}

/* The text of source[from..to) in the scratch buffer: tags, comments and invisible content removed, character
   references decoded. Whitespace is collapsed and trimmed, or with preserve kept as written (line breaks as LF, <br>
   as a line break). raw: the content is text only, nothing in it is a tag or a character reference. */
static size_t collect_text(md *m, int from, int to, int preserve, int raw) {
    const char *t;
    size_t n, i, len = 0;
    int space = 0;
    if (to <= from) return 0;
    t = m->src + from;
    n = (size_t)(to - from);
    ensure_scratch(m, n + 16);

    for (i = 0; i < n; i++) {
        unsigned char b = (unsigned char)t[i];
        uint32_t c;
        const char *second = NULL; /* what a reference gives after its first char */
        size_t second_len = 0, size = 1;
        char one[4];
        const char *bytes;
        size_t bytes_len;

        if (b == '<' && !raw && fhp_is_markup_start(t, n, i)) {
            int ok;
            size_t last;
            if (preserve && is_line_break_tag(t, n, i)) {
                ensure_scratch(m, len + 1 + (n - i));
                m->scratch[len++] = '\n';
            }
            last = fhp_skip_markup(t, n, i, &ok);
            if (!ok) break;
            i = last;
            continue;
        }

        if (b >= 0x80)
            c = fhp_utf8_decode(t + i, n - i, &size);
        else
            c = b;
        bytes = t + i;
        bytes_len = size;

        if (b == '&' && !raw) {
            size_t consumed = 0;
            if (i + 1 < n && t[i + 1] == '#') {
                uint32_t cp;
                consumed = fhp_match_numeric(t + i + 1, n - i - 1, &cp);
                if (consumed) {
                    c = cp;
                    bytes_len = fhp_utf8_encode(cp, one);
                    bytes = one;
                }
            } else {
                fhp_str value;
                consumed = fhp_match_named(t + i + 1, n - i - 1, 0, &value);
                if (consumed) {
                    size_t first_size;
                    c = fhp_utf8_decode(value.ptr, value.len, &first_size);
                    bytes = value.ptr;
                    bytes_len = first_size;
                    second = value.ptr + first_size;
                    second_len = value.len - first_size;
                }
            }
            if (consumed) {
                i += consumed;
                size = 1;
            }
        }
        i += size - 1;

        ensure_scratch(m, len + 8 + second_len + (n - i));
        if (preserve) {
            if (c == '\r') {
                /* CR LF and a lone CR are line breaks, as a browser reads the page */
                if (i + 1 < n && t[i + 1] == '\n') continue;
                c = '\n';
                bytes = "\n";
                bytes_len = 1;
            }
            memcpy(m->scratch + len, bytes, bytes_len);
            len += bytes_len;
        } else if (is_space(c)) {
            space = len > 0;
            continue;
        } else {
            if (space) {
                m->scratch[len++] = ' ';
                space = 0;
            }
            memcpy(m->scratch + len, bytes, bytes_len);
            len += bytes_len;
        }

        if (second_len) {
            memcpy(m->scratch + len, second, second_len);
            len += second_len;
        }
    }
    return len;
}

/* ----- attributes ----- */

/* The value of the first attribute with that name as written, or "". */
static fhp_str attribute(md *m, fhp_node n, const char *name) {
    fhp_attr_iter it;
    fhp_scanned_attr a;
    fhp_attr_scanner(m->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        if (ci_eq(fhp_s(m->src + a.name_start, a.name_len), name))
            return a.has_value ? fhp_s(m->src + a.value_start, a.value_len) : FHP_EMPTY;
    }
    return FHP_EMPTY;
}

/* The number an ordered list starts with. */
static int read_start(md *m, fhp_node n) {
    fhp_str value = fhp_trim(attribute(m, n, "start"));
    size_t i;
    int start = 0;
    if (value.len == 0 || value.len > 9) return 1;
    for (i = 0; i < value.len; i++) {
        if (!fhp_is_digit((unsigned char)value.ptr[i])) return 1;
        start = start * 10 + (value.ptr[i] - '0');
    }
    return start;
}

/* ----- links and images ----- */

static int page_prefix(md *m, const char *link, fhp_str *out) {
    fhp_str l = fhp_cs(link);
    fhp_str resolved = fhp_correct_link(m->tmp, l, m->doc->url, m->doc->base);
    if (!fhp_ends_with(resolved, l)) return 0;
    *out = fhp_s(resolved.ptr, resolved.len - l.len);
    return 1;
}

static void read_page(md *m) {
    m->page_read = 1;
    m->page_uri = m->doc->base;
    if (m->page_uri) {
        m->has_site = page_prefix(m, "/x", &m->page_site);
        m->has_folder = page_prefix(m, "x", &m->page_folder);
    }
}

static int is_plain_path_char(unsigned char c) {
    if (fhp_is_alpha_ascii(c) || fhp_is_digit(c)) return 1;
    switch (c) {
    case '-': case '.': case '_': case '~': case '/': case '?': case '=': case '&': case '#': case '+': case ',':
    case ';':
        return 1;
    default:
        return 0;
    }
}

static int contains(fhp_str s, const char *sub) { return fhp_index(s.ptr, s.len, sub, strlen(sub)) >= 0; }

/* A link that is made absolute by putting it after the address of the site or of the folder of the page: a path of
   plain chars with nothing to resolve in it (no "." or ".." names, no "//", no percent-escapes), that starts with "/"
   or with a name. */
static int is_plain_path(fhp_str link) {
    unsigned char first = (unsigned char)link.ptr[0], last;
    const char *hash;
    size_t i;
    if (first == '/' ? link.len > 1 && link.ptr[1] == '/' : !(fhp_is_alpha_ascii(first) || fhp_is_digit(first)))
        return 0;
    for (i = 0; i < link.len; i++)
        if (!is_plain_path_char((unsigned char)link.ptr[i])) return 0;
    last = (unsigned char)link.ptr[link.len - 1];
    hash = (const char *)memchr(link.ptr, '#', link.len);
    /* a name that is or ends with a dot, an empty name, an empty query or fragment, a '#' in the fragment (escaped) */
    return !contains(link, "/.") && !contains(link, "./") && !contains(link, "//") && last != '.' && last != '?' &&
           last != '#' && !contains(link, ".?") && !contains(link, ".#") &&
           !(hash && memchr(hash + 1, '#', link.len - (size_t)(hash - link.ptr) - 1));
}

/* The address as fhp_href gives it: character references decoded and, when the page has a URL, made absolute: prefix,
   if there is one, followed by what is returned. "" for an empty address and for "#". */
static fhp_str resolve_url(md *m, fhp_str raw, fhp_str *prefix, int *has_prefix) {
    int decode;
    *has_prefix = 0;
    *prefix = FHP_EMPTY;
    raw = fhp_trim(raw);
    if (raw.len == 0 || (raw.len == 1 && raw.ptr[0] == '#')) return FHP_EMPTY;

    decode = fhp_needs_decoding(raw);
    if (!decode && (ci_prefix(raw, "http://", NULL) || ci_prefix(raw, "https://", NULL)))
        return raw; /* already what it would be resolved to */

    if (!m->page_read) read_page(m);
    if (!m->page_uri) return decode ? fhp_decode(m->tmp, raw, 1) : raw;

    /* Most links of a page are plain paths: resolved, they are the address of the site or of the folder of the page
       followed by the link as it is written. Nothing is made for them; any other link is resolved as fhp_href does. */
    if (!decode && is_plain_path(raw)) {
        if (raw.ptr[0] == '/' ? m->has_site : m->has_folder) {
            *prefix = raw.ptr[0] == '/' ? m->page_site : m->page_folder;
            *has_prefix = 1;
            return raw;
        }
    }

    return fhp_correct_link(m->tmp, raw, m->doc->url, m->doc->base);
}

/* An address worth writing: not a script and not a file packed into the page. */
static int is_usable_url(fhp_str url) {
    size_t limit = url.len < 12 ? url.len : 12, colon;
    fhp_str scheme;
    const char *c;
    if (url.len == 0) return 0;
    /* every scheme left out has a ':' among its first chars */
    c = (const char *)memchr(url.ptr, ':', limit);
    if (!c) return 1;
    colon = (size_t)(c - url.ptr);
    scheme = fhp_s(url.ptr, colon);
    return !ci_eq(scheme, "javascript") && !ci_eq(scheme, "vbscript") && !ci_eq(scheme, "data");
}

/* Reads href and title of an <a>; 0 when it is not a link to write (no address, a script). */
static int read_link(md *m, fhp_node n) {
    fhp_str href = FHP_EMPTY, url, prefix;
    int has_href = 0, has_title = 0, title_start = 0, title_len = 0, has_prefix;
    fhp_attr_iter it;
    fhp_scanned_attr a;
    fhp_attr_scanner(m->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        fhp_str name = fhp_s(m->src + a.name_start, a.name_len);
        if (!has_href && ci_eq(name, "href")) {
            has_href = 1;
            if (a.has_value) href = fhp_s(m->src + a.value_start, a.value_len);
        } else if (!has_title && ci_eq(name, "title")) {
            has_title = 1;
            if (a.has_value) {
                title_start = (int)a.value_start;
                title_len = (int)a.value_len;
            }
        }
    }
    if (!has_href) return 0;

    url = resolve_url(m, href, &prefix, &has_prefix);
    if (!is_usable_url(url)) return 0;

    m->link_url = url;
    m->link_prefix = prefix;
    m->has_link_prefix = has_prefix;
    m->title_start = title_start;
    m->title_len = title_len;
    return 1;
}

static void write_image(md *m, fhp_node n) {
    fhp_str src = FHP_EMPTY, lazy = FHP_EMPTY, alt = FHP_EMPTY, title = FHP_EMPTY, url, prefix, t;
    int lazy_rank = 0, has_prefix;
    fhp_attr_iter it;
    fhp_scanned_attr a;
    fhp_attr_scanner(m->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        fhp_str name, value;
        if (!a.has_value || a.value_len == 0) continue;
        name = fhp_s(m->src + a.name_start, a.name_len);
        value = fhp_s(m->src + a.value_start, a.value_len);
        if (src.len == 0 && ci_eq(name, "src")) {
            src = value;
        } else if (alt.len == 0 && ci_eq(name, "alt")) {
            alt = value;
        } else if (title.len == 0 && ci_eq(name, "title")) {
            title = value;
        }
        /* Images loaded by a script when they scroll into view: the real address is in one of these, and src, if
           there is one, is a placeholder. */
        else if (lazy_rank < 3 && ci_eq(name, "data-src")) {
            lazy = value;
            lazy_rank = 3;
        } else if (lazy_rank < 2 && ci_eq(name, "data-lazy-src")) {
            lazy = value;
            lazy_rank = 2;
        } else if (lazy_rank < 1 && ci_eq(name, "data-original")) {
            lazy = value;
            lazy_rank = 1;
        }
    }

    url = resolve_url(m, lazy, &prefix, &has_prefix);
    if (!is_usable_url(url)) {
        url = resolve_url(m, src, &prefix, &has_prefix);
        if (!is_usable_url(url)) return;
    }

    begin_content(m, '!');
    PUTS(m, "![");
    m->line_empty = 0;
    m->block_start = 0;

    t = fhp_trim(decoded(m, alt));
    if (t.len) {
        m->link_depth++;
        write_text(m, t.ptr, t.len);
        m->link_depth--;
        m->pending_space = 0;
    }

    PUTS(m, "](");
    write_url(m, has_prefix, prefix, url);
    if (title.len) write_title(m, title);
    put(m, ')');
}

/* A checkbox that starts a list item makes it a task: "- [x] done". */
static void write_checkbox(md *m, fhp_node n) {
    int is_checkbox = 0, is_checked = 0, marker;
    fhp_attr_iter it;
    fhp_scanned_attr a;
    if (m->prefix_count == 0) return;
    marker = m->prefixes[m->prefix_count - 1].marker;
    if (marker == 0 || marker == MARKER_DEFINITION) return;

    fhp_attr_scanner(m->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        fhp_str name = fhp_s(m->src + a.name_start, a.name_len);
        if (a.has_value && ci_eq(name, "type"))
            is_checkbox = ci_eq(fhp_trim(fhp_s(m->src + a.value_start, a.value_len)), "checkbox");
        else if (ci_eq(name, "checked"))
            is_checked = 1;
    }
    if (!is_checkbox) return;

    begin_content(m, '['); /* the marker of the item */
    if (is_checked)
        PUTS(m, "[x]");
    else
        PUTS(m, "[ ]");
    m->line_empty = 0;
    m->block_start = 0;
    m->pending_space = 1;
}

/* ----- code ----- */

static int longest_run(const char *t, size_t n, char c) {
    int longest = 0;
    size_t i = 0;
    while (i < n) {
        int run;
        if (t[i] != c) {
            i++;
            continue;
        }
        run = 1;
        while (i + (size_t)run < n && t[i + (size_t)run] == c) run++;
        if (run > longest) longest = run;
        i += (size_t)run;
    }
    return longest;
}

/* <code>, <kbd>, <samp>, <tt>: a code span. */
static void write_code(md *m, const fhp_nodedata *node) {
    size_t length = collect_text(m, node->inner_start, node->inner_end + 1, 0, 0), i;
    const char *code;
    int fence, pad;
    if (length == 0) return;
    code = m->scratch;

    /* the fence is one backtick longer than the longest run of them in the code */
    fence = longest_run(code, length, '`') + 1;
    pad = code[0] == '`' || code[length - 1] == '`';

    begin_content(m, '`');
    ensure(m, length * 2 + (size_t)fence * 2 + 2);
    put_repeat(m, '`', fence);
    if (pad) put(m, ' ');

    if (m->cell_depth > 0 && memchr(code, '|', length)) {
        /* a table is split into cells before its code spans are read */
        for (i = 0; i < length; i++) {
            if (code[i] == '|') m->buf[m->len++] = '\\';
            m->buf[m->len++] = code[i];
        }
    } else {
        put_n(m, code, length);
    }

    if (pad) put(m, ' ');
    put_repeat(m, '`', fence);
    m->line_empty = 0;
    m->block_start = 0;
}

static int is_language_char(unsigned char c) {
    return fhp_is_alpha_ascii(c) || fhp_is_digit(c) || c == '+' || c == '-' || c == '#' || c == '.' || c == '_';
}

static fhp_str language_of(fhp_str classes) {
    while (classes.len) {
        size_t end = 0, prefix, size, i;
        fhp_str name;
        int ok = 1;
        classes = fhp_trim_start(classes);
        while (end < classes.len && !fhp_space_at(classes.ptr, classes.len, end, &size)) end += size;

        name = fhp_s(classes.ptr, end);
        classes = fhp_s(classes.ptr + end, classes.len - end);

        prefix = ci_prefix(name, "language-", NULL) ? 9 : ci_prefix(name, "lang-", NULL) ? 5 : 0;
        if (prefix == 0 || name.len == prefix || fhp_utf16_len(name) > prefix + 32) continue;

        name = fhp_s(name.ptr + prefix, name.len - prefix);
        for (i = 0; i < name.len; i++)
            if (!is_language_char((unsigned char)name.ptr[i])) ok = 0;
        if (!ok) continue;
        return name;
    }
    return FHP_EMPTY;
}

/* The language of a code block: class="language-x" or lang-x on the <pre> or on its <code>. */
static fhp_str read_language(md *m, int index, const fhp_nodedata *node) {
    fhp_str language = language_of(attribute(m, index, "class"));
    const fhp_nodedata *child;
    if (language.len || (size_t)index + 1 >= m->doc->count) return language;
    child = &m->doc->nodes[index + 1];
    return child->start < node->end && child->key == KEY(FHP_TAG_CODE) ? language_of(attribute(m, index + 1, "class"))
                                                                        : FHP_EMPTY;
}

/* <pre>: a fenced code block, with the language of class="language-...". */
static void write_pre(md *m, int index, const fhp_nodedata *node) {
    /* the content of <xmp> is text as written, with its tags and character references */
    size_t length = collect_text(m, node->inner_start, node->inner_end + 1, 1, fhp_has_raw_text(node->key));
    fhp_str code = fhp_s(m->scratch, length), language;
    int fence, run;

    /* a line break right after <pre> is not part of its text */
    if (code.len && code.ptr[0] == '\n') code = fhp_s(code.ptr + 1, code.len - 1);
    code = fhp_trim_end(code);
    if (code.len == 0) return;

    language = read_language(m, index, node);

    brk(m, BR_BLANK);
    start_line(m);

    run = longest_run(code.ptr, code.len, '`') + 1;
    fence = run > 3 ? run : 3;
    put_repeat(m, '`', fence);
    put_n(m, language.ptr, language.len);

    for (;;) {
        const char *nl = (const char *)memchr(code.ptr, '\n', code.len);
        size_t line = nl ? (size_t)(nl - code.ptr) : code.len;

        new_line(m, line == 0);
        put_n(m, code.ptr, line);

        if (!nl) break;
        code = fhp_s(code.ptr + line + 1, code.len - line - 1);
    }

    new_line(m, 0);
    put_repeat(m, '`', fence);
    m->line_empty = 0;
    m->block_start = 0;
    brk(m, BR_BLANK);
}

/* ----- the open elements ----- */

static void push(md *m, const fhp_nodedata *node, int kind, int a, int b, int c) {
    md_frame *f;
    if (m->frame_count == m->frame_cap) {
        size_t cap = (size_t)m->frame_cap;
        m->frames = (md_frame *)md_grow(m, m->frames, &cap, (size_t)m->frame_count + 1, sizeof(md_frame));
        m->frame_cap = (int)cap;
    }
    f = &m->frames[m->frame_count++];
    f->end = node->end;
    f->inner_end = node->inner_end;
    f->kind = kind;
    f->a = a;
    f->b = b;
    f->c = c;
}

static int digits(int number) {
    int d = 1;
    while (number >= 10) {
        number /= 10;
        d++;
    }
    return d;
}

/* Returns 1 when the element is done with: its content is not to be read as tags and text. */
static int open_tag(md *m, int index, const fhp_nodedata *node, int kind, int container, int is_root) {
    if (m->gap) {
        /* Between the cells of a table only the parts of the table count, and what is wrapped around them. */
        switch (kind) {
        case MD_TABLE: case MD_TABLE_ROW: case MD_TABLE_CELL: case MD_TABLE_PART: case MD_CAPTION: case MD_STRONG:
        case MD_EM: case MD_DEL: case MD_SUB: case MD_SUP: case MD_QUOTE: case MD_LINK:
            break;
        case MD_SKIP: case MD_CODE: case MD_PRE:
            return 1;
        default:
            return 0;
        }
    }

    switch (kind) {
    case MD_SKIP:
        return !is_root; /* asked for directly (<title>), it still gives its text */

    case MD_BLOCK:
        brk(m, BR_BLANK);
        if (container) push(m, node, MD_BLOCK, 0, 0, 0);
        return 0;

    case MD_HEADING:
        brk(m, BR_BLANK);
        if (!container) return 0;
        if (m->in_heading || m->cell_depth > 0) {
            push(m, node, MD_BLOCK, 0, 0, 0);
            return 0;
        }
        m->in_heading = 1;
        m->heading_pending = node->key - KEY(FHP_TAG_H1) + 1;
        push(m, node, MD_HEADING, 0, 0, 0);
        return 0;

    case MD_STRONG: case MD_EM: case MD_DEL: case MD_SUB: case MD_SUP: case MD_QUOTE:
        if (container && activate(m, kind)) push(m, node, kind, 0, 0, 0);
        return 0;

    case MD_LINK:
        /* a link inside a link is its text */
        if (container && m->links && (m->active & BIT(MD_LINK)) == 0 && read_link(m, index) && activate(m, MD_LINK))
            push(m, node, MD_LINK, 0, 0, 0);
        return 0;

    case MD_IMAGE:
        if (m->images) write_image(m, index);
        return 0;

    case MD_CODE:
        if (!container) return 0;
        write_code(m, node);
        return 1;

    case MD_PRE:
        if (!container) return 0;
        if (m->in_heading || m->cell_depth > 0) {
            /* one line there: a code span, set apart as a block is */
            brk(m, BR_BLANK);
            write_code(m, node);
            brk(m, BR_BLANK);
        } else {
            write_pre(m, index, node);
        }
        return 1;

    case MD_BR:
        brk(m, BR_HARD);
        return 0;

    case MD_HR:
        brk(m, BR_BLANK);
        if (m->in_heading || m->cell_depth > 0) return 0; /* no rule in one line */
        start_line(m);
        PUTS(m, "---");
        m->line_empty = 0;
        m->block_start = 0;
        brk(m, BR_BLANK);
        return 0;

    case MD_LIST:
    case MD_ORDERED_LIST: {
        int ordered, other;
        /* a list in a list item follows its text on the next line; any other list is a block of its own */
        brk(m, m->prefix_count > 0 && m->prefixes[m->prefix_count - 1].width != 0 ? BR_LINE : BR_BLANK);
        if (!container) return 0;

        /* Two lists of one kind with nothing between them would be read as one list: the second one gets the other
           marker ("*" for "-", "1)" for "1."). */
        ordered = kind == MD_ORDERED_LIST;
        other = m->last_list_end == (ptrdiff_t)m->len && m->last_list_ordered == ordered &&
                m->last_list_depth == m->prefix_count && !m->last_list_other;

        push(m, node, MD_LIST, ordered ? read_start(m, index) : -1, m->list_frame, other ? 1 : 0);
        m->list_frame = m->frame_count - 1;
        return 0;
    }

    case MD_LIST_ITEM: {
        int marker = MARKER_BULLET, width = 2, other = 0;
        brk(m, BR_LINE);
        m->last_list_end = -1;
        if (!container) return 0;

        if (m->list_frame >= 0) {
            md_frame *list = &m->frames[m->list_frame];
            other = list->c != 0;
            if (list->a >= 0) {
                marker = MARKER_NUMBER + list->a;
                width = digits(list->a) + 2;
                if (list->a < MAX_LIST_NUMBER) list->a++;
            }
        }

        if (!can_indent(m, width)) {
            push(m, node, MD_LIST_ITEM, 0, 0, 0);
            return 0;
        }

        push_prefix(m, width, marker, other);
        push(m, node, MD_LIST_ITEM, 1, 0, 0);
        return 0;
    }

    case MD_BLOCKQUOTE:
        brk(m, BR_BLANK);
        if (!container) return 0;
        if (!can_indent(m, 2) || m->in_heading || m->cell_depth > 0) {
            push(m, node, MD_BLOCK, 0, 0, 0);
            return 0;
        }
        push_prefix(m, 0, 0, 0);
        push(m, node, MD_BLOCKQUOTE, 0, 0, 0);
        return 0;

    case MD_TERM:
        brk(m, BR_BLANK);
        if (container) push(m, node, MD_TERM, 0, 0, 0);
        return 0;

    case MD_DEFINITION:
        brk(m, BR_LINE);
        if (!container) return 0;
        if (!can_indent(m, 2)) {
            push(m, node, MD_LIST_ITEM, 0, 0, 0);
            return 0;
        }
        push_prefix(m, 2, MARKER_DEFINITION, 0);
        push(m, node, MD_LIST_ITEM, 1, 0, 0);
        return 0;

    case MD_INPUT:
        write_checkbox(m, index);
        return 0;

    case MD_TABLE:
        open_table(m, index, node, container);
        return 0;

    case MD_TABLE_ROW:
        open_row(m, node, container);
        return 0;

    case MD_TABLE_CELL:
        open_cell(m, node, container);
        return 0;

    case MD_CAPTION:
        return open_caption(m, node, container);

    default: /* thead, tbody, tfoot */
        return 0;
    }
}

/* Ends the innermost open element; returns the position after it. */
static int close_frame(md *m, int pos) {
    md_frame frame = m->frames[--m->frame_count];
    text(m, pos, frame.inner_end + 1);

    switch (frame.kind) {
    case MD_BLOCK:
        brk(m, BR_BLANK);
        break;

    case MD_HEADING: {
        int written = m->heading_pending == 0;
        m->in_heading = 0;
        m->heading_pending = 0;
        m->pending_space = 0;
        brk(m, BR_BLANK);
        if (written) escape_heading_end(m);
        break;
    }

    case MD_STRONG: case MD_EM: case MD_DEL: case MD_SUB: case MD_SUP: case MD_QUOTE: case MD_LINK:
        deactivate(m, frame.kind);
        break;

    case MD_LIST:
        m->list_frame = frame.b;
        m->last_list_end = (ptrdiff_t)m->len;
        m->last_list_ordered = frame.a >= 0;
        m->last_list_other = frame.c != 0;
        m->last_list_depth = m->prefix_count;
        brk(m, BR_BLANK);
        break;

    case MD_LIST_ITEM:
        /* A blank line asked for at the end of an item (</p></li>, </ul></li>) is not one between the items. */
        if (frame.a != 0 && pop_prefix(m) && m->brk > BR_LINE) m->brk = BR_LINE;
        m->last_list_end = -1; /* a list in the next item is not a neighbour of the one that ended in this item */
        brk(m, BR_LINE);
        break;

    case MD_BLOCKQUOTE:
        pop_prefix(m);
        brk(m, BR_BLANK);
        break;

    case MD_TERM:
        brk(m, BR_LINE);
        break;

    case MD_TABLE:
        close_table(m);
        break;

    case MD_TABLE_CELL:
        close_cell(m, frame.a, frame.b);
        break;

    case MD_CAPTION:
        brk(m, BR_BLANK);
        m->gap = 1;
        break;
    }

    return frame.end + 1;
}

static void run(md *m, int first, int root, int start, int end) {
    const fhp_doc *d = m->doc;
    int count = (int)d->count, pos = start, i;

    for (i = first; i < count; i++) {
        const fhp_nodedata *node = &d->nodes[i];
        int tag_start = node->start, container, key, kind;
        if (tag_start > end) break;

        while (m->frame_count > 0 && m->frames[m->frame_count - 1].end < tag_start) pos = close_frame(m, pos);
        text(m, pos, tag_start);

        /* a tag without an end (<br>, <img>, a comment) has no content */
        container = node->inner_start > 0 && node->inner_end > 0;
        pos = container ? node->inner_start : node->end + 1;

        key = node->key;
        if (key < 0) continue; /* a custom tag: only its content counts */

        kind = kind_of(key);
        if (kind == MD_INLINE) continue;

        if (m->in_table && m->table.row_open && m->cell_depth == 0 && tag_start > m->table.row_end) end_row(m);

        if (open_tag(m, i, node, kind, container, i == root)) {
            /* written as a whole, or left out: the tags inside it are passed over */
            int node_end = node->end;
            pos = node_end + 1;
            while (i + 1 < count && d->nodes[i + 1].start <= node_end) i++;
        }
    }

    while (m->frame_count > 0) pos = close_frame(m, pos);
    text(m, pos, end + 1);
}

/* ----- tables: a table of data is written as a GitHub table, any other one as the blocks in its cells ----- */

static void clear_covered(md *m) {
    if (m->covered_count) memset(m->covered, 0, (size_t)m->covered_count * sizeof(int));
    m->covered_count = 0;
}

/* The first column from column on that no cell of a row above covers. */
static int first_free(const md *m, int column) {
    while (column < m->covered_count && m->covered[column] > 0) column++;
    return column;
}

/* A cell at column also takes the place of cells in the rows below. */
static void cover(md *m, int column, int colspan, int rowspan) {
    int end = column + colspan, c;
    if (end > m->covered_cap) {
        size_t cap = (size_t)m->covered_cap;
        m->covered = (int *)md_grow(m, m->covered, &cap, (size_t)end, sizeof(int));
        m->covered_cap = (int)cap;
    }
    if (end > m->covered_count) {
        memset(m->covered + m->covered_count, 0, (size_t)(end - m->covered_count) * sizeof(int));
        m->covered_count = end;
    }
    for (c = column; c < end; c++) m->covered[c] = rowspan;
}

/* Ends a row for the cells that reach down from it and from the rows above. Returns the width of the row: width, or
   more if a cell from above covers a column further to the right. */
static int uncover_row(md *m, int width) {
    int c;
    for (c = 0; c < m->covered_count; c++) {
        if (m->covered[c] <= 0) continue;
        if (c >= width) width = c + 1;
        m->covered[c]--;
    }
    return width;
}

static int parse_span(fhp_str value, int max) {
    size_t i;
    int span = 0;
    value = fhp_trim_start(value);
    for (i = 0; i < value.len; i++) {
        if (!fhp_is_digit((unsigned char)value.ptr[i])) break;
        span = span * 10 + (value.ptr[i] - '0');
        if (span > max) return max;
    }
    return span == 0 ? 1 : span;
}

static void read_spans(md *m, fhp_node n, int *colspan, int *rowspan) {
    fhp_attr_iter it;
    fhp_scanned_attr a;
    *colspan = 1;
    *rowspan = 1;
    fhp_attr_scanner(m->doc, n, &it);
    while (fhp_next_attr(&it, &a)) {
        fhp_str name, value;
        if (!a.has_value) continue;
        name = fhp_s(m->src + a.name_start, a.name_len);
        value = fhp_s(m->src + a.value_start, a.value_len);
        /* the limits of the HTML standard */
        if (ci_eq(name, "colspan"))
            *colspan = parse_span(value, 1000);
        else if (ci_eq(name, "rowspan"))
            *rowspan = parse_span(value, 65534);
    }
}

/* The chars the empty cells of the table and its delimiter row add to the Markdown. */
static long long padding_cost(const md_scan *scan) {
    long long empty = (long long)scan->rows * scan->columns - scan->cells;
    return empty * 3 + scan->columns * 12LL;
}

static void begin_scan_row(md_scan *scan, int row_end) {
    scan->row_open = 1;
    scan->row_end = row_end;
    scan->column = 0;
    scan->row_cells = 0;
    scan->row_in_head = 0;
    scan->row_all_headings = 1;
}

/* Ends a row of the scan. 0 when the table already needs more padding than the page may get: the empty cells only
   grow from row to row, so it is written as blocks, and the scan stops here (that keeps the scan linear). */
static int end_scan_row(md *m, md_scan *scan) {
    int width = uncover_row(m, scan->column);
    if (width > scan->columns) scan->columns = width;

    /* the heading row: the row of a <thead>, or a first row of <th> only */
    if (scan->rows == 0) scan->header_row = scan->row_in_head || (scan->row_cells > 0 && scan->row_all_headings);

    scan->rows++;
    scan->row_open = 0;
    return padding_cost(scan) <= m->pad_budget;
}

/* Reads the table once before it is written: how many columns it has, whether its first row is a heading row, and
   whether it is a table of data at all. 0 for a table that is written as plain blocks: one with a table inside or
   with a single column (a page layout), one row of blocks, role="presentation". The rows and cells are counted exactly
   as they are written afterwards. */
static int scan_table(md *m, int index, const fhp_nodedata *table) {
    const fhp_doc *d = m->doc;
    int count = (int)d->count, end = table->end, cell_end = -1, j, fits;
    md_scan scan;
    fhp_str role;
    memset(&scan, 0, sizeof scan);

    if (!m->budget_set) {
        /* the cells that may still be written without content, to make the rows of a table even: a row of 1000
           columns above 50,000 short rows would otherwise make megabytes of "|  |" out of a small page */
        size_t chars = fhp_utf16_len(fhp_s(m->src + m->range_start, (size_t)(m->range_end - m->range_start + 1)));
        m->pad_budget += 4LL * (long long)chars + 4096;
        m->budget_set = 1;
    }

    for (j = index + 1; j < count; j++) {
        const fhp_nodedata *node = &d->nodes[j];
        int key, kind;
        if (node->start > end) break;

        key = node->key;
        if (key < 0) continue;
        kind = kind_of(key);
        if (kind == MD_INLINE) continue;

        if (scan.row_open && node->start > scan.row_end && node->start > cell_end && !end_scan_row(m, &scan)) {
            clear_covered(m);
            return 0;
        }

        switch (kind) {
        case MD_TABLE:
            clear_covered(m);
            return 0;

        case MD_SKIP:
            while (j + 1 < count && d->nodes[j + 1].start <= node->end) j++;
            break;

        case MD_TABLE_ROW:
            if (node->start < cell_end) break;
            if (scan.row_open && !end_scan_row(m, &scan)) {
                clear_covered(m);
                return 0;
            }
            begin_scan_row(&scan, node->inner_start > 0 && node->inner_end > 0 ? node->end : end);
            scan.row_in_head = node->parent >= 0 && d->nodes[node->parent].key == KEY(FHP_TAG_THEAD);
            break;

        case MD_TABLE_CELL: {
            int colspan = 1, rowspan = 1;
            size_t open_end;
            if (node->start < cell_end) break;
            if (!scan.row_open) begin_scan_row(&scan, end);

            /* "span", or "ſpan" as .NET compares names: a quick look before the attributes are read */
            open_end = fhp_open_tag_end(d, j);
            if (fhp_index_fold(m->src + node->start, open_end - (size_t)node->start, "pan", 3) >= 0) {
                read_spans(m, j, &colspan, &rowspan);
                if (colspan > 1 || rowspan > 1) scan.spans = 1;
            }

            scan.column = first_free(m, scan.column);
            if (rowspan > 1) cover(m, scan.column, colspan, rowspan);
            scan.column += colspan;

            scan.cells++;
            scan.row_cells++;
            if (key != KEY(FHP_TAG_TH)) scan.row_all_headings = 0;
            cell_end = node->end;
            break;
        }

        case MD_BLOCK: case MD_HEADING: case MD_PRE: case MD_HR: case MD_LIST: case MD_ORDERED_LIST:
        case MD_LIST_ITEM: case MD_BLOCKQUOTE: case MD_TERM: case MD_DEFINITION:
            if (node->start < cell_end) scan.blocks = 1;
            break;
        }
    }

    fits = !scan.row_open || end_scan_row(m, &scan);
    clear_covered(m);

    if (!fits || scan.columns < 2 || (scan.rows == 1 && !scan.header_row && scan.blocks)) return 0;

    role = fhp_trim(attribute(m, index, "role"));
    if (ci_eq(role, "presentation") || ci_eq(role, "none")) return 0;

    m->pad_budget -= padding_cost(&scan);

    memset(&m->table, 0, sizeof m->table);
    m->table.end = end;
    m->table.columns = scan.columns;
    m->table.header_row = scan.header_row;
    m->table.spans = scan.spans;
    return 1;
}

static void write_cells(md *m, int count, const char *cell) {
    size_t n = strlen(cell);
    int c;
    ensure(m, 1 + (size_t)count * n);
    m->buf[m->len++] = '|';
    for (c = 0; c < count; c++) {
        memcpy(m->buf + m->len, cell, n);
        m->len += n;
    }
}

static void begin_row(md *m, int row_end) {
    if (m->table.rows == 0 && !m->table.header_row) {
        /* a Markdown table starts with a heading row: an empty one when the table has none */
        start_line(m);
        write_cells(m, m->table.columns, "  |");
        new_line(m, 0);
        write_cells(m, m->table.columns, " --- |");
        m->brk = BR_LINE;
    }

    start_line(m);
    put(m, '|');
    m->table.row_open = 1;
    m->table.row_end = row_end;
    m->table.column = 0;
    m->line_empty = 0;
    m->block_start = 0;
}

static void end_row(md *m) {
    /* every row has all the columns */
    for (; m->table.column < m->table.columns; m->table.column++) PUTS(m, "  |");

    m->table.row_open = 0;
    uncover_row(m, 0);

    if (m->table.rows == 0 && m->table.header_row) {
        new_line(m, 0);
        write_cells(m, m->table.columns, " --- |");
    }

    m->table.rows++;
    m->brk = BR_LINE;
}

static void open_table(md *m, int index, const fhp_nodedata *node, int container) {
    if (m->in_table) return;

    brk(m, BR_BLANK);
    if (!container) return;

    if (m->in_heading || m->cell_depth > 0 || !scan_table(m, index, node)) {
        push(m, node, MD_BLOCK, 0, 0, 0);
        return;
    }

    m->in_table = 1;
    m->gap = 1;
    push(m, node, MD_TABLE, 0, 0, 0);
}

static void close_table(md *m) {
    if (m->table.row_open) end_row(m);
    m->in_table = 0;
    m->gap = 0;
    clear_covered(m);
    brk(m, BR_BLANK);
}

static void open_row(md *m, const fhp_nodedata *node, int container) {
    if (!m->in_table) {
        brk(m, BR_BLANK);
        if (container) push(m, node, MD_BLOCK, 0, 0, 0);
        return;
    }
    if (m->cell_depth > 0) return;
    if (m->table.row_open) end_row(m);
    begin_row(m, container ? node->end : m->table.end);
}

static void open_cell(md *m, const fhp_nodedata *node, int container) {
    int colspan = 1, rowspan = 1, free_column;
    if (!m->in_table) {
        brk(m, BR_BLANK);
        if (container) push(m, node, MD_BLOCK, 0, 0, 0);
        return;
    }

    if (m->cell_depth > 0) {
        m->pending_space = 1;
        return;
    }

    if (!m->table.row_open) begin_row(m, m->table.end); /* a cell outside any <tr> */

    if (m->table.spans) read_spans(m, (fhp_node)(node - m->doc->nodes), &colspan, &rowspan);

    /* the columns a cell of a row above reaches down to */
    free_column = first_free(m, m->table.column);
    for (; m->table.column < free_column; m->table.column++) PUTS(m, "  |");

    put(m, ' ');
    m->cell_depth = 1;
    m->gap = 0;
    m->cell_prefix_base = m->prefix_count;
    m->line_empty = 1;
    m->block_start = 0;
    m->pending_space = 0;
    m->brk = BR_NONE;

    if (container)
        push(m, node, MD_TABLE_CELL, colspan, rowspan, 0);
    else
        close_cell(m, colspan, rowspan);
}

static void close_cell(md *m, int colspan, int rowspan) {
    int c;
    if (m->wraps_opened > 0) close_wrappers(m);
    m->pending_space = 0;
    m->brk = BR_NONE;
    m->break_depth = INT_MAX;

    PUTS(m, " |");
    for (c = 1; c < colspan; c++) PUTS(m, "  |");

    if (rowspan > 1) cover(m, m->table.column, colspan, rowspan);
    m->table.column += colspan;

    m->cell_depth = 0;
    m->gap = 1;
    m->line_empty = 0;
}

/* <caption>: a paragraph before the table. */
static int open_caption(md *m, const fhp_nodedata *node, int container) {
    if (!m->in_table) {
        brk(m, BR_BLANK);
        if (container) push(m, node, MD_BLOCK, 0, 0, 0);
        return 0;
    }
    if (!container) return 0;
    if (m->cell_depth > 0 || m->table.row_open || m->table.rows > 0) return 1; /* no place for it after the rows */
    m->gap = 0;
    push(m, node, MD_CAPTION, 0, 0, 0);
    return 0;
}

/* ----- the entry points ----- */

/* The Markdown of source[start..end]; first is the first tag that starts in it, root the tag that was asked for, or
   -1. */
static fhp_str convert(const fhp_doc *doc, int first, int root, long long start, long long end, unsigned options,
                       fhp_arena *out) {
    md *m;
    fhp_arena *tmp, *a;
    fhp_mark mark;
    fhp_str result = FHP_EMPTY;
    jmp_buf oom;

    if (end >= (long long)doc->len) end = (long long)doc->len - 1;
    if (start > end) return FHP_EMPTY;

    m = (md *)calloc(1, sizeof(md));
    if (!m) return FHP_EMPTY;
    a = fhp_result_arena(doc, out);
    tmp = fhp_scratch();
    mark = fhp_arena_mark(tmp);
    m->doc = doc;
    m->src = doc->src;
    m->links = (options & FHP_MARKDOWN_NO_LINKS) == 0;
    m->images = (options & FHP_MARKDOWN_NO_IMAGES) == 0;
    m->tmp = tmp;
    m->range_start = (int)start;
    m->range_end = (int)end;
    m->list_frame = -1;
    m->last_list_end = -1;
    m->break_depth = INT_MAX;
    m->bracket = -2;
    m->line_empty = 1;
    m->block_start = 1;

    /* out of memory: longjmp back here, with what is allocated freed below */
    m->oom = &oom;
    if (setjmp(oom) == 0) {
        run(m, first, root, m->range_start, m->range_end);
        if (m->len) {
            char *p = fhp_strndup(a, m->buf, m->len);
            if (p) result = fhp_s(p, m->len);
        }
    }

    free(m->buf);
    free(m->scratch);
    free(m->frames);
    free(m->covered);
    free(m);
    if (a != tmp) fhp_arena_release(tmp, mark);
    return result;
}

fhp_str fhp_markdown(const fhp_doc *doc, fhp_node n, unsigned options, fhp_arena *a) {
    const fhp_nodedata *d;
    if (!doc) return FHP_EMPTY;
    if (n == FHP_NONE) return convert(doc, 0, -1, 0, LLONG_MAX, options, a);
    if (!fhp_valid(doc, n)) return FHP_EMPTY;
    d = fhp_nd(doc, n);
    return convert(doc, n, n, d->start, d->end, options, a);
}

fhp_str fhp_html_to_markdown(const char *html, size_t len, unsigned options, fhp_arena *a) {
    fhp_doc *doc;
    fhp_str result;
    if (!a || !html || len == 0) return FHP_EMPTY;
    doc = fhp_parse(html, len);
    if (!doc) return FHP_EMPTY;
    result = fhp_markdown(doc, FHP_NONE, options, a);
    fhp_free(doc);
    return result;
}
