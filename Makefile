.PHONY: submodules nob build site serve clean deploy

submodules:
	git submodule update --init --remote
	git -C notes sparse-checkout set --no-cone '/public/'

nob: nob.c nob.h
	mkdir -p build && \
	cc -std=c99 -Wall -Wextra -o build/nob nob.c

build: nob
	./build/nob

site: build
	rm -rf build/dist && \
	set -a && \
	if [ -f .env ]; then . ./.env; fi && \
	set +a && \
	./build/static-site-builder

serve: submodules site
	wrangler pages dev build/dist --live-reload

deploy: submodules site
	wrangler pages deploy build/dist --project-name public-knowledge-graph

clean:
	rm -rf build
