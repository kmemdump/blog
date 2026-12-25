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
  '/public/'`; the `Makefile` `dependencies` target updates the submodule and
  applies that sparse checkout.
- `src/main.c` recursively scans `notes/public` for `.md` files. Hidden and
  underscore-prefixed files/directories (e.g. `.assets`, `_template.md`) are
  not treated as pages. `public/root.md` defines the root page at `/`; every
  other page path is its route minus `.md` (`public/logs.md` -> `/logs/`,
  `public/logs/foo.md` -> `/logs/foo/`). Root page is required.
- Leading YAML frontmatter is parsed for `self:`, `parent:` and `neighbors:`
  and stripped before md4c rendering. `self` (the node name) defaults to the
  filename stem; `parent` defaults to the directory basename (or `root` at top
  level). Parent links form the knowledge-graph tree used for children lists;
  missing or duplicate `self` values fail the build. `neighbors` values are
  expected to already use the normalized lowercase-hyphen node-name form.
- Every page uses the same `templates/page.html`: page title from the first
  `<h1>`, Created/Published ISO dates from git history on `public/<rel>` (first
  added with rename following, and last edit), rendered markdown body, a back
  link to the parent when present, a "Children" list of child pages sorted by
  created date descending then title, and a "Neighbors" list linking to the
  pages named in this page's `neighbors` frontmatter array. Lists use the old
  index-page `.entry-list` markup. Shared `templates/navbar.html` is injected
  as `{{navbar}}`.
- If a page body references `.assets/`, the sibling `.assets/` directory is
  copied next to that generated page so relative image links resolve.
- Relative Markdown links to other notes (e.g. `./other-note` or
  `./other-note.md`) are resolved against the current note's source path and
  rewritten to the target page's route, preserving fragments/queries. Links to
  non-note assets are left relative.
- `assets/` is copied to `build/dist/assets/` (`robots.txt` gets the configured
  `DOMAIN`); `sitemap.xml` includes every generated page. `build/` is
  gitignored and generated files are not committed.
- `Makefile` targets: `dependencies` (submodule update + sparse checkout),
  `nob`, `build`, `site` (builds and regenerates `build/dist`), `serve` (`site`
  + `wrangler pages dev build/dist --live-reload`), `deploy` (`wrangler pages
  deploy build/dist --project-name public-knowledge-graph`), `clean`. Wrangler live-reloads
  browser pages when `build/dist` changes; it does not rerun `make site` on
  source edits.
