#ifndef GRAPH_H
#define GRAPH_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char* name;
    char** values;
    size_t values_count;
    size_t values_cap;
} FrontmatterField;

typedef struct {
    char* rel;             // source path relative to the public directory
    char* id;              // frontmatter identifier (node identity), or filename stem
    char* title;           // inner HTML of the first <h1>
    char* content;         // raw markdown file
    char* body;            // content with YAML frontmatter stripped
    char* html;            // rendered markdown
    char* last_changed_iso;
    char* created_iso;
    char* out_dir;
    char* out_file;
    char* url;
    int parent_node_index;  // first resolved indexes target, -1 if none
    size_t* children;       // indices into graph->pages
    size_t children_count;
    size_t children_cap;
    size_t* subcategories;  // pages whose categories include this node
    size_t subcategories_count;
    size_t subcategories_cap;
    size_t* subdomains;     // pages whose domains include this node
    size_t subdomains_count;
    size_t subdomains_cap;
    size_t* subgenres;      // pages whose genres include this node
    size_t subgenres_count;
    size_t subgenres_cap;
    FrontmatterField* fields;  // non-identity frontmatter fields, in source order
    size_t fields_count;
    size_t fields_cap;
} Page;

typedef struct {
    Page* pages;
    size_t count;
} Graph;

// Flattens all Markdown files under public_dir into a graph of pages keyed by
// frontmatter identifier, then builds children relations from each node's indexes
// and reverse subcategory/subdomain/subgenre relations from categories/domains/genres.
bool graph_load(Graph* graph, const char* public_dir);
void graph_free(Graph* graph);

const Page* graph_find_page_by_id(const Page* pages, size_t n, const char* id);
const FrontmatterField* page_find_field(const Page* page, const char* name);
void graph_sort_children(Graph* graph);
char* graph_to_json(const Graph* graph);

#endif
