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
#include "graph.h"
#include "md4c-html.h"
#include "tinytemplate.h"
#include "xml.h"

#define PUBLIC_DIR "notes/public"
#define ROOT_SOURCE "root.md"
#define ENTRY_ASSETS_SUBDIR ".assets"
#define ASSETS_DIR "assets"
#define ROBOTS_FILE "robots.txt"
#define OUT_DIR "build/dist"
#define TEMPLATES_DIR "templates"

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
    const char* domain = getenv("DOMAIN");
    if (!domain || !*domain) {
        fprintf(stderr, "DOMAIN is not set\n");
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

// Copies every regular file in ASSETS_DIR to OUT_DIR/ASSETS_DIR
static bool copy_assets(const char* site_url) {
    if (!mkdir_p(OUT_DIR "/" ASSETS_DIR)) return false;
    DIR* dir = opendir(ASSETS_DIR);
    if (!dir) return false;
    bool ok = true;
    struct dirent* de;
    while (ok && (de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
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

static char* dirname_dup(const char* path) {
    const char* slash = strrchr(path, '/');
    if (!slash) return xstrdup(".");
    size_t n = (size_t)(slash - path);
    if (n == 0) return xstrdup("/");
    char* r = xmalloc(n + 1);
    memcpy(r, path, n);
    r[n] = '\0';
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

typedef struct {
    char* path;
    char* created;
    char* changed;
} PathDateEntry;

typedef struct {
    PathDateEntry* items;
    size_t count;
    size_t cap;
} PathDateMap;

static PathDateEntry* path_date_find(const PathDateMap* map, const char* path) {
    for (size_t i = 0; i < map->count; i++) {
        if (strcmp(map->items[i].path, path) == 0) return &map->items[i];
    }
    return NULL;
}

static PathDateEntry* path_date_ensure(PathDateMap* map, const char* path) {
    PathDateEntry* entry = path_date_find(map, path);
    if (entry) return entry;
    if (map->count == map->cap) {
        map->cap = map->cap ? map->cap * 2 : 64;
        map->items = xrealloc(map->items, map->cap * sizeof(*map->items));
    }
    entry = &map->items[map->count++];
    entry->path = xstrdup(path);
    entry->created = NULL;
    entry->changed = NULL;
    return entry;
}

static void path_date_set_created_if_absent(PathDateMap* map, const char* path, const char* date) {
    PathDateEntry* entry = path_date_ensure(map, path);
    if (!entry->created) entry->created = xstrdup(date);
}

static void path_date_set_changed(PathDateMap* map, const char* path, const char* date) {
    PathDateEntry* entry = path_date_ensure(map, path);
    free(entry->changed);
    entry->changed = xstrdup(date);
}

static void path_dates_free(PathDateMap* map) {
    for (size_t i = 0; i < map->count; i++) {
        free(map->items[i].path);
        free(map->items[i].created);
        free(map->items[i].changed);
    }
    free(map->items);
    map->items = NULL;
    map->count = 0;
    map->cap = 0;
}

// Fetches creation and last-change commit dates for every path in one git log
// pass, propagating creation dates across renames.
static void path_dates_load(PathDateMap* map) {
    map->items = NULL;
    map->count = 0;
    map->cap = 0;

    char* out = run_command_capture("git -C notes log --reverse --format=%x01%aI --name-status -M20%");
    if (!out || !out[0]) {
        free(out);
        return;
    }

    char* commit_date = NULL;
    char* line = out;
    while (*line) {
        char* nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        if (line[0] == '\x01') {
            commit_date = line + 1;
            strip_timezone(commit_date);
        } else if (line[0] != '\0' && commit_date) {
            char* tab = strchr(line, '\t');
            if (tab) {
                *tab = '\0';
                char* path = tab + 1;
                if (line[0] == 'A') {
                    path_date_set_created_if_absent(map, path, commit_date);
                    path_date_set_changed(map, path, commit_date);
                } else if (line[0] == 'R' || line[0] == 'C') {
                    char* old_path = path;
                    char* tab2 = strchr(old_path, '\t');
                    if (tab2) {
                        *tab2 = '\0';
                        char* new_path = tab2 + 1;
                        PathDateEntry* old_entry = path_date_find(map, old_path);
                        char* inherited = NULL;
                        if (old_entry && old_entry->created) inherited = xstrdup(old_entry->created);
                        PathDateEntry* new_entry = path_date_ensure(map, new_path);
                        if (!new_entry->created && inherited) {
                            new_entry->created = inherited;
                            inherited = NULL;
                        }
                        free(inherited);
                        path_date_set_changed(map, new_path, commit_date);
                        if (line[0] == 'R') path_date_set_changed(map, old_path, commit_date);
                    }
                } else {
                    path_date_set_changed(map, path, commit_date);
                }
            }
        }

        if (!nl) break;
        line = nl + 1;
    }

    free(out);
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

// Extracts the inner HTML of the first <h1> in rendered markdown; empty when
// the markdown has no top-level heading.
static char* extract_title_from_html(const char* html) {
    const char* start = strstr(html, "<h1>");
    if (!start) return xstrdup("");
    start += strlen("<h1>");
    const char* end = strstr(start, "</h1>");
    if (!end) return xstrdup("");
    size_t len = (size_t)(end - start);
    char* title = xmalloc(len + 1);
    memcpy(title, start, len);
    title[len] = 0;
    return title;
}

// Resolves a relative path against the directory containing current_rel,
// returning a normalized path relative to PUBLIC_DIR. Returns false if the
// target escapes PUBLIC_DIR or does not fit in out.
static bool resolve_relative_target(const char* current_rel, const char* target, char* out, size_t out_cap) {
    const char* slash = strrchr(current_rel, '/');
    size_t base_len = slash ? (size_t)(slash - current_rel) : 0;
    char combined[PATH_MAX];
    int written;
    if (base_len > 0)
        written = snprintf(combined, sizeof(combined), "%.*s/%s", (int)base_len, current_rel, target);
    else
        written = snprintf(combined, sizeof(combined), "%s", target);
    if (written < 0 || (size_t)written >= sizeof(combined)) return false;

    size_t len = strlen(combined);
    while (len > 0 && combined[len - 1] == '/') combined[--len] = '\0';

    char result[PATH_MAX];
    size_t rlen = 0;
    result[0] = '\0';
    const char* p = combined;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char* seg = p;
        while (*p && *p != '/') p++;
        size_t seg_len = (size_t)(p - seg);
        if (seg_len == 1 && seg[0] == '.') continue;
        if (seg_len == 2 && seg[0] == '.' && seg[1] == '.') {
            if (rlen == 0) return false;
            while (rlen > 0 && result[rlen - 1] != '/') rlen--;
            if (rlen > 0) rlen--;
            result[rlen] = '\0';
            continue;
        }
        if (rlen + seg_len + 1 > sizeof(result)) return false;
        if (rlen > 0) result[rlen++] = '/';
        memcpy(result + rlen, seg, seg_len);
        rlen += seg_len;
        result[rlen] = '\0';
    }
    if (strlen(result) >= out_cap) return false;
    strcpy(out, result);
    return true;
}

static const Page* find_page_by_rel(const Page* pages, size_t n, const char* rel) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(pages[i].rel, rel) == 0) return &pages[i];
    }
    return NULL;
}

// Maps a relative link to another note (e.g. ./foo or ./foo.md) to that page's
// URL, preserving any #fragment or ?query. Returns NULL when the href is not a
// relative note link and should be left as-is.
static char* resolve_note_href(const char* current_rel, const char* href, const Page* pages, size_t n) {
    if (!href[0] || href[0] == '/' || href[0] == '#') return NULL;
    for (const char* c = href; *c && *c != '/' && *c != '#' && *c != '?'; c++) {
        if (*c == ':') return NULL;  // URL scheme such as https: or mailto:
    }

    const char* suffix = strpbrk(href, "#?");
    size_t target_len = suffix ? (size_t)(suffix - href) : strlen(href);
    if (target_len == 0 || target_len >= PATH_MAX) return NULL;
    char target[PATH_MAX];
    memcpy(target, href, target_len);
    target[target_len] = '\0';

    char resolved[PATH_MAX];
    if (!resolve_relative_target(current_rel, target, resolved, sizeof(resolved))) return NULL;
    if (!resolved[0]) return NULL;

    const Page* match = find_page_by_rel(pages, n, resolved);
    if (!match && !ends_with(resolved, ".md")) {
        char candidate[PATH_MAX];
        int written = snprintf(candidate, sizeof(candidate), "%s.md", resolved);
        if (written > 0 && (size_t)written < sizeof(candidate))
            match = find_page_by_rel(pages, n, candidate);
    }
    if (!match) return NULL;

    char* url = html_escape(match->url);
    size_t suffix_len = suffix ? strlen(suffix) : 0;
    size_t len = strlen(url) + suffix_len + 1;
    char* out = xmalloc(len);
    snprintf(out, len, "%s%s", url, suffix ? suffix : "");
    free(url);
    return out;
}

// Rewrites relative Markdown links to other notes in rendered HTML so they
// point at the generated page routes instead of resolving against the current
// page's URL. Image and asset links (e.g. ./.assets/...) are left untouched.
static char* rewrite_note_links(const char* html, const char* current_rel, const Page* pages, size_t n) {
    static const char marker[] = "<a href=\"";
    size_t marker_len = sizeof(marker) - 1;
    HtmlBuf b = {0};
    const char* p = html;
    for (;;) {
        const char* found = strstr(p, marker);
        if (!found) {
            html_buf_append(p, (MD_SIZE)strlen(p), &b);
            break;
        }
        html_buf_append(p, (MD_SIZE)((size_t)(found - p) + marker_len), &b);
        const char* href_start = found + marker_len;
        const char* href_end = strchr(href_start, '"');
        if (!href_end) {
            html_buf_append(href_start, (MD_SIZE)strlen(href_start), &b);
            break;
        }
        size_t href_len = (size_t)(href_end - href_start);
        char* href = xmalloc(href_len + 1);
        memcpy(href, href_start, href_len);
        href[href_len] = '\0';

        char* replacement = resolve_note_href(current_rel, href, pages, n);
        if (replacement) {
            html_buf_append(replacement, (MD_SIZE)strlen(replacement), &b);
            free(replacement);
        } else {
            html_buf_append(href, (MD_SIZE)href_len, &b);
        }
        free(href);
        p = href_end;
    }
    return b.data;
}

static bool load_pages(Graph* graph) {
    if (!graph_load(graph, PUBLIC_DIR)) return false;

    PathDateMap path_dates;
    path_dates_load(&path_dates);

    size_t root = (size_t)-1;
    for (size_t i = 0; i < graph->count; i++) {
        Page* p = &graph->pages[i];

        char rel_in_repo[PATH_MAX];
        snprintf(rel_in_repo, sizeof(rel_in_repo), "public/%s", p->rel);
        const PathDateEntry* dates = path_date_find(&path_dates, rel_in_repo);
        p->created_iso = xstrdup(dates && dates->created ? dates->created : "1970-01-01T00:00:00");
        p->last_changed_iso = xstrdup(dates && dates->changed ? dates->changed : "1970-01-01T00:00:00");

        p->html = render_markdown_html(p->body);
        p->title = extract_title_from_html(p->html);

        if (strcmp(p->rel, ROOT_SOURCE) == 0) {
            if (root != (size_t)-1) {
                fprintf(stderr, "Duplicate root page %s/%s\n", PUBLIC_DIR, ROOT_SOURCE);
                return false;
            }
            root = i;
            p->url = xstrdup("/");
            p->out_dir = xstrdup(OUT_DIR);
        } else {
            size_t rel_len = strlen(p->rel);
            size_t route_len = rel_len - 3;
            char* route = xmalloc(route_len + 1);
            memcpy(route, p->rel, route_len);
            route[route_len] = '\0';

            size_t url_len = route_len + 3;
            p->url = xmalloc(url_len);
            snprintf(p->url, url_len, "/%s/", route);
            p->out_dir = path_join2(OUT_DIR, route);
            free(route);
        }
        p->out_file = path_join2(p->out_dir, "index.html");
    }

    path_dates_free(&path_dates);

    if (root == (size_t)-1) {
        fprintf(stderr, "Missing root page %s/%s\n", PUBLIC_DIR, ROOT_SOURCE);
        return false;
    }

    for (size_t i = 0; i < graph->count; i++) {
        char* html = rewrite_note_links(graph->pages[i].html, graph->pages[i].rel, graph->pages, graph->count);
        free(graph->pages[i].html);
        graph->pages[i].html = html;
    }

    graph_sort_children(graph);
    return true;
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

typedef struct {
    char* url;
    char* title;
    char* date;
    int has_url;
} PageItem;

typedef struct {
    PageItem* items;
    size_t count;
    size_t next;
} PageItemList;

typedef struct {
    char* name;
    PageItemList entries;
} FrontmatterFieldView;

typedef struct {
    FrontmatterFieldView* items;
    size_t count;
    size_t next;
} FrontmatterFieldList;

typedef struct {
    char* navbar;  // pre-rendered HTML (not escaped)
    char* title;   // extracted from rendered markdown HTML
    char* created;
    char* published;
    char* content;  // pre-rendered HTML (not escaped)
    FrontmatterFieldList frontmatter_fields;
    PageItemList children;
} PageView;

static bool page_item_get(void* data, const char* key, size_t len, tinytemplate_value_t* value) {
    PageItem* item = data;
    if (key_is(key, len, "url"))
        set_cstring(value, item->url);
    else if (key_is(key, len, "title"))
        set_cstring(value, item->title);
    else if (key_is(key, len, "date"))
        set_cstring(value, item->date);
    else if (key_is(key, len, "has_url"))
        tinytemplate_set_int(value, item->has_url);
    else
        return false;
    return true;
}

static bool page_item_list_next(void* data, tinytemplate_value_t* value) {
    PageItemList* list = data;
    if (list->next >= list->count) return false;
    tinytemplate_set_dict(value, &list->items[list->next++], page_item_get);
    return true;
}

static bool page_view_next_child(void* data, tinytemplate_value_t* value) {
    PageView* v = data;
    return page_item_list_next(&v->children, value);
}

static bool frontmatter_field_get(void* data, const char* key, size_t len, tinytemplate_value_t* value) {
    FrontmatterFieldView* field = data;
    if (key_is(key, len, "name"))
        set_cstring(value, field->name);
    else if (key_is(key, len, "entries_count"))
        tinytemplate_set_int(value, (int)field->entries.count);
    else if (key_is(key, len, "entries")) {
        field->entries.next = 0;
        tinytemplate_set_array(value, &field->entries, page_item_list_next);
    } else
        return false;
    return true;
}

static bool page_view_next_frontmatter_field(void* data, tinytemplate_value_t* value) {
    PageView* v = data;
    if (v->frontmatter_fields.next >= v->frontmatter_fields.count) return false;
    tinytemplate_set_dict(value, &v->frontmatter_fields.items[v->frontmatter_fields.next++], frontmatter_field_get);
    return true;
}

static bool page_view_get(void* userp, const char* key, size_t len, tinytemplate_value_t* value) {
    PageView* v = ((RenderCtx*)userp)->view;
    if (key_is(key, len, "navbar"))
        set_cstring(value, v->navbar);
    else if (key_is(key, len, "title"))
        set_cstring(value, v->title);
    else if (key_is(key, len, "created"))
        set_cstring(value, v->created);
    else if (key_is(key, len, "published"))
        set_cstring(value, v->published);
    else if (key_is(key, len, "content"))
        set_cstring(value, v->content);
    else if (key_is(key, len, "children_count"))
        tinytemplate_set_int(value, (int)v->children.count);
    else if (key_is(key, len, "children")) {
        v->children.next = 0;
        tinytemplate_set_array(value, v, page_view_next_child);
    } else if (key_is(key, len, "frontmatter_fields_count"))
        tinytemplate_set_int(value, (int)v->frontmatter_fields.count);
    else if (key_is(key, len, "frontmatter_fields")) {
        v->frontmatter_fields.next = 0;
        tinytemplate_set_array(value, v, page_view_next_frontmatter_field);
    } else
        return false;
    return true;
}

static PageItem* build_page_items(const Page* pages, const size_t* refs, size_t count) {
    PageItem* items = xmalloc((count ? count : 1) * sizeof(PageItem));
    for (size_t i = 0; i < count; i++) {
        const Page* page = &pages[refs[i]];
        items[i].url = html_escape(page->url);
        items[i].title = xstrdup(page->title);
        items[i].date = html_escape(page->created_iso);
        items[i].has_url = 1;
    }
    return items;
}

static PageItem* build_frontmatter_items(const Page* pages, size_t n, const FrontmatterField* field) {
    PageItem* items = xmalloc((field->values_count ? field->values_count : 1) * sizeof(PageItem));
    for (size_t i = 0; i < field->values_count; i++) {
        const Page* target = graph_find_page_by_id(pages, n, field->values[i]);
        if (target) {
            items[i].url = html_escape(target->url);
            items[i].title = xstrdup(target->title);
            items[i].date = html_escape(target->created_iso);
            items[i].has_url = 1;
        } else {
            items[i].url = xstrdup("");
            items[i].title = html_escape(field->values[i]);
            items[i].date = xstrdup("");
            items[i].has_url = 0;
        }
    }
    return items;
}

static void add_frontmatter_field_view(
    FrontmatterFieldView* fields,
    size_t* count,
    const char* name,
    PageItem* items,
    size_t item_count
) {
    char* display_name = xstrdup(name);
    if (display_name[0]) display_name[0] = (char)toupper((unsigned char)display_name[0]);
    fields[*count].name = display_name;
    fields[*count].entries.items = items;
    fields[*count].entries.count = item_count;
    fields[*count].entries.next = 0;
    (*count)++;
}

static FrontmatterFieldView* build_frontmatter_fields(const Page* pages, size_t n, const Page* p, size_t* out_count) {
    FrontmatterFieldView* fields = xmalloc((p->fields_count + 3) * sizeof(FrontmatterFieldView));
    size_t count = 0;
    bool added_subdomains = false;
    bool added_subcategories = false;
    bool added_subgenres = false;

    for (size_t i = 0; i < p->fields_count; i++) {
        const FrontmatterField* field = &p->fields[i];
        if (field->values_count > 0) {
            add_frontmatter_field_view(
                fields,
                &count,
                field->name,
                build_frontmatter_items(pages, n, field),
                field->values_count
            );
        }
        if (!added_subdomains && strcmp(field->name, "domains") == 0 && p->subdomains_count > 0) {
            add_frontmatter_field_view(
                fields,
                &count,
                "subdomains",
                build_page_items(pages, p->subdomains, p->subdomains_count),
                p->subdomains_count
            );
            added_subdomains = true;
        } else if (!added_subcategories && strcmp(field->name, "categories") == 0 && p->subcategories_count > 0) {
            add_frontmatter_field_view(
                fields,
                &count,
                "subcategories",
                build_page_items(pages, p->subcategories, p->subcategories_count),
                p->subcategories_count
            );
            added_subcategories = true;
        } else if (!added_subgenres && strcmp(field->name, "genres") == 0 && p->subgenres_count > 0) {
            add_frontmatter_field_view(
                fields,
                &count,
                "subgenres",
                build_page_items(pages, p->subgenres, p->subgenres_count),
                p->subgenres_count
            );
            added_subgenres = true;
        }
    }

    if (!added_subdomains && p->subdomains_count > 0) {
        add_frontmatter_field_view(
            fields,
            &count,
            "subdomains",
            build_page_items(pages, p->subdomains, p->subdomains_count),
            p->subdomains_count
        );
    }
    if (!added_subcategories && p->subcategories_count > 0) {
        add_frontmatter_field_view(
            fields,
            &count,
            "subcategories",
            build_page_items(pages, p->subcategories, p->subcategories_count),
            p->subcategories_count
        );
    }
    if (!added_subgenres && p->subgenres_count > 0) {
        add_frontmatter_field_view(
            fields,
            &count,
            "subgenres",
            build_page_items(pages, p->subgenres, p->subgenres_count),
            p->subgenres_count
        );
    }

    *out_count = count;
    return fields;
}

static void free_page_items(PageItem* items, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(items[i].url);
        free(items[i].title);
        free(items[i].date);
    }
    free(items);
}

static void free_frontmatter_fields(FrontmatterFieldView* fields, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(fields[i].name);
        free_page_items(fields[i].entries.items, fields[i].entries.count);
    }
    free(fields);
}

static bool render_page(const Template* t, const Page* pages, size_t n, const Page* p, const char* navbar) {
    if (!mkdir_p(p->out_dir)) {
        fprintf(stderr, "Failed to create dir %s\n", p->out_dir);
        return false;
    }

    if (strstr(p->body, ENTRY_ASSETS_SUBDIR "/") != NULL) {
        char* src_file = path_join2(PUBLIC_DIR, p->rel);
        char* src_parent = dirname_dup(src_file);
        char* assets_src = path_join2(src_parent, ENTRY_ASSETS_SUBDIR);
        char* assets_dst = path_join2(p->out_dir, ENTRY_ASSETS_SUBDIR);
        bool copied = copy_dir_recursive(assets_src, assets_dst);
        if (!copied) fprintf(stderr, "Failed to copy %s to %s\n", assets_src, assets_dst);
        free(src_file);
        free(src_parent);
        free(assets_src);
        free(assets_dst);
        if (!copied) return false;
    }

    size_t frontmatter_fields_count = 0;
    FrontmatterFieldView* frontmatter_fields =
        build_frontmatter_fields(pages, n, p, &frontmatter_fields_count);
    PageView v = {
        .navbar = xstrdup(navbar),
        .title = xstrdup(p->title),
        .created = html_escape(p->created_iso),
        .published = html_escape(p->last_changed_iso),
        .content = p->html,
        .frontmatter_fields = {.items = frontmatter_fields, .count = frontmatter_fields_count, .next = 0},
        .children = {.items = build_page_items(pages, p->children, p->children_count),
                     .count = p->children_count,
                     .next = 0},
    };

    bool ok = template_render(t, p->out_file, page_view_get, &v);

    free_frontmatter_fields(v.frontmatter_fields.items, v.frontmatter_fields.count);
    free_page_items(v.children.items, v.children.count);
    free(v.navbar);
    free(v.title);
    free(v.created);
    free(v.published);
    return ok;
}

static bool render_pages(const Template* t, Page* pages, size_t n, const char* navbar) {
    for (size_t i = 0; i < n; i++) {
        if (!render_page(t, pages, n, &pages[i], navbar)) return false;
    }
    return true;
}

static void sitemap_add_url(XMLNode* urlset, const char* loc_str, const char* lastmod_str) {
    XMLNode* url = xml_node_new(urlset, "url", NULL);
    XMLNode* loc = xml_node_new(url, "loc", loc_str);
    (void)loc;
    if (lastmod_str) {
        XMLNode* lastmod = xml_node_new(url, "lastmod", lastmod_str);
        (void)lastmod;
    }
}

static bool write_sitemap(const char* out_path, const char* site_url, Page* pages, size_t n) {
    XMLNode* urlset = xml_node_new(NULL, "urlset", NULL);
    if (!urlset) return false;
    xml_node_add_attr(urlset, "xmlns", "http://www.sitemaps.org/schemas/sitemap/0.9");

    for (size_t i = 0; i < n; i++) {
        char loc[PATH_MAX];
        snprintf(loc, sizeof(loc), "%s%s", site_url, pages[i].url);
        sitemap_add_url(urlset, loc, pages[i].last_changed_iso);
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

static bool write_graph_data(const Graph* graph) {
    char* json = graph_to_json(graph);
    if (!json) return false;
    bool ok = write_file(OUT_DIR "/assets/graph.json", json);
    if (!ok) fprintf(stderr, "Failed to write %s/assets/graph.json\n", OUT_DIR);
    free(json);
    return ok;
}

static bool render_graph_page(const Template* t, const char* navbar) {
    if (!mkdir_p(OUT_DIR "/visualizer")) {
        fprintf(stderr, "Failed to create dir %s/visualizer\n", OUT_DIR);
        return false;
    }
    PageView v = {.navbar = xstrdup(navbar)};
    bool ok = template_render(t, OUT_DIR "/visualizer/index.html", page_view_get, &v);
    free(v.navbar);
    return ok;
}

int main(void) {
    Template page_tmpl;
    if (!template_load(&page_tmpl, TEMPLATES_DIR "/page.html")) return 1;
    Template graph_tmpl;
    if (!template_load(&graph_tmpl, TEMPLATES_DIR "/graph.html")) return 1;
    char* navbar = read_file(TEMPLATES_DIR "/navbar.html");
    if (!navbar) {
        fprintf(stderr, "Failed to read template %s\n", TEMPLATES_DIR "/navbar.html");
        return 1;
    }

    Graph graph;
    if (!load_pages(&graph)) return 1;
    Page* pages = graph.pages;
    size_t n = graph.count;

    char* site_url = get_site_url();
    if (!copy_assets(site_url)) {
        fprintf(stderr, "Failed to copy %s to %s\n", ASSETS_DIR, OUT_DIR "/" ASSETS_DIR);
        free(site_url);
        graph_free(&graph);
        return 1;
    }
    if (!write_graph_data(&graph)) {
        free(site_url);
        graph_free(&graph);
        return 1;
    }
    if (!render_pages(&page_tmpl, pages, n, navbar)) {
        free(site_url);
        graph_free(&graph);
        return 1;
    }
    if (!render_graph_page(&graph_tmpl, navbar)) {
        free(site_url);
        graph_free(&graph);
        return 1;
    }
    if (!write_sitemap(OUT_DIR "/sitemap.xml", site_url, pages, n)) {
        fprintf(stderr, "Failed to write %s/sitemap.xml\n", OUT_DIR);
        free(site_url);
        graph_free(&graph);
        return 1;
    }

    printf("Generated %zu pages and sitemap.xml in %s\n", n, OUT_DIR);
    free(navbar);
    free(site_url);
    graph_free(&graph);
    return 0;
}
