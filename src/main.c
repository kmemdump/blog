#define _XOPEN_SOURCE 700
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define XML_H_IMPLEMENTATION
#include "md4c-html.h"
#include "tinytemplate.h"
#include "xml.h"

#define ENTRIES_DIR "notes/essays"
#define ENTRY_ASSETS_SUBDIR "assets"
#define ASSETS_DIR "assets"
#define TAGS_FILE "tags"
#define ROBOTS_FILE "robots.txt"
#define TAGS_PATH ASSETS_DIR "/" TAGS_FILE
#define OUT_DIR "build/dist"
#define OUT_ARCHIVE_DIR "archive"
#define TEMPLATES_DIR "templates"
#define MAX_WORDS 65536
#define MAX_WORD_LEN 128

typedef struct {
    char* filename;
    char* stem;
    char* slug;
    char* title;
    char* last_changed_iso;  // published: last git edit
    char* created_iso;       // created: first git commit of the file
    char date_ymd[11];       // published date, YYYY-MM-DD
    char year[5];            // year, month and day of the created date, used in the URL
    char month[3];
    char day[3];
    char* content;
    char** tags;
    size_t tags_count;
    char* out_rel;  // archive/YYYY/MM/DD/slug/index.html
    char* url;      // /archive/YYYY/MM/DD/slug/
} Entry;

typedef struct {
    char** items;
    size_t count;
    size_t cap;
} StrList;

static void die(const char* msg) {
    perror(msg);
    exit(1);
}

static void* xmalloc(size_t n) {
    void* p = malloc(n);
    if (!p) die("malloc");
    return p;
}

static void* xrealloc(void* p, size_t n) {
    void* q = realloc(p, n);
    if (!q) die("realloc");
    return q;
}

static char* xstrdup(const char* s) {
    char* p = strdup(s);
    if (!p) die("strdup");
    return p;
}

static bool ends_with(const char* s, const char* suf) {
    size_t ls = strlen(s), lsu = strlen(suf);
    if (lsu > ls) return false;
    return strcmp(s + ls - lsu, suf) == 0;
}

static void strlist_init(StrList* l) {
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}

static bool strlist_contains(const StrList* l, const char* s) {
    for (size_t i = 0; i < l->count; i++)
        if (strcmp(l->items[i], s) == 0) return true;
    return false;
}

static void strlist_add_unique(StrList* l, const char* s) {
    if (strlist_contains(l, s)) return;
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 32;
        l->items = xrealloc(l->items, l->cap * sizeof(char*));
    }
    l->items[l->count++] = xstrdup(s);
}

static int cmp_strptr(const void* a, const void* b) {
    const char* sa = *(const char* const*)a;
    const char* sb = *(const char* const*)b;
    return strcmp(sa, sb);
}

static void strlist_sort(StrList* l) {
    if (l->count > 1) qsort(l->items, l->count, sizeof(char*), cmp_strptr);
}

static bool mkdir_p(const char* path) {
    char tmp[PATH_MAX];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof(tmp)) return false;
    memcpy(tmp, path, len + 1);
    if (tmp[len - 1] == '/') tmp[len - 1] = 0;
    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

static char* read_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char* buf = xmalloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static bool write_file(const char* path, const char* content) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    size_t len = strlen(content);
    bool ok = fwrite(content, 1, len, f) == len;
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool copy_file(const char* src, const char* dst) {
    FILE* in = fopen(src, "rb");
    if (!in) return false;
    FILE* out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    char buf[8192];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fclose(out) != 0) ok = false;
    return ok;
}

static char* get_site_url(void) {
    const char* domain = getenv("BLOG_DOMAIN");
    if (!domain || !*domain) {
        fprintf(stderr, "BLOG_DOMAIN is not set\n");
        exit(1);
    }
    size_t len = strlen("https://") + strlen(domain) + 1;
    char* url = xmalloc(len);
    snprintf(url, len, "https://%s", domain);
    return url;
}

static char* build_robots_txt(const char* src_path, const char* site_url) {
    char* content = read_file(src_path);
    if (!content) return NULL;
    // replace Sitemap: line
    char* line = strstr(content, "Sitemap:");
    if (!line) {
        // append if missing
        size_t extra = strlen("\nSitemap: ") + strlen(site_url) + strlen("/sitemap.xml\n") + 1;
        char* out = xmalloc(strlen(content) + extra);
        sprintf(out, "%s\nSitemap: %s/sitemap.xml\n", content, site_url);
        free(content);
        return out;
    }
    char* eol = strchr(line, '\n');
    size_t prefix_len = (size_t)(line - content);
    const char* suffix = eol ? eol + 1 : "";
    const char* label = "Sitemap: ";
    size_t out_len = prefix_len + strlen(label) + strlen(site_url) + strlen("/sitemap.xml\n") + strlen(suffix) + 1;
    char* out = xmalloc(out_len);
    memcpy(out, content, prefix_len);
    out[prefix_len] = '\0';
    strcat(out, label);
    strcat(out, site_url);
    strcat(out, "/sitemap.xml\n");
    strcat(out, suffix);
    free(content);
    return out;
}

// Copies every regular file in ASSETS_DIR to OUT_DIR/ASSETS_DIR, except the
// tags list, which is generator input rather than site content.
static bool copy_assets(const char* site_url) {
    if (!mkdir_p(OUT_DIR "/" ASSETS_DIR)) return false;
    DIR* dir = opendir(ASSETS_DIR);
    if (!dir) return false;
    bool ok = true;
    struct dirent* de;
    while (ok && (de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (strcmp(de->d_name, TAGS_FILE) == 0) continue;
        char src[PATH_MAX], dst_assets[PATH_MAX];
        snprintf(src, sizeof(src), "%s/%s", ASSETS_DIR, de->d_name);
        snprintf(dst_assets, sizeof(dst_assets), "%s/%s/%s", OUT_DIR, ASSETS_DIR, de->d_name);
        struct stat st;
        if (stat(src, &st) != 0 || !S_ISREG(st.st_mode)) continue;

        if (strcmp(de->d_name, ROBOTS_FILE) == 0) {
            char dst_root[PATH_MAX];
            snprintf(dst_root, sizeof(dst_root), "%s/%s", OUT_DIR, de->d_name);
            char* robots = build_robots_txt(src, site_url);
            if (!robots || !write_file(dst_root, robots) || !write_file(dst_assets, robots)) {
                fprintf(stderr, "Failed to write robots.txt\n");
                free(robots);
                ok = false;
            } else {
                free(robots);
            }
            continue;
        }

        if (!copy_file(src, dst_assets)) {
            fprintf(stderr, "Failed to copy %s to %s\n", src, dst_assets);
            ok = false;
        }
    }
    closedir(dir);
    return ok;
}

static char* path_join2(const char* a, const char* b) {
    size_t la = strlen(a), lb = strlen(b);
    bool slash = la > 0 && a[la - 1] == '/';
    char* r = xmalloc(la + lb + 2);
    if (slash)
        sprintf(r, "%s%s", a, b);
    else
        sprintf(r, "%s/%s", a, b);
    return r;
}

static bool copy_dir_recursive(const char* src, const char* dst) {
    if (!mkdir_p(dst)) return false;
    DIR* dir = opendir(src);
    if (!dir) return false;
    bool ok = true;
    struct dirent* de;
    while (ok && (de = readdir(dir)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char* src_path = path_join2(src, de->d_name);
        char* dst_path = path_join2(dst, de->d_name);
        struct stat st;
        if (stat(src_path, &st) != 0) {
            ok = false;
        } else if (S_ISDIR(st.st_mode)) {
            ok = copy_dir_recursive(src_path, dst_path);
        } else if (S_ISREG(st.st_mode)) {
            ok = copy_file(src_path, dst_path);
        }
        if (!ok) fprintf(stderr, "Failed to copy %s to %s\n", src_path, dst_path);
        free(src_path);
        free(dst_path);
    }
    closedir(dir);
    return ok;
}

// Markdown links images relative to the entry directory (e.g.
// ![alt](./assets/foo.jpeg)), so the notes assets folder is copied next to the
// generated index.html.
static bool references_entry_assets(const char* markdown) { return strstr(markdown, "assets/") != NULL; }

static char* run_command_capture(const char* cmd) {
    FILE* p = popen(cmd, "r");
    if (!p) return NULL;
    char buf[4096];
    size_t cap = 256, len = 0;
    char* out = xmalloc(cap);
    out[0] = 0;
    while (fgets(buf, sizeof(buf), p)) {
        size_t bl = strlen(buf);
        if (len + bl + 1 > cap) {
            while (len + bl + 1 > cap) cap *= 2;
            out = xrealloc(out, cap);
        }
        memcpy(out + len, buf, bl);
        len += bl;
        out[len] = 0;
    }
    int st = pclose(p);
    (void)st;
    // trim trailing whitespace/newlines
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ' || out[len - 1] == '\t')) {
        out[--len] = 0;
    }
    return out;
}

static void strip_timezone(char* iso) {
    if (!iso) return;
    char* t = strchr(iso, 'T');
    if (!t) return;
    for (char* p = t + 1; *p; p++) {
        if (*p == 'Z' || *p == '+' || *p == '-') {
            *p = '\0';
            return;
        }
    }
}

static char* get_last_edit_iso(const char* filepath_in_repo) {
    // filepath_in_repo relative to notes repo, e.g. essays/foo.md
    char cmd[PATH_MAX * 2];
    snprintf(cmd, sizeof(cmd), "git -C notes log -1 --format=%%aI -- \"%s\"", filepath_in_repo);
    char* out = run_command_capture(cmd);
    if (!out || out[0] == '\0') {
        if (out) free(out);
        out = xstrdup("1970-01-01T00:00:00");
    }
    strip_timezone(out);
    return out;
}

static char* get_created_iso(const char* filepath_in_repo) {
    // Commits that added the file, following renames, newest first; the last
    // line is the commit that first created it.
    char cmd[PATH_MAX * 2];
    snprintf(cmd, sizeof(cmd), "git -C notes log --follow --diff-filter=A --format=%%aI -- \"%s\"", filepath_in_repo);
    char* out = run_command_capture(cmd);
    if (!out || out[0] == '\0') {
        if (out) free(out);
        char* fallback = xstrdup("1970-01-01T00:00:00");
        strip_timezone(fallback);
        return fallback;
    }
    char* last_line = strrchr(out, '\n');
    char* created = last_line ? xstrdup(last_line + 1) : out;
    if (last_line) free(out);
    strip_timezone(created);
    return created;
}

static void derive_date_parts(Entry* e) {
    // iso like 2026-11-03T11:40:00+08:00 or 2026-11-03T11:40:00
    memset(e->date_ymd, 0, sizeof(e->date_ymd));
    if (strlen(e->last_changed_iso) >= 10) {
        memcpy(e->date_ymd, e->last_changed_iso, 10);
        e->date_ymd[10] = 0;
    } else {
        strcpy(e->date_ymd, "1970-01-01");
    }
    if (strlen(e->created_iso) >= 10) {
        memcpy(e->year, e->created_iso, 4);
        e->year[4] = 0;
        memcpy(e->month, e->created_iso + 5, 2);
        e->month[2] = 0;
        memcpy(e->day, e->created_iso + 8, 2);
        e->day[2] = 0;
    } else {
        strcpy(e->year, "1970");
        strcpy(e->month, "01");
        strcpy(e->day, "01");
    }
}

static char* make_slug_from_stem(const char* stem) {
    size_t n = strlen(stem);
    char* s = xmalloc(n + 1);
    size_t j = 0;
    int last_dash = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)stem[i];
        if (isalnum(c)) {
            s[j++] = (char)tolower(c);
            last_dash = 0;
        } else if (c == '-' || c == '_' || isspace(c)) {
            if (j > 0 && !last_dash) {
                s[j++] = '-';
                last_dash = 1;
            }
        } else {
            if (j > 0 && !last_dash) {
                s[j++] = '-';
                last_dash = 1;
            }
        }
    }
    while (j > 0 && s[j - 1] == '-') j--;
    if (j == 0) {
        strcpy(s, "entry");
        return s;
    }
    s[j] = 0;
    return s;
}

static char* make_title_from_stem(const char* stem) {
    size_t n = strlen(stem);
    char* t = xmalloc(n + 1);
    int cap = 1;
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        char c = stem[i];
        if (c == '-' || c == '_') {
            if (j > 0 && t[j - 1] != ' ') t[j++] = ' ';
            cap = 1;
        } else {
            if (cap && isalpha((unsigned char)c)) {
                t[j++] = (char)toupper((unsigned char)c);
                cap = 0;
            } else {
                t[j++] = c;
                if (!isspace((unsigned char)c)) cap = 0;
            }
        }
    }
    t[j] = 0;
    // trim
    while (j > 0 && t[j - 1] == ' ') t[--j] = 0;
    return t;
}

// Uses the first level-1 ATX heading ("# Title") in the markdown as the entry
// title, falling back to a title derived from the filename when the file has
// no such heading.
static char* make_title_from_markdown(const char* md, const char* stem) {
    const char* line = md;
    while (*line) {
        const char* eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);
        if (len > 2 && line[0] == '#' && line[1] == ' ') {
            const char* start = line + 2;
            size_t tlen = len - 2;
            while (tlen > 0 && isspace((unsigned char)start[tlen - 1])) tlen--;
            char* t = xmalloc(tlen + 1);
            memcpy(t, start, tlen);
            t[tlen] = 0;
            return t;
        }
        if (!eol) break;
        line = eol + 1;
    }
    return make_title_from_stem(stem);
}

static void add_words_from_text(StrList* words, const char* text) {
    char buf[MAX_WORD_LEN];
    size_t bi = 0;
    for (const unsigned char* p = (const unsigned char*)text;; p++) {
        unsigned char c = *p;
        if (isalnum(c)) {
            if (bi + 1 < sizeof(buf)) buf[bi++] = (char)tolower(c);
        } else {
            if (bi > 0) {
                buf[bi] = 0;
                strlist_add_unique(words, buf);
                bi = 0;
            }
            if (c == 0) break;
        }
    }
}

static void load_asset_tags(StrList* words) {
    char* content = read_file(TAGS_PATH);
    if (!content) return;
    char buf[MAX_WORD_LEN];
    size_t bi = 0;
    for (const unsigned char* p = (const unsigned char*)content;; p++) {
        unsigned char c = *p;
        if (c && !isspace(c)) {
            if (bi + 1 < sizeof(buf)) buf[bi++] = (char)tolower(c);
        } else {
            if (bi > 0) {
                buf[bi] = 0;
                strlist_add_unique(words, buf);
                bi = 0;
            }
            if (!c) break;
        }
    }
    free(content);
}

static char* html_escape(const char* s) {
    size_t extra = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        switch (*p) {
            case '&':
                extra += 4;
                break;  // &amp;
            case '<':
                extra += 3;
                break;  // &lt;
            case '>':
                extra += 3;
                break;  // &gt;
            case '"':
                extra += 5;
                break;  // &quot;
            default:
                break;
        }
    }
    char* o = xmalloc(strlen(s) + extra + 1);
    char* d = o;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        switch (*p) {
            case '&':
                memcpy(d, "&amp;", 5);
                d += 5;
                break;
            case '<':
                memcpy(d, "&lt;", 4);
                d += 4;
                break;
            case '>':
                memcpy(d, "&gt;", 4);
                d += 4;
                break;
            case '"':
                memcpy(d, "&quot;", 6);
                d += 6;
                break;
            default:
                *d++ = (char)*p;
                break;
        }
    }
    *d = 0;
    return o;
}

typedef struct {
    char* data;
    size_t size;
    size_t cap;
} HtmlBuf;

static void html_buf_append(const MD_CHAR* text, MD_SIZE size, void* userdata) {
    HtmlBuf* b = userdata;
    if (b->size + size + 1 > b->cap) {
        while (b->size + size + 1 > b->cap) b->cap = b->cap ? b->cap * 2 : 1024;
        b->data = xrealloc(b->data, b->cap);
    }
    memcpy(b->data + b->size, text, size);
    b->size += size;
    b->data[b->size] = 0;
}

static char* render_markdown_html(const char* md) {
    HtmlBuf b = {0};
    b.cap = 1024;
    b.data = xmalloc(b.cap);
    b.data[0] = 0;
    unsigned parser_flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS |
                            MD_FLAG_PERMISSIVEURLAUTOLINKS | MD_FLAG_PERMISSIVEAUTOLINKS |
                            MD_FLAG_PERMISSIVEWWWAUTOLINKS;
    unsigned renderer_flags = 0;
    md_html(md, (MD_SIZE)strlen(md), html_buf_append, &b, parser_flags, renderer_flags);
    return b.data;
}

typedef struct {
    char* src;
    tinytemplate_instr_t* program;
} Template;

typedef struct {
    FILE* out;
    bool write_failed;
    void* view;
} RenderCtx;

static bool template_load(Template* t, const char* path) {
    t->program = NULL;
    t->src = read_file(path);
    if (!t->src) {
        fprintf(stderr, "Failed to read template %s\n", path);
        return false;
    }
    char errmsg[256] = "";
    size_t max_instr = 128;
    for (;;) {
        t->program = xrealloc(t->program, max_instr * sizeof(*t->program));
        tinytemplate_status_t status =
            tinytemplate_compile(t->src, strlen(t->src), t->program, max_instr, NULL, errmsg, sizeof(errmsg));
        if (status == TINYTEMPLATE_STATUS_DONE) return true;
        if (status != TINYTEMPLATE_STATUS_EMEMORY) {
            fprintf(stderr, "Failed to compile template %s: %s\n", path, errmsg);
            return false;
        }
        max_instr *= 2;
    }
}

static void render_write(void* userp, const char* str, size_t len) {
    RenderCtx* ctx = userp;
    if (fwrite(str, 1, len, ctx->out) != len) ctx->write_failed = true;
}

static bool template_render(const Template* t, const char* out_path, tinytemplate_getter_t params, void* view) {
    RenderCtx ctx = {.out = fopen(out_path, "wb"), .write_failed = false, .view = view};
    if (!ctx.out) {
        fprintf(stderr, "Failed to open %s: %s\n", out_path, strerror(errno));
        return false;
    }
    char errmsg[256] = "";
    bool ok = tinytemplate_eval(t->src, t->program, &ctx, params, render_write, errmsg, sizeof(errmsg)) ==
              TINYTEMPLATE_STATUS_DONE;
    if (!ok) fprintf(stderr, "Failed to render %s: %s\n", out_path, errmsg);
    if (fclose(ctx.out) != 0 || ctx.write_failed) {
        fprintf(stderr, "Failed to write %s\n", out_path);
        ok = false;
    }
    return ok;
}

static bool key_is(const char* key, size_t len, const char* name) {
    return strlen(name) == len && memcmp(key, name, len) == 0;
}

static void set_cstring(tinytemplate_value_t* value, const char* s) { tinytemplate_set_string(value, s, strlen(s)); }

// tinytemplate writes strings as-is, so string values must be HTML-escaped
// before they are handed to a template, except pre-rendered HTML content.
typedef struct {
    char* title;
    char* created;
    char* published;
    char* content;  // pre-rendered HTML (not escaped)
    char** tags;
    size_t tags_count;
    size_t tags_next;
} EntryView;

static bool entry_view_next_tag(void* data, tinytemplate_value_t* value) {
    EntryView* v = data;
    if (v->tags_next >= v->tags_count) return false;
    set_cstring(value, v->tags[v->tags_next++]);
    return true;
}

static bool entry_view_get(void* userp, const char* key, size_t len, tinytemplate_value_t* value) {
    EntryView* v = ((RenderCtx*)userp)->view;
    if (key_is(key, len, "title"))
        set_cstring(value, v->title);
    else if (key_is(key, len, "created"))
        set_cstring(value, v->created);
    else if (key_is(key, len, "published"))
        set_cstring(value, v->published);
    else if (key_is(key, len, "content"))
        set_cstring(value, v->content);
    else if (key_is(key, len, "tags")) {
        v->tags_next = 0;
        tinytemplate_set_array(value, v, entry_view_next_tag);
    } else
        return false;
    return true;
}

static bool render_entry(const Template* t, const Entry* e) {
    EntryView v = {
        .title = html_escape(e->title),
        .created = html_escape(e->created_iso),
        .published = html_escape(e->last_changed_iso),
        .content = render_markdown_html(e->content),
        .tags = xmalloc((e->tags_count ? e->tags_count : 1) * sizeof(char*)),
        .tags_count = e->tags_count,
    };
    for (size_t i = 0; i < e->tags_count; i++) v.tags[i] = html_escape(e->tags[i]);

    bool ok = template_render(t, e->out_rel, entry_view_get, &v);

    for (size_t i = 0; i < v.tags_count; i++) free(v.tags[i]);
    free(v.tags);
    free(v.title);
    free(v.created);
    free(v.published);
    free(v.content);
    return ok;
}

typedef struct {
    char* url;
    char* title;
    char* date;
} IndexItem;

typedef struct {
    IndexItem* items;
    size_t count;
    size_t next;
} IndexView;

static bool index_item_get(void* data, const char* key, size_t len, tinytemplate_value_t* value) {
    IndexItem* item = data;
    if (key_is(key, len, "url"))
        set_cstring(value, item->url);
    else if (key_is(key, len, "title"))
        set_cstring(value, item->title);
    else if (key_is(key, len, "date"))
        set_cstring(value, item->date);
    else
        return false;
    return true;
}

static bool index_view_next_entry(void* data, tinytemplate_value_t* value) {
    IndexView* v = data;
    if (v->next >= v->count) return false;
    tinytemplate_set_dict(value, &v->items[v->next++], index_item_get);
    return true;
}

static bool index_view_get(void* userp, const char* key, size_t len, tinytemplate_value_t* value) {
    IndexView* v = ((RenderCtx*)userp)->view;
    if (!key_is(key, len, "entries")) return false;
    v->next = 0;
    tinytemplate_set_array(value, v, index_view_next_entry);
    return true;
}

static bool render_index(const Template* t, const char* out_path, Entry* entries, size_t n) {
    // sort entries by date desc, then title
    size_t* idx = xmalloc((n ? n : 1) * sizeof(size_t));
    for (size_t i = 0; i < n; i++) idx[i] = i;
    for (size_t i = 1; i < n; i++) {
        size_t key = idx[i];
        size_t j = i;
        while (j > 0) {
            Entry *a = &entries[idx[j - 1]], *b = &entries[key];
            int c = strcmp(b->created_iso, a->created_iso);  // desc by date
            if (c == 0) c = strcmp(a->title, b->title);
            if (c <= 0) break;
            idx[j] = idx[j - 1];
            j--;
        }
        idx[j] = key;
    }

    IndexView v = {.items = xmalloc((n ? n : 1) * sizeof(IndexItem)), .count = n, .next = 0};
    for (size_t i = 0; i < n; i++) {
        Entry* e = &entries[idx[i]];
        v.items[i].url = html_escape(e->url);
        v.items[i].title = html_escape(e->title);
        v.items[i].date = html_escape(e->created_iso);
    }

    bool ok = template_render(t, out_path, index_view_get, &v);

    for (size_t i = 0; i < n; i++) {
        free(v.items[i].url);
        free(v.items[i].title);
        free(v.items[i].date);
    }
    free(v.items);
    free(idx);
    return ok;
}

static int cmp_entries_name(const void* a, const void* b) {
    const Entry *ea = (const Entry*)a, *eb = (const Entry*)b;
    return strcmp(ea->filename, eb->filename);
}

static bool write_sitemap(const char* out_path, const char* site_url, Entry* entries, size_t n) {
    XMLNode* urlset = xml_node_new(NULL, "urlset", NULL);
    if (!urlset) return false;
    xml_node_add_attr(urlset, "xmlns", "http://www.sitemaps.org/schemas/sitemap/0.9");

    // index
    XMLNode* index_url = xml_node_new(urlset, "url", NULL);
    char index_loc_str[PATH_MAX];
    snprintf(index_loc_str, sizeof(index_loc_str), "%s/", site_url);
    XMLNode* index_loc = xml_node_new(index_url, "loc", index_loc_str);
    (void)index_loc;
    const char* latest = NULL;
    for (size_t i = 0; i < n; i++) {
        if (!latest || strcmp(entries[i].last_changed_iso, latest) > 0) latest = entries[i].last_changed_iso;
    }
    if (latest) {
        XMLNode* index_lastmod = xml_node_new(index_url, "lastmod", latest);
        (void)index_lastmod;
    }

    for (size_t i = 0; i < n; i++) {
        Entry* e = &entries[i];
        char loc[PATH_MAX];
        snprintf(loc, sizeof(loc), "%s%s", site_url, e->url);
        XMLNode* url = xml_node_new(urlset, "url", NULL);
        XMLNode* loc_node = xml_node_new(url, "loc", loc);
        (void)loc_node;
        XMLNode* lastmod = xml_node_new(url, "lastmod", e->last_changed_iso);
        (void)lastmod;
    }

    XMLString* str = xml_string_new();
    if (!str) {
        xml_node_free(urlset);
        return false;
    }
    xml_string_append(str, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    xml_node_serialize(urlset, str);

    bool ok = write_file(out_path, str->str);
    xml_string_free(str);
    xml_node_free(urlset);
    return ok;
}

int main(void) {
    Template entry_tmpl, index_tmpl;
    if (!template_load(&entry_tmpl, TEMPLATES_DIR "/entry.html")) return 1;
    if (!template_load(&index_tmpl, TEMPLATES_DIR "/index.html")) return 1;

    // collect markdown entries
    DIR* dir = opendir(ENTRIES_DIR);
    if (!dir) {
        fprintf(stderr, "Failed to open %s: %s\n", ENTRIES_DIR, strerror(errno));
        fprintf(stderr, "Ensure submodule is initialized and contains notes/essays.\n");
        return 1;
    }
    Entry* entries = NULL;
    size_t n = 0, cap = 0;
    struct dirent* de;
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (!ends_with(de->d_name, ".md")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            entries = xrealloc(entries, cap * sizeof(Entry));
        }
        Entry* e = &entries[n++];
        memset(e, 0, sizeof(*e));
        e->filename = xstrdup(de->d_name);
    }
    closedir(dir);
    qsort(entries, n, sizeof(Entry), cmp_entries_name);

    for (size_t i = 0; i < n; i++) {
        Entry* e = &entries[i];
        size_t fl = strlen(e->filename);
        e->stem = xmalloc(fl - 2);
        memcpy(e->stem, e->filename, fl - 3);
        e->stem[fl - 3] = 0;
        e->slug = make_slug_from_stem(e->stem);

        char rel_in_repo[PATH_MAX];
        snprintf(rel_in_repo, sizeof(rel_in_repo), "essays/%s", e->filename);
        e->last_changed_iso = get_last_edit_iso(rel_in_repo);
        e->created_iso = get_created_iso(rel_in_repo);
        derive_date_parts(e);

        char* fullpath = path_join2(ENTRIES_DIR, e->filename);
        e->content = read_file(fullpath);
        free(fullpath);
        if (!e->content) {
            fprintf(stderr, "Failed to read %s/%s\n", ENTRIES_DIR, e->filename);
            return 1;
        }
        e->title = make_title_from_markdown(e->content, e->stem);

        StrList asset_tags;
        strlist_init(&asset_tags);
        StrList md_words;
        strlist_init(&md_words);
        load_asset_tags(&asset_tags);
        add_words_from_text(&md_words, e->content);
        StrList tags;
        strlist_init(&tags);
        for (size_t ti = 0; ti < asset_tags.count; ti++) {
            if (strlist_contains(&md_words, asset_tags.items[ti])) {
                strlist_add_unique(&tags, asset_tags.items[ti]);
            }
        }
        strlist_sort(&tags);
        e->tags = tags.items;
        e->tags_count = tags.count;
        for (size_t ti = 0; ti < asset_tags.count; ti++) free(asset_tags.items[ti]);
        free(asset_tags.items);
        for (size_t ti = 0; ti < md_words.count; ti++) free(md_words.items[ti]);
        free(md_words.items);

        char out_rel[PATH_MAX];
        snprintf(out_rel, sizeof(out_rel), "%s/%s/%s/%s/%s/%s/index.html", OUT_DIR, OUT_ARCHIVE_DIR, e->year, e->month,
                 e->day, e->slug);
        e->out_rel = xstrdup(out_rel);
        char url[PATH_MAX];
        snprintf(url, sizeof(url), "/%s/%s/%s/%s/%s/", OUT_ARCHIVE_DIR, e->year, e->month, e->day, e->slug);
        e->url = xstrdup(url);
    }

    char* site_url = get_site_url();
    if (!copy_assets(site_url)) {
        fprintf(stderr, "Failed to copy %s to %s\n", ASSETS_DIR, OUT_DIR "/" ASSETS_DIR);
        free(site_url);
        return 1;
    }

    // write entry pages
    for (size_t i = 0; i < n; i++) {
        Entry* e = &entries[i];
        char dirpath[PATH_MAX];
        snprintf(dirpath, sizeof(dirpath), "%s/%s/%s/%s/%s/%s", OUT_DIR, OUT_ARCHIVE_DIR, e->year, e->month, e->day,
                 e->slug);
        if (!mkdir_p(dirpath)) {
            fprintf(stderr, "Failed to create dir %s\n", dirpath);
            return 1;
        }
        if (references_entry_assets(e->content)) {
            char* assets_src = path_join2(ENTRIES_DIR, ENTRY_ASSETS_SUBDIR);
            char* assets_dst = path_join2(dirpath, ENTRY_ASSETS_SUBDIR);
            bool copied = copy_dir_recursive(assets_src, assets_dst);
            if (!copied) fprintf(stderr, "Failed to copy %s to %s\n", assets_src, assets_dst);
            free(assets_src);
            free(assets_dst);
            if (!copied) return 1;
        }
        if (!render_entry(&entry_tmpl, e)) return 1;
    }

    // index
    if (!render_index(&index_tmpl, OUT_DIR "/index.html", entries, n)) {
        free(site_url);
        return 1;
    }

    if (!write_sitemap(OUT_DIR "/sitemap.xml", site_url, entries, n)) {
        fprintf(stderr, "Failed to write %s/sitemap.xml\n", OUT_DIR);
        free(site_url);
        return 1;
    }

    printf("Generated %zu entries, index.html and sitemap.xml in %s\n", n, OUT_DIR);
    free(site_url);
    return 0;
}
