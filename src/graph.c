#define _XOPEN_SOURCE 700
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "graph.h"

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

static void strlist_free(StrList* l) {
    for (size_t i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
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

static bool line_is_delim(const char* line, size_t len, char c) {
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) len--;
    return len == 3 && line[0] == c && line[1] == c && line[2] == c;
}

static char* copy_trimmed(const char* start, const char* end) {
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) end--;
    if (end - start >= 2 && ((start[0] == '"' && end[-1] == '"') || (start[0] == '\'' && end[-1] == '\''))) {
        start++;
        end--;
    }
    size_t len = (size_t)(end - start);
    char* out = xmalloc(len + 1);
    memcpy(out, start, len);
    out[len] = '\0';
    return out;
}

static void field_add_value(FrontmatterField* field, char* value) {
    if (field->values_count == field->values_cap) {
        field->values_cap = field->values_cap ? field->values_cap * 2 : 8;
        field->values = xrealloc(field->values, field->values_cap * sizeof(char*));
    }
    field->values[field->values_count++] = value;
}

static FrontmatterField* page_get_or_add_field(Page* p, const char* name) {
    for (size_t i = 0; i < p->fields_count; i++) {
        if (strcmp(p->fields[i].name, name) == 0) return &p->fields[i];
    }
    if (p->fields_count == p->fields_cap) {
        p->fields_cap = p->fields_cap ? p->fields_cap * 2 : 8;
        p->fields = xrealloc(p->fields, p->fields_cap * sizeof(FrontmatterField));
    }
    FrontmatterField* field = &p->fields[p->fields_count++];
    memset(field, 0, sizeof(*field));
    field->name = xstrdup(name);
    return field;
}

// Parses a comma-separated array value such as [foo, bar] into field values.
static void parse_field_values(FrontmatterField* field, const char* start, const char* end) {
    while (start < end) {
        while (start < end && (*start == ' ' || *start == '\t' || *start == '[' || *start == ',')) start++;
        if (start >= end || *start == ']') break;
        const char* value_start = start;
        while (start < end && *start != ',' && *start != ']') start++;
        const char* value_end = start;
        while (value_end > value_start &&
               (value_end[-1] == ' ' || value_end[-1] == '\t' || value_end[-1] == '\r'))
            value_end--;
        if (value_end > value_start) field_add_value(field, copy_trimmed(value_start, value_end));
        if (start < end) start++;
    }
}

// Parses the YAML frontmatter block and points body after its closing delimiter
// so frontmatter is not rendered as Markdown. All fields except id are kept in
// source order for list rendering on the page.
static void parse_frontmatter(Page* p) {
    p->body = p->content;
    const char* s = p->content;
    const char* nl = strchr(s, '\n');
    if (!nl || !line_is_delim(s, (size_t)(nl - s), '-')) return;

    const char* close_line = NULL;
    const char* after_close = NULL;
    const char* pos = nl + 1;
    while (*pos) {
        const char* end = strchr(pos, '\n');
        const char* line_end = end ? end : pos + strlen(pos);
        if (line_is_delim(pos, (size_t)(line_end - pos), '-') || line_is_delim(pos, (size_t)(line_end - pos), '.')) {
            close_line = pos;
            after_close = end ? end + 1 : line_end;
            break;
        }
        if (!end) break;
        pos = end + 1;
    }
    if (!close_line) return;

    const char* line = nl + 1;
    while (line < close_line) {
        const char* end = strchr(line, '\n');
        if (!end || end > close_line) end = close_line;
        const char* colon = memchr(line, ':', (size_t)(end - line));
        if (colon) {
            char* key = copy_trimmed(line, colon);
            if (key[0] != '\0') {
                if (strcmp(key, "identifier") == 0 || strcmp(key, "id") == 0) {
                    free(p->id);
                    p->id = copy_trimmed(colon + 1, end);
                } else {
                    FrontmatterField* field = page_get_or_add_field(p, key);
                    parse_field_values(field, colon + 1, end);
                }
            }
            free(key);
        }
        line = (end < close_line && *end == '\n') ? end + 1 : close_line;
    }
    p->body = (char*)after_close;
}

static char* stem_from_rel(const char* rel) {
    const char* base = strrchr(rel, '/');
    base = base ? base + 1 : rel;
    size_t len = strlen(base);
    if (ends_with(base, ".md")) len -= 3;
    char* out = xmalloc(len + 1);
    memcpy(out, base, len);
    out[len] = '\0';
    return out;
}

static bool collect_markdown_files(const char* fs_dir, const char* rel_dir, StrList* out) {
    DIR* dir = opendir(fs_dir);
    if (!dir) {
        fprintf(stderr, "Failed to open %s: %s\n", fs_dir, strerror(errno));
        return false;
    }
    bool ok = true;
    struct dirent* de;
    while (ok && (de = readdir(dir)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (de->d_name[0] == '.' || de->d_name[0] == '_') continue;
        char* fs_path = path_join2(fs_dir, de->d_name);
        char* rel_path = rel_dir[0] ? path_join2(rel_dir, de->d_name) : xstrdup(de->d_name);
        struct stat st;
        if (stat(fs_path, &st) != 0) {
            fprintf(stderr, "Failed to stat %s: %s\n", fs_path, strerror(errno));
            ok = false;
        } else if (S_ISDIR(st.st_mode)) {
            ok = collect_markdown_files(fs_path, rel_path, out);
        } else if (S_ISREG(st.st_mode) && ends_with(de->d_name, ".md")) {
            strlist_add_unique(out, rel_path);
        }
        free(fs_path);
        free(rel_path);
    }
    closedir(dir);
    return ok;
}

const FrontmatterField* page_find_field(const Page* page, const char* name) {
    for (size_t i = 0; i < page->fields_count; i++) {
        if (strcmp(page->fields[i].name, name) == 0) return &page->fields[i];
    }
    return NULL;
}

const Page* graph_find_page_by_id(const Page* pages, size_t n, const char* id) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(pages[i].id, id) == 0) return &pages[i];
    }
    return NULL;
}

static void page_add_child(Page* p, size_t child_index) {
    for (size_t i = 0; i < p->children_count; i++) {
        if (p->children[i] == child_index) return;
    }
    if (p->children_count == p->children_cap) {
        p->children_cap = p->children_cap ? p->children_cap * 2 : 8;
        p->children = xrealloc(p->children, p->children_cap * sizeof(size_t));
    }
    p->children[p->children_count++] = child_index;
}

static void sort_page_refs(Page* pages, size_t* refs, size_t count) {
    for (size_t i = 1; i < count; i++) {
        size_t key = refs[i];
        size_t j = i;
        while (j > 0) {
            Page* a = &pages[refs[j - 1]];
            Page* b = &pages[key];
            int c = strcmp(b->created_iso, a->created_iso);  // desc by date
            if (c == 0) c = strcmp(a->title, b->title);
            if (c <= 0) break;
            refs[j] = refs[j - 1];
            j--;
        }
        refs[j] = key;
    }
}

void graph_sort_children(Graph* graph) {
    for (size_t i = 0; i < graph->count; i++) {
        sort_page_refs(graph->pages, graph->pages[i].children, graph->pages[i].children_count);
    }
}

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} JsonBuf;

static void json_buf_append_n(JsonBuf* b, const char* s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (b->len + n + 1 > cap) cap *= 2;
        b->data = xrealloc(b->data, cap);
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void json_buf_append(JsonBuf* b, const char* s) { json_buf_append_n(b, s, strlen(s)); }

static void json_append_string(JsonBuf* b, const char* s) {
    json_buf_append_n(b, "\"", 1);
    if (s) {
        for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
            char esc[8];
            switch (*p) {
                case '"':
                    json_buf_append(b, "\\\"");
                    break;
                case '\\':
                    json_buf_append(b, "\\\\");
                    break;
                case '\b':
                    json_buf_append(b, "\\b");
                    break;
                case '\f':
                    json_buf_append(b, "\\f");
                    break;
                case '\n':
                    json_buf_append(b, "\\n");
                    break;
                case '\r':
                    json_buf_append(b, "\\r");
                    break;
                case '\t':
                    json_buf_append(b, "\\t");
                    break;
                default:
                    if (*p < 0x20) {
                        snprintf(esc, sizeof(esc), "\\u%04x", *p);
                        json_buf_append(b, esc);
                    } else {
                        json_buf_append_n(b, (const char*)p, 1);
                    }
                    break;
            }
        }
    }
    json_buf_append_n(b, "\"", 1);
}

typedef struct {
    size_t source;
    size_t target;
    const char* type;
} JsonLink;

static const char* page_group(const Page* page) {
    const FrontmatterField* indexes = page_find_field(page, "indexes");
    if (indexes && indexes->values_count > 0) return indexes->values[0];
    return "root";
}

static bool json_link_exists(const JsonLink* links, size_t count, size_t source, size_t target, const char* type) {
    for (size_t i = 0; i < count; i++) {
        if (links[i].source == source && links[i].target == target && strcmp(links[i].type, type) == 0) return true;
    }
    return false;
}

char* graph_to_json(const Graph* graph) {
    const Page* pages = graph->pages;
    size_t n = graph->count;

    JsonLink* links = NULL;
    size_t link_count = 0;
    size_t link_cap = 0;

    for (size_t i = 0; i < n; i++) {
        const Page* page = &pages[i];
        for (size_t f = 0; f < page->fields_count; f++) {
            const FrontmatterField* field = &page->fields[f];
            for (size_t v = 0; v < field->values_count; v++) {
                const Page* target = graph_find_page_by_id(pages, n, field->values[v]);
                if (!target) continue;
                size_t j = (size_t)(target - pages);
                if (i == j) continue;

                // Semantic relation direction:
                // - relations owned by a node point from that node to the value
                // - references is the inverse facet relation (referencing -> referenced)
                // - relatives is symmetric, normalized to a single unordered pair
                size_t source = i;
                size_t dest = j;
                if (strcmp(field->name, "references") == 0) {
                    source = j;
                    dest = i;
                } else if (strcmp(field->name, "relatives") == 0) {
                    source = i < j ? i : j;
                    dest = i < j ? j : i;
                }

                if (json_link_exists(links, link_count, source, dest, field->name)) continue;
                if (link_count == link_cap) {
                    link_cap = link_cap ? link_cap * 2 : 64;
                    links = xrealloc(links, link_cap * sizeof(JsonLink));
                }
                links[link_count].source = source;
                links[link_count].target = dest;
                links[link_count].type = field->name;
                link_count++;
            }
        }
    }

    JsonBuf b = {0};
    json_buf_append(&b, "{\"nodes\":[");
    for (size_t i = 0; i < n; i++) {
        if (i > 0) json_buf_append(&b, ",");
        json_buf_append(&b, "{\"id\":");
        json_append_string(&b, pages[i].id);
        json_buf_append(&b, ",\"title\":");
        json_append_string(&b, pages[i].title);
        json_buf_append(&b, ",\"url\":");
        json_append_string(&b, pages[i].url);
        json_buf_append(&b, ",\"group\":");
        json_append_string(&b, page_group(&pages[i]));
        json_buf_append(&b, "}");
    }
    json_buf_append(&b, "],\"links\":[");
    for (size_t e = 0; e < link_count; e++) {
        if (e > 0) json_buf_append(&b, ",");
        json_buf_append(&b, "{\"source\":");
        json_append_string(&b, pages[links[e].source].id);
        json_buf_append(&b, ",\"target\":");
        json_append_string(&b, pages[links[e].target].id);
        json_buf_append(&b, ",\"type\":");
        json_append_string(&b, links[e].type);
        json_buf_append(&b, "}");
    }
    json_buf_append(&b, "]}");

    free(links);
    return b.data;
}

bool graph_load(Graph* graph, const char* public_dir) {
    graph->pages = NULL;
    graph->count = 0;

    StrList rels;
    strlist_init(&rels);
    if (!collect_markdown_files(public_dir, "", &rels)) {
        strlist_free(&rels);
        return false;
    }
    strlist_sort(&rels);

    if (rels.count == 0) {
        fprintf(stderr, "No markdown files found in %s\n", public_dir);
        strlist_free(&rels);
        return false;
    }

    Page* pages = xmalloc(rels.count * sizeof(Page));
    memset(pages, 0, rels.count * sizeof(Page));
    graph->pages = pages;
    graph->count = rels.count;

    for (size_t i = 0; i < rels.count; i++) {
        Page* p = &pages[i];
        p->rel = xstrdup(rels.items[i]);
        p->parent_node_index = -1;

        char* fullpath = path_join2(public_dir, p->rel);
        p->content = read_file(fullpath);
        if (!p->content) {
            fprintf(stderr, "Failed to read %s: %s\n", fullpath, strerror(errno));
            free(fullpath);
            strlist_free(&rels);
            graph_free(graph);
            return false;
        }
        free(fullpath);

        parse_frontmatter(p);
        if (!p->id || !*p->id) {
            free(p->id);
            p->id = stem_from_rel(p->rel);
        }
    }

    for (size_t i = 0; i < rels.count; i++) {
        for (size_t j = i + 1; j < rels.count; j++) {
            if (strcmp(pages[i].id, pages[j].id) == 0) {
                fprintf(stderr, "Duplicate node id '%s' in %s/%s and %s/%s\n", pages[i].id, public_dir, pages[i].rel,
                        public_dir, pages[j].rel);
                strlist_free(&rels);
                graph_free(graph);
                return false;
            }
        }
    }

    // Flatten the public directory into a flat node graph. Build parent/child
    // edges from each node's indexes field regardless of file folder.
    for (size_t i = 0; i < rels.count; i++) {
        Page* node = &pages[i];
        const FrontmatterField* indexes = page_find_field(node, "indexes");
        if (!indexes) continue;
        for (size_t k = 0; k < indexes->values_count; k++) {
            const Page* target = graph_find_page_by_id(pages, rels.count, indexes->values[k]);
            if (!target) {
                fprintf(stderr, "Node %s/%s references missing index '%s'\n", public_dir, node->rel,
                        indexes->values[k]);
                strlist_free(&rels);
                graph_free(graph);
                return false;
            }
            size_t target_index = (size_t)(target - pages);
            if (target_index == i) continue;
            if (node->parent_node_index < 0) node->parent_node_index = (int)target_index;
            page_add_child(&pages[target_index], i);
        }
    }

    strlist_free(&rels);
    return true;
}

void graph_free(Graph* graph) {
    for (size_t i = 0; i < graph->count; i++) {
        Page* p = &graph->pages[i];
        free(p->rel);
        free(p->id);
        free(p->title);
        free(p->content);
        free(p->html);
        free(p->last_changed_iso);
        free(p->created_iso);
        free(p->out_dir);
        free(p->out_file);
        free(p->url);
        free(p->children);
        for (size_t j = 0; j < p->fields_count; j++) {
            free(p->fields[j].name);
            for (size_t k = 0; k < p->fields[j].values_count; k++) free(p->fields[j].values[k]);
            free(p->fields[j].values);
        }
        free(p->fields);
    }
    free(graph->pages);
    graph->pages = NULL;
    graph->count = 0;
}
