#define _XOPEN_SOURCE 700
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "graph.h"

#define GRAPH_PI 3.14159265358979323846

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

static void refs_add_unique(size_t** refs, size_t* count, size_t* cap, size_t index) {
    for (size_t i = 0; i < *count; i++) {
        if ((*refs)[i] == index) return;
    }
    if (*count == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        *refs = xrealloc(*refs, *cap * sizeof(size_t));
    }
    (*refs)[(*count)++] = index;
}

static void page_add_child(Page* p, size_t child_index) {
    refs_add_unique(&p->children, &p->children_count, &p->children_cap, child_index);
}

static bool page_has_category(const Page* page, const char* category_id) {
    const FrontmatterField* categories = page_find_field(page, "categories");
    if (!categories) return false;
    for (size_t i = 0; i < categories->values_count; i++) {
        if (strcmp(categories->values[i], category_id) == 0) return true;
    }
    return false;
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
        Page* p = &graph->pages[i];
        sort_page_refs(graph->pages, p->children, p->children_count);
        sort_page_refs(graph->pages, p->subcategories, p->subcategories_count);
        sort_page_refs(graph->pages, p->subdomains, p->subdomains_count);
        sort_page_refs(graph->pages, p->subgenres, p->subgenres_count);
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

typedef struct {
    size_t source;
    size_t target;
    const char** types;
    size_t types_count;
    size_t types_cap;
} JsonLinkGroup;

typedef struct {
    double h;
    double s;
    double l;
} HslColor;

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

static bool group_has_type(const JsonLinkGroup* group, const char* type) {
    for (size_t i = 0; i < group->types_count; i++) {
        if (strcmp(group->types[i], type) == 0) return true;
    }
    return false;
}

static void group_add_type(JsonLinkGroup* group, const char* type) {
    if (group_has_type(group, type)) return;
    if (group->types_count == group->types_cap) {
        group->types_cap = group->types_cap ? group->types_cap * 2 : 2;
        group->types = xrealloc(group->types, group->types_cap * sizeof(const char*));
    }
    group->types[group->types_count++] = type;
}

static void free_json_link_groups(JsonLinkGroup* groups, size_t count) {
    for (size_t i = 0; i < count; i++) free(groups[i].types);
    free(groups);
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static int hex_pair(const char* p) {
    return hex_digit(p[0]) * 16 + hex_digit(p[1]);
}

static void hex_to_rgb(const char* hex, int rgb[3]) {
    const char* value = hex;
    if (*value == '#') value++;
    if (strlen(value) == 3) {
        rgb[0] = hex_digit(value[0]) * 17;
        rgb[1] = hex_digit(value[1]) * 17;
        rgb[2] = hex_digit(value[2]) * 17;
    } else {
        rgb[0] = hex_pair(value);
        rgb[1] = hex_pair(value + 2);
        rgb[2] = hex_pair(value + 4);
    }
}

static HslColor rgb_to_hsl(const int rgb[3]) {
    double r = (double)rgb[0] / 255.0;
    double g = (double)rgb[1] / 255.0;
    double b = (double)rgb[2] / 255.0;
    double max = r;
    double min = r;
    if (g > max) max = g;
    if (b > max) max = b;
    if (g < min) min = g;
    if (b < min) min = b;

    double h = 0.0;
    double s = 0.0;
    double l = (max + min) / 2.0;
    if (max != min) {
        double d = max - min;
        s = l > 0.5 ? d / (2.0 - max - min) : d / (max + min);
        if (max == r) {
            h = (g - b) / d + (g < b ? 6.0 : 0.0);
        } else if (max == g) {
            h = (b - r) / d + 2.0;
        } else {
            h = (r - g) / d + 4.0;
        }
        h /= 6.0;
    }
    HslColor hsl = {h * 360.0, s * 100.0, l * 100.0};
    return hsl;
}

static double clamp_double(double value, double lo, double hi) {
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

static double hue_to_rgb(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 1.0 / 2.0) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

static int color_byte(double value) {
    return (int)floor(clamp_double(value, 0.0, 1.0) * 255.0 + 0.5);
}

static void hsl_to_hex(double h, double s, double l, char out[8]) {
    double hue = fmod(fmod(h, 360.0) + 360.0, 360.0) / 360.0;
    double sat = clamp_double(s, 0.0, 100.0) / 100.0;
    double light = clamp_double(l, 0.0, 100.0) / 100.0;
    double r;
    double g;
    double b;
    if (sat == 0.0) {
        r = g = b = light;
    } else {
        double q = light < 0.5 ? light * (1.0 + sat) : light + sat - light * sat;
        double p = 2.0 * light - q;
        r = hue_to_rgb(p, q, hue + 1.0 / 3.0);
        g = hue_to_rgb(p, q, hue);
        b = hue_to_rgb(p, q, hue - 1.0 / 3.0);
    }
    snprintf(out, 8, "#%02x%02x%02x", color_byte(r), color_byte(g), color_byte(b));
}

static double relative_luminance(const char* hex) {
    int rgb[3];
    hex_to_rgb(hex, rgb);
    double channels[3];
    for (int i = 0; i < 3; i++) {
        double value = (double)rgb[i] / 255.0;
        channels[i] = value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2];
}

static double contrast_ratio(const char* hex_a, const char* hex_b) {
    double lum_a = relative_luminance(hex_a);
    double lum_b = relative_luminance(hex_b);
    double lighter = lum_a > lum_b ? lum_a : lum_b;
    double darker = lum_a < lum_b ? lum_a : lum_b;
    return (lighter + 0.05) / (darker + 0.05);
}

static void derive_group_color(
    const char* parent_hex,
    size_t sibling_index,
    size_t sibling_count,
    const char* bg_hex,
    char out[8]
) {
    int rgb[3];
    hex_to_rgb(parent_hex, rgb);
    HslColor hsl = rgb_to_hsl(rgb);
    double spread = sibling_count > 1 ? fmin(60.0, (double)(sibling_count - 1) * 15.0) : 0.0;
    double hue_offset = sibling_count > 1
        ? -spread / 2.0 + ((double)sibling_index * spread) / (double)(sibling_count - 1)
        : 0.0;
    double light_offset = sibling_count > 1
        ? ((double)sibling_index - (double)(sibling_count - 1) / 2.0) * 3.0
        : 0.0;
    double hue = hsl.h + hue_offset;
    double saturation = fmax(26.0, fmin(90.0, hsl.s * 0.75));
    double lightness = hsl.l + light_offset + 3.0;
    lightness = fmax(58.0, fmin(78.0, lightness));
    hsl_to_hex(hue, saturation, lightness, out);

    int guard = 0;
    while (contrast_ratio(out, bg_hex) < 4.5 && guard < 30) {
        lightness += 1.5;
        hsl_to_hex(hue, saturation, lightness, out);
        guard++;
    }
}

static void average_hex_colors(const char** colors, size_t count, char out[8]) {
    if (count == 0) {
        memcpy(out, "#2f6b3f", 8);
        return;
    }
    long r = 0;
    long g = 0;
    long b = 0;
    for (size_t i = 0; i < count; i++) {
        int rgb[3];
        hex_to_rgb(colors[i], rgb);
        r += rgb[0];
        g += rgb[1];
        b += rgb[2];
    }
    unsigned int rr = (unsigned int)floor((double)r / (double)count + 0.5);
    unsigned int gg = (unsigned int)floor((double)g / (double)count + 0.5);
    unsigned int bb = (unsigned int)floor((double)b / (double)count + 0.5);
    snprintf(out, 8, "#%02x%02x%02x", rr, gg, bb);
}

static void derive_color_from_ancestor(
    const char* ancestor_color,
    int steps,
    const char* bg_hex,
    char out[8]
) {
    char color[8];
    memcpy(color, ancestor_color, 8);
    int count = steps < 1 ? 1 : steps;
    for (int i = 0; i < count; i++) {
        char next[8];
        derive_group_color(color, 0, 1, bg_hex, next);
        memcpy(color, next, 8);
    }
    memcpy(out, color, 8);
}

static double layout_random(void) {
    static uint32_t state = 123456789u;
    state = state * 1664525u + 1013904223u;
    return (double)(state >> 8) / (double)(1u << 24);
}

static void compute_layout(
    size_t n,
    size_t root_idx,
    const int* depth,
    const JsonLinkGroup* groups,
    size_t group_count,
    double* xs,
    double* ys
) {
    int max_depth = 0;
    for (size_t i = 0; i < n; i++) {
        if (depth[i] > max_depth) max_depth = depth[i];
    }

    size_t* counts = xmalloc((size_t)(max_depth + 1) * sizeof(size_t));
    memset(counts, 0, (size_t)(max_depth + 1) * sizeof(size_t));
    for (size_t i = 0; i < n; i++) counts[depth[i]]++;

    double* radii = xmalloc((size_t)(max_depth + 1) * sizeof(double));
    double cumulative = 0.0;
    double previous = 0.0;
    for (int d = 0; d <= max_depth; d++) {
        cumulative += (double)counts[d];
        if (d == 0) {
            radii[d] = 0.0;
        } else {
            double min_radius = previous + 110.0;
            double target = sqrt(cumulative) * 52.0 + (double)d * 18.0;
            radii[d] = min_radius > target ? min_radius : target;
        }
        previous = radii[d];
    }

    double* target_radius = xmalloc(n * sizeof(double));
    for (size_t i = 0; i < n; i++) {
        target_radius[i] = i == root_idx ? 0.0 : radii[depth[i]];
    }

    size_t* layer_positions = xmalloc((size_t)(max_depth + 1) * sizeof(size_t));
    memset(layer_positions, 0, (size_t)(max_depth + 1) * sizeof(size_t));
    for (size_t i = 0; i < n; i++) {
        xs[i] = 0.0;
        ys[i] = 0.0;
        if (i == root_idx) continue;
        int d = depth[i];
        size_t position = layer_positions[d]++;
        double angle = (double)d * 0.37 + ((double)position * 2.0 * GRAPH_PI) / (double)counts[d];
        double radius = target_radius[i];
        xs[i] = cos(angle) * radius;
        ys[i] = sin(angle) * radius;
    }
    xs[root_idx] = 0.0;
    ys[root_idx] = 0.0;

    double* vx = xmalloc(n * sizeof(double));
    double* vy = xmalloc(n * sizeof(double));
    memset(vx, 0, n * sizeof(double));
    memset(vy, 0, n * sizeof(double));

    const double link_distance = 55.0;
    const double repulsion = 9000.0;
    const double link_strength = 0.005;
    const double radial_strength = 0.02;
    const double gravity = 0.001;
    const double damping = 0.82;
    const double min_force_dist2 = 36.0;
    const double max_velocity = 30.0;

    for (int iter = 0; iter < 300; iter++) {
        double alpha = 1.0 - (double)iter / 300.0;
        if (alpha < 0.02) alpha = 0.02;

        for (size_t i = 0; i < n; i++) {
            for (size_t j = i + 1; j < n; j++) {
                double dx = xs[j] - xs[i];
                double dy = ys[j] - ys[i];
                double dist2 = dx * dx + dy * dy;
                if (dist2 < 0.01) {
                    dx = layout_random() - 0.5;
                    dy = layout_random() - 0.5;
                    dist2 = dx * dx + dy * dy + 0.01;
                }
                double effective = dist2 > min_force_dist2 ? dist2 : min_force_dist2;
                double force = repulsion / (effective * sqrt(effective)) * alpha;
                double fx = dx * force;
                double fy = dy * force;
                vx[i] -= fx;
                vy[i] -= fy;
                vx[j] += fx;
                vy[j] += fy;
            }
        }

        for (size_t k = 0; k < group_count; k++) {
            size_t source = groups[k].source;
            size_t target = groups[k].target;
            double ldx = xs[target] - xs[source];
            double ldy = ys[target] - ys[source];
            double dist = sqrt(ldx * ldx + ldy * ldy);
            if (dist == 0.0) dist = 0.01;
            double lf = (dist - link_distance) * link_strength * alpha;
            double lfx = ldx / dist * lf;
            double lfy = ldy / dist * lf;
            vx[source] += lfx;
            vy[source] += lfy;
            vx[target] -= lfx;
            vy[target] -= lfy;
        }

        for (size_t i = 0; i < n; i++) {
            if (i == root_idx) {
                xs[i] = 0.0;
                ys[i] = 0.0;
                vx[i] = 0.0;
                vy[i] = 0.0;
                continue;
            }
            double tr = target_radius[i];
            double current_radius = sqrt(xs[i] * xs[i] + ys[i] * ys[i]);
            if (current_radius == 0.0) current_radius = 0.01;
            if (tr > 0.0) {
                double radial_force = (tr - current_radius) * radial_strength * alpha;
                vx[i] += (xs[i] / current_radius) * radial_force;
                vy[i] += (ys[i] / current_radius) * radial_force;
            }
            vx[i] -= xs[i] * gravity * alpha;
            vy[i] -= ys[i] * gravity * alpha;
            vx[i] *= damping;
            vy[i] *= damping;
            double speed = sqrt(vx[i] * vx[i] + vy[i] * vy[i]);
            if (speed > max_velocity) {
                vx[i] *= max_velocity / speed;
                vy[i] *= max_velocity / speed;
            }
            xs[i] += vx[i];
            ys[i] += vy[i];
        }
    }

    free(counts);
    free(radii);
    free(target_radius);
    free(layer_positions);
    free(vx);
    free(vy);
}

static int compare_index_nodes(const Page* pages, const int* depth, size_t a, size_t b) {
    if (depth[a] != depth[b]) return depth[a] < depth[b] ? -1 : 1;
    int cmp = strcmp(pages[a].id, pages[b].id);
    if (cmp < 0) return -1;
    if (cmp > 0) return 1;
    return 0;
}

static size_t find_url_node(const Page* pages, size_t n, const char* url) {
    for (size_t i = 0; i < n; i++) {
        if (pages[i].url && strcmp(pages[i].url, url) == 0) return i;
    }
    return SIZE_MAX;
}

static size_t find_lowest_ancestor_index_node(
    const Page* pages,
    size_t n,
    const unsigned char* legend_node,
    size_t node_idx,
    size_t root_idx
) {
    const char* node_url = pages[node_idx].url ? pages[node_idx].url : "";
    size_t len = strlen(node_url);
    char* url = xmalloc(len + 1);
    memcpy(url, node_url, len + 1);

    size_t result = root_idx;
    while (len > 0 && !(len == 1 && url[0] == '/')) {
        if (url[len - 1] == '/') {
            len--;
            url[len] = '\0';
        }
        size_t slash = SIZE_MAX;
        for (size_t i = len; i > 0; i--) {
            if (url[i - 1] == '/') {
                slash = i - 1;
                break;
            }
        }
        if (slash == SIZE_MAX) break;
        len = slash + 1;
        url[len] = '\0';
        size_t ancestor = find_url_node(pages, n, url);
        if (ancestor != SIZE_MAX && ancestor != node_idx && legend_node[ancestor]) {
            result = ancestor;
            break;
        }
        if (len == 1 && url[0] == '/') break;
    }
    free(url);
    return result;
}

static void compute_node_colors(
    const Page* pages,
    size_t n,
    size_t root_idx,
    const int* depth,
    const size_t* index_nodes,
    size_t index_count,
    const size_t** index_targets,
    const size_t* index_target_counts,
    const unsigned char* legend_node,
    char* node_colors
) {
    static const char* const palette[] = {
        "#60a5fa", "#fb923c", "#c084fc", "#4ade80", "#f87171", "#2dd4bf", "#e879f9",
        "#fbbf24", "#22d3ee", "#818cf8", "#f472b6", "#a3e635", "#38bdf8"
    };
    const size_t palette_count = sizeof(palette) / sizeof(palette[0]);
    const char* bg_hex = "#1c1b19";

    char* index_colors = xmalloc(n * 8);
    memset(index_colors, 0, n * 8);

    if (index_count == 0) {
        for (size_t i = 0; i < n; i++) memcpy(node_colors + i * 8, palette[0], 8);
        free(index_colors);
        return;
    }

    size_t palette_position = 0;
    for (size_t k = 0; k < index_count; k++) {
        size_t idx = index_nodes[k];
        if (depth[idx] <= 1) {
            memcpy(index_colors + idx * 8, palette[palette_position % palette_count], 8);
            palette_position++;
        }
    }
    if (index_colors[root_idx * 8] != '\0') {
        memcpy(index_colors + root_idx * 8, "#dc2626", 8);
    }

    size_t* parent_order = xmalloc(n * sizeof(size_t));
    size_t parent_count = 0;
    unsigned char* parent_seen = xmalloc(n);
    memset(parent_seen, 0, n);
    size_t** children = xmalloc(n * sizeof(size_t*));
    memset(children, 0, n * sizeof(size_t*));
    size_t* child_counts = xmalloc(n * sizeof(size_t));
    memset(child_counts, 0, n * sizeof(size_t));

    for (size_t k = 0; k < index_count; k++) {
        size_t idx = index_nodes[k];
        if (depth[idx] <= 1) continue;
        size_t parent = SIZE_MAX;
        for (size_t t = 0; t < index_target_counts[idx]; t++) {
            size_t target = index_targets[idx][t];
            if (index_colors[target * 8] != '\0') {
                parent = target;
                break;
            }
        }
        if (parent == SIZE_MAX && index_target_counts[idx] > 0) {
            parent = index_targets[idx][0];
        }
        if (parent == SIZE_MAX) {
            memcpy(index_colors + idx * 8, palette[0], 8);
            continue;
        }
        if (!parent_seen[parent]) {
            parent_seen[parent] = 1;
            parent_order[parent_count++] = parent;
        }
        children[parent] = xrealloc(children[parent], (child_counts[parent] + 1) * sizeof(size_t));
        children[parent][child_counts[parent]++] = idx;
    }

    int guard = 0;
    for (;;) {
        size_t unresolved_count = 0;
        for (size_t k = 0; k < index_count; k++) {
            size_t idx = index_nodes[k];
            if (depth[idx] > 1 && index_colors[idx * 8] == '\0') unresolved_count++;
        }
        if (unresolved_count == 0 || guard >= 20) break;

        bool progressed = false;
        for (size_t p = 0; p < parent_count; p++) {
            size_t parent = parent_order[p];
            if (index_colors[parent * 8] == '\0') continue;
            for (size_t c = 0; c < child_counts[parent]; c++) {
                size_t child = children[parent][c];
                if (index_colors[child * 8] != '\0') continue;
                char color[8];
                derive_group_color(
                    index_colors + parent * 8,
                    c,
                    child_counts[parent],
                    bg_hex,
                    color
                );
                memcpy(index_colors + child * 8, color, 8);
                progressed = true;
            }
        }
        if (!progressed) break;
        guard++;
    }

    size_t unresolved_total = 0;
    for (size_t k = 0; k < index_count; k++) {
        size_t idx = index_nodes[k];
        if (depth[idx] > 1 && index_colors[idx * 8] == '\0') unresolved_total++;
    }
    if (unresolved_total > 0) {
        const char* fallback_parent =
            index_colors[root_idx * 8] != '\0' ? index_colors + root_idx * 8 : palette[0];
        size_t unresolved_index = 0;
        for (size_t k = 0; k < index_count; k++) {
            size_t idx = index_nodes[k];
            if (depth[idx] <= 1 || index_colors[idx * 8] != '\0') continue;
            char color[8];
            derive_group_color(
                fallback_parent,
                unresolved_index,
                unresolved_total,
                bg_hex,
                color
            );
            memcpy(index_colors + idx * 8, color, 8);
            unresolved_index++;
        }
    }

    for (size_t i = 0; i < n; i++) {
        char* out = node_colors + i * 8;
        if (index_colors[i * 8] != '\0') {
            memcpy(out, index_colors + i * 8, 8);
            continue;
        }

        const char** colors = NULL;
        size_t colors_count = 0;
        size_t colors_cap = 0;
        for (size_t t = 0; t < index_target_counts[i]; t++) {
            size_t target = index_targets[i][t];
            if (index_colors[target * 8] == '\0') continue;
            if (colors_count == colors_cap) {
                colors_cap = colors_cap ? colors_cap * 2 : 4;
                colors = xrealloc(colors, colors_cap * sizeof(const char*));
            }
            colors[colors_count++] = index_colors + target * 8;
        }
        if (colors_count > 0) {
            char color[8];
            average_hex_colors(colors, colors_count, color);
            memcpy(out, color, 8);
            free(colors);
            continue;
        }
        free(colors);

        size_t ancestor = find_lowest_ancestor_index_node(pages, n, legend_node, i, root_idx);
        const char* ancestor_color =
            index_colors[ancestor * 8] != '\0'
                ? index_colors + ancestor * 8
                : (index_colors[root_idx * 8] != '\0' ? index_colors + root_idx * 8 : palette[0]);
        int steps = depth[i] - depth[ancestor];
        if (steps < 1) steps = 1;
        char color[8];
        derive_color_from_ancestor(ancestor_color, steps, bg_hex, color);
        memcpy(out, color, 8);
    }

    for (size_t i = 0; i < n; i++) free(children[i]);
    free(children);
    free(child_counts);
    free(parent_seen);
    free(parent_order);
    free(index_colors);
}

char* graph_to_json(const Graph* graph) {
    const Page* pages = graph->pages;
    size_t n = graph->count;
    if (n == 0) {
        char* empty = xstrdup("{\"root\":\"\",\"nodes\":[],\"links\":[],\"legendIndexNodes\":[]}");
        return empty;
    }

    JsonLink* raw_links = NULL;
    size_t raw_link_count = 0;
    size_t raw_link_cap = 0;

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

                if (json_link_exists(raw_links, raw_link_count, source, dest, field->name)) continue;
                if (raw_link_count == raw_link_cap) {
                    raw_link_cap = raw_link_cap ? raw_link_cap * 2 : 64;
                    raw_links = xrealloc(raw_links, raw_link_cap * sizeof(JsonLink));
                }
                raw_links[raw_link_count].source = source;
                raw_links[raw_link_count].target = dest;
                raw_links[raw_link_count].type = field->name;
                raw_link_count++;
            }
        }
    }

    JsonLinkGroup* groups = NULL;
    size_t group_count = 0;
    size_t group_cap = 0;
    for (size_t e = 0; e < raw_link_count; e++) {
        size_t source = raw_links[e].source;
        size_t target = raw_links[e].target;
        JsonLinkGroup* group = NULL;
        for (size_t g = 0; g < group_count; g++) {
            if (groups[g].source == source && groups[g].target == target) {
                group = &groups[g];
                break;
            }
        }
        if (!group) {
            if (group_count == group_cap) {
                group_cap = group_cap ? group_cap * 2 : 64;
                groups = xrealloc(groups, group_cap * sizeof(JsonLinkGroup));
            }
            group = &groups[group_count++];
            group->source = source;
            group->target = target;
            group->types = NULL;
            group->types_count = 0;
            group->types_cap = 0;
        }
        group_add_type(group, raw_links[e].type);
    }
    free(raw_links);

    size_t root_idx = 0;
    bool root_found = false;
    for (size_t i = 0; i < n; i++) {
        bool is_root_url = pages[i].url && strcmp(pages[i].url, "/") == 0;
        bool is_root_id = strcmp(pages[i].id, "root") == 0;
        if (!root_found && (is_root_url || is_root_id)) {
            root_idx = i;
            root_found = true;
        }
    }
    if (!root_found) root_idx = 0;

    unsigned char* neighbors = xmalloc(n * n);
    memset(neighbors, 0, n * n);
    unsigned char* index_children = xmalloc(n * n);
    memset(index_children, 0, n * n);
    unsigned char* is_index_target = xmalloc(n);
    memset(is_index_target, 0, n);
    unsigned char* categories_index = xmalloc(n);
    memset(categories_index, 0, n);
    size_t** index_targets = xmalloc(n * sizeof(size_t*));
    memset(index_targets, 0, n * sizeof(size_t*));
    size_t* index_target_counts = xmalloc(n * sizeof(size_t));
    memset(index_target_counts, 0, n * sizeof(size_t));
    size_t* index_target_caps = xmalloc(n * sizeof(size_t));
    memset(index_target_caps, 0, n * sizeof(size_t));

    for (size_t g = 0; g < group_count; g++) {
        const JsonLinkGroup* group = &groups[g];
        size_t source = group->source;
        size_t target = group->target;
        neighbors[source * n + target] = 1;
        neighbors[target * n + source] = 1;

        if (group_has_type(group, "indexes")) {
            index_children[target * n + source] = 1;
            is_index_target[target] = 1;
            size_t count = index_target_counts[source];
            if (count == index_target_caps[source]) {
                index_target_caps[source] = index_target_caps[source] ? index_target_caps[source] * 2 : 4;
                index_targets[source] =
                    xrealloc(index_targets[source], index_target_caps[source] * sizeof(size_t));
            }
            index_targets[source][count] = target;
            index_target_counts[source] = count + 1;
        }
        if (group_has_type(group, "categories") && strcmp(pages[target].id, "index") == 0) {
            categories_index[source] = 1;
        }
    }

    size_t* degree = xmalloc(n * sizeof(size_t));
    for (size_t i = 0; i < n; i++) {
        size_t count = 0;
        for (size_t j = 0; j < n; j++) {
            if (neighbors[i * n + j]) count++;
        }
        degree[i] = count;
    }

    int* depth = xmalloc(n * sizeof(int));
    for (size_t i = 0; i < n; i++) depth[i] = -1;
    size_t* queue = xmalloc(n * sizeof(size_t));
    size_t head = 0;
    size_t tail = 0;
    depth[root_idx] = 0;
    queue[tail++] = root_idx;
    while (head < tail) {
        size_t current = queue[head++];
        for (size_t j = 0; j < n; j++) {
            if (neighbors[current * n + j] && depth[j] < 0) {
                depth[j] = depth[current] + 1;
                queue[tail++] = j;
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (depth[i] < 0) depth[i] = 1;
    }

    size_t* descendant_count = xmalloc(n * sizeof(size_t));
    unsigned char* visited = xmalloc(n);
    for (size_t i = 0; i < n; i++) {
        memset(visited, 0, n);
        visited[i] = 1;
        tail = 0;
        for (size_t j = 0; j < n; j++) {
            if (index_children[i * n + j] && !visited[j]) {
                visited[j] = 1;
                queue[tail++] = j;
            }
        }
        size_t count = 0;
        head = 0;
        while (head < tail) {
            size_t current = queue[head++];
            count++;
            for (size_t j = 0; j < n; j++) {
                if (index_children[current * n + j] && !visited[j]) {
                    visited[j] = 1;
                    queue[tail++] = j;
                }
            }
        }
        descendant_count[i] = count;
    }
    free(visited);
    free(queue);

    unsigned char* legend_node = xmalloc(n);
    for (size_t i = 0; i < n; i++) {
        legend_node[i] = (unsigned char)(
            i == root_idx || strcmp(pages[i].id, "root") == 0 || categories_index[i]
        );
    }

    size_t* index_nodes = xmalloc(n * sizeof(size_t));
    size_t index_count = 0;
    for (size_t i = 0; i < n; i++) {
        if (is_index_target[i]) index_nodes[index_count++] = i;
    }
    for (size_t i = 1; i < index_count; i++) {
        size_t key = index_nodes[i];
        size_t j = i;
        while (j > 0 && compare_index_nodes(pages, depth, index_nodes[j - 1], key) > 0) {
            index_nodes[j] = index_nodes[j - 1];
            j--;
        }
        index_nodes[j] = key;
    }

    size_t* legend_nodes = xmalloc(n * sizeof(size_t));
    size_t legend_count = 0;
    for (size_t k = 0; k < index_count; k++) {
        size_t idx = index_nodes[k];
        if (legend_node[idx]) legend_nodes[legend_count++] = idx;
    }

    char* colors = xmalloc(n * 8);
    memset(colors, 0, n * 8);
    compute_node_colors(
        pages, n, root_idx, depth, index_nodes, index_count,
        (const size_t**)index_targets, index_target_counts, legend_node,
        colors
    );

    double* xs = xmalloc(n * sizeof(double));
    double* ys = xmalloc(n * sizeof(double));
    compute_layout(n, root_idx, depth, groups, group_count, xs, ys);

    JsonBuf b = {0};
    json_buf_append(&b, "{\"root\":");
    json_append_string(&b, pages[root_idx].id);
    json_buf_append(&b, ",\"nodes\":[");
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

        char number[64];
        snprintf(number, sizeof(number), ",\"depth\":%d", depth[i]);
        json_buf_append(&b, number);
        snprintf(number, sizeof(number), ",\"degree\":%zu", degree[i]);
        json_buf_append(&b, number);
        snprintf(number, sizeof(number), ",\"descendantCount\":%zu", descendant_count[i]);
        json_buf_append(&b, number);
        double radius = 3.5 + sqrt((double)(degree[i] + descendant_count[i])) * 0.5;
        snprintf(number, sizeof(number), ",\"radius\":%.2f", radius);
        json_buf_append(&b, number);
        snprintf(number, sizeof(number), ",\"x\":%.3f", xs[i]);
        json_buf_append(&b, number);
        snprintf(number, sizeof(number), ",\"y\":%.3f", ys[i]);
        json_buf_append(&b, number);
        json_buf_append(&b, ",\"color\":");
        json_append_string(&b, colors + i * 8);
        json_buf_append(&b, "}");
    }
    json_buf_append(&b, "],\"links\":[");
    for (size_t g = 0; g < group_count; g++) {
        if (g > 0) json_buf_append(&b, ",");
        json_buf_append(&b, "{\"source\":");
        json_append_string(&b, pages[groups[g].source].id);
        json_buf_append(&b, ",\"target\":");
        json_append_string(&b, pages[groups[g].target].id);
        json_buf_append(&b, ",\"types\":[");
        for (size_t t = 0; t < groups[g].types_count; t++) {
            if (t > 0) json_buf_append(&b, ",");
            json_append_string(&b, groups[g].types[t]);
        }
        json_buf_append(&b, "]}");
    }
    json_buf_append(&b, "],\"legendIndexNodes\":[");
    for (size_t k = 0; k < legend_count; k++) {
        if (k > 0) json_buf_append(&b, ",");
        json_append_string(&b, pages[legend_nodes[k]].id);
    }
    json_buf_append(&b, "]}");

    free(xs);
    free(ys);
    free(colors);
    free(legend_nodes);
    free(index_nodes);
    free(legend_node);
    free(descendant_count);
    free(depth);
    free(degree);
    for (size_t i = 0; i < n; i++) free(index_targets[i]);
    free(index_target_caps);
    free(index_target_counts);
    free(index_targets);
    free(categories_index);
    free(is_index_target);
    free(index_children);
    free(neighbors);
    free_json_link_groups(groups, group_count);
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
    // edges from each node's indexes field regardless of file folder, and
    // reverse category/domain links so node pages can traverse both ways.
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

    for (size_t i = 0; i < rels.count; i++) {
        Page* node = &pages[i];
        bool node_is_category = page_has_category(node, "category");
        bool node_is_domain = page_has_category(node, "domain");
        bool node_is_genre = page_has_category(node, "genre");
        for (size_t f = 0; f < node->fields_count; f++) {
            const FrontmatterField* field = &node->fields[f];
            bool is_categories = strcmp(field->name, "categories") == 0;
            bool is_domains = strcmp(field->name, "domains") == 0;
            bool is_genres = strcmp(field->name, "genres") == 0;
            if (!is_categories && !is_domains && !is_genres) continue;
            for (size_t k = 0; k < field->values_count; k++) {
                const Page* target = graph_find_page_by_id(pages, rels.count, field->values[k]);
                if (!target) continue;
                size_t target_index = (size_t)(target - pages);
                if (target_index == i) continue;
                Page* target_page = &pages[target_index];
                if (is_categories && node_is_category && page_has_category(target_page, "category")) {
                    refs_add_unique(&target_page->subcategories, &target_page->subcategories_count,
                                    &target_page->subcategories_cap, i);
                } else if (is_domains && node_is_domain && page_has_category(target_page, "domain")) {
                    refs_add_unique(&target_page->subdomains, &target_page->subdomains_count,
                                    &target_page->subdomains_cap, i);
                } else if (is_genres && node_is_genre && page_has_category(target_page, "genre")) {
                    refs_add_unique(&target_page->subgenres, &target_page->subgenres_count,
                                    &target_page->subgenres_cap, i);
                }
            }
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
        free(p->subcategories);
        free(p->subdomains);
        free(p->subgenres);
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
