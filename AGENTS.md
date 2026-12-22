## Worktrees

- Create every new worktree under `~/Repos/.worktrees/`, e.g.
  `git worktree add ~/Repos/.worktrees/blog-<name> -b <branch> main`.
  Do not create worktrees as siblings of the main checkout.
- Copy the gitignored `.env` file from the main checkout into every new
  worktree (`cp ~/Repos/blog/.env ~/Repos/.worktrees/blog-<name>/.env`) so
  `make site`/`make serve` can pick up `BLOG_DOMAIN`; it is not tracked, so a
  fresh worktree will not have it.

## Progress (blog-v2)

- 2026-11-12: Initialized submodule `notes` from `git@github.com:kmemdump/notes`
  (source entries in `notes/essays`).
- Implemented C site generator `src/main.c` (built via `nob.h`/`nob.c`)
  producing `index.html` and `/archive/{YYYY}/{MM}/{DD}/{title-slug}/index.html`
  for each essay markdown file.
- Entry pages show two ISO dates, both from the submodule's git history: Created
  (first, above) and Published. Created is the oldest commit that added the
  file, following renames (`git -C notes log --follow --diff-filter=A
  --format=%aI -- essays/<file>`, last line) and sets the `{YYYY}/{MM}/{DD}` in
  the entry URL. Published is the file's last edit (`git -C notes log -1
  --format=%aI -- essays/<file>`). The index still shows and sorts by the
  published date.
- Tags: deterministic intersection of normalized tokens from markdown content
  and `assets/tags` (lowercased `[A-Za-z0-9]+` tokens, deduped and sorted).
- Entry pages render markdown with `zero-md` v3, loaded from the jsDelivr CDN
  (approved by the user): `<zero-md
  src="/archive/{YYYY}/{MM}/{DD}/{slug}/index.md">`. The generator writes each
  essay's markdown as `index.md` next to its `index.html`. The custom renderer
  `assets/entry.js` was removed. Page styling is in `assets/style.css` (80ch
  content width, responsive); zero-md renders in a shadow DOM with its own
  GitHub theme, so page CSS does not reach the article body.
- Entry images: markdown references like `![alt](./assets/foo.jpeg)` resolve
  relative to the entry directory. When a source essay mentions `assets/`, the
  generator recursively copies `notes/essays/assets/` to
  `/archive/{YYYY}/{MM}/{DD}/{slug}/assets/` so the links stay valid.
- HTML is produced with the vendored `src/tinytemplate.{c,h}`
  (https://github.com/cozis/tinytemplate), compiled into `build/blog-builder` by
  `nob.c`. Page markup lives in `templates/index.html` and
  `templates/entry.html`; `src/main.c` only supplies values. tinytemplate
  quirks: it does not HTML-escape, so `main.c` escapes every value first;
  `{{name }}` with a space before `}}` fails to compile; `{% if x %}` is true
  only for non-zero numbers, never strings; it has no whitespace trimming, so
  loop markers sit inline with the markup.
- `Makefile` targets: `nob` (builds `build/nob`), `build/blog-builder`, `site`
  (wipes and regenerates `build/dist`), `serve` (`site` + `node
  scripts/serve.js`, serves `build/dist` on port 8080 by default, override with
  `PORT`), `clean` (removes `build/`).
- Site output goes to `build/dist` (`index.html`, `archive/`, and a copy of
  `assets/` without `tags`). `build/` is gitignored; generated files are not
  committed. The previously committed root `index.html` and `archive/` were
  deleted from the worktree.
- Each essay markdown file is rendered once with md4c during loading; titles
  are extracted from the first `<h1>` in that rendered HTML (empty when there is
  no top-level heading, no filename fallback). That title is used for index
  links and the entry page `<title>` element, but entry pages do not render any
  separate title in the body: `entry.html` just outputs the rendered markdown,
  whose `# Heading` is the only visible title.
- `/observations/` is generated from `notes/observations` with the same index
  and entry templates as essays. Observation entries live at
  `/observations/<slug>/` (no date in the route), and their back link points to
  the observations index. Both sections are included in `sitemap.xml`.
- `templates/navbar.html` holds the minimal sticky `.site-nav` with links to
  `index` (`/`) and `observations` (`/observations/`). `main.c` loads it once
  and supplies it as the pre-rendered `{{navbar}}` value to both `index.html`
  and `entry.html`.
