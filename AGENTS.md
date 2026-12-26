## Worktrees

- Create every new worktree under `~/Repos/.worktrees/`, e.g.
  `git worktree add ~/Repos/.worktrees/public-knowledge-graph-website--<name> -b <branch> main`.
  Do not create worktrees as siblings of the main checkout.
- Copy the gitignored `.env` file from the main checkout into every new
  worktree (`cp ~/Repos/public-knowledge-graph/.env ~/Repos/.worktrees/public-knowledge-graph-website--<name>/.env`) so
  `make site`/`make serve` can pick up `DOMAIN`; it is not tracked, so a
  fresh worktree will not have it.

## Progress

- 2026-12-24: Blog content now comes from the `public/` directory of the `notes`
  submodule (submodule commit `ad1024e`, including `public/concepts/`). The submodule uses sparse checkout
  limited to `/public/` via `git -C notes sparse-checkout set --no-cone
  '/public/'`; the `Makefile` `submodules` target updates the submodule and
  applies that sparse checkout.
- `src/graph.c` recursively scans `notes/public` for `.md` files and flattens
  them into one graph independent of directory layout. Hidden and
  underscore-prefixed files/directories (e.g. `.assets`, `_template.md`) are
  not treated as pages. `public/root.md` defines the root page at `/`; every
  other page path is its route minus `.md` (`public/logs.md` -> `/logs/`,
  `public/logs/foo.md` -> `/logs/foo/`). Root page is required.
- Leading YAML frontmatter is parsed and stripped before md4c rendering.
  `identifier` (or legacy `id`) is the node identity (defaults to the filename
  stem); duplicate identities fail the build. Every other frontmatter field
  is kept in source order as a list of values. The graph is flat: a node's
  children are all pages anywhere under `public/` whose `indexes` array
  contains that node's identifier. Missing index targets fail the build.
- Every page uses the same `templates/page.html`: page title from the first
  `<h1>`, Created/Published ISO dates from git history on `public/<rel>` (first
  added with rename following, and last edit), rendered markdown body, a
  "Children" list of child pages sorted by created date descending then title,
  "Subcategories", "Subdomains", and "Subgenres" reverse lists of pages whose
  `categories`, `domains`, or `genres` fields reference this node (also sorted
  by created date descending then title), including only child and target nodes
  that have `category`, `domain`, or `genre` in their own `categories` fields
  respectively, and rendered directly under the Categories, Domains, and Genres
  fields; plus a list section for every non-empty
  frontmatter field except `identifier`/`id` (empty arrays are omitted
  entirely). Field values link to the target page resolved by identity; unresolved values render as
  plain text. All lists default to the date-less flex-wrapped compact view and
  have a right-aligned toggle to the detailed view with created dates. A small
  case-insensitive fuzzy search bar filters all lists in parallel by title.
  Light/dark theme follows `prefers-color-scheme` by default with a persisted
  manual toggle in the navbar. Shared `templates/navbar.html` is injected as
  `{{navbar}}`.
- The navbar links to an alternate visualizer view at `/visualizer/`
  (`templates/graph.html`): a full-page canvas force-directed visualization of
  all typed/directed frontmatter field relations with a legend and a
  fuzzy title filter at the top of the legend that highlights matching nodes;
  the legend is collapsed by default to that search bar row and expands below
  it from the toggle. Supports pan, zoom, and rotation (Shift/right-drag, or
  touch pinch-zoom, twist-rotate, and two-finger pan). Clicking or tapping a
  node persistently highlights it and its edges/neighbors until another node
  is clicked or the highlighted node is clicked/tapped again to clear it;
  double-clicking or double-tapping a node opens its page.
  The build writes `build/dist/assets/graph.json` with nodes already carrying
  route data, BFS depth, unique degree, index-descendant count, radius,
  deterministic layout coordinates, and a single node color, plus grouped links
  and the legend index list. `assets/graph-view.js` is therefore UI-only:
  viewport fitting, canvas drawing, filtering, tooltips, legend rendering,
  theme selection, and pointer/touch interaction. Node colors are computed
  once at build time using the dark palette and reused in both themes. Node
  rendered radii scale with `view.scale` relative to the fitted view, and
  nodes receive a dark outline in both light and dark themes. The node-color
  contrast constant in `src/graph.c` mirrors the dark `--bg` value in
  `assets/style.css`.
- If a page body references `.assets/`, the sibling `.assets/` directory is
  copied next to that generated page so relative image links resolve.
- Relative Markdown links to other notes (e.g. `./other-note` or
  `./other-note.md`) are resolved against the current note's source path and
  rewritten to the target page's route, preserving fragments/queries. Links to
  non-note assets are left relative.
- `assets/` is copied to `build/dist/assets/` (`robots.txt` gets the configured
  `DOMAIN`); `sitemap.xml` includes every generated page. `build/` is
  gitignored and generated files are not committed.
- `Makefile` targets: `submodules` (submodule update + sparse checkout),
  `nob`, `build`, `site` (builds and regenerates `build/dist`), `serve` (`site`
  + `wrangler pages dev build/dist --live-reload`), `deploy` (`wrangler pages
  deploy build/dist --project-name public-knowledge-graph`), `clean`. Wrangler live-reloads
  browser pages when `build/dist` changes; it does not rerun `make site` on
  source edits.
