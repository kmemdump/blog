.PHONY: nob build site serve clean deploy

dependencies:
	git submodule update --init --remote
	git -C notes sparse-checkout set --no-cone '/public/'

nob: nob.c nob.h
	mkdir -p build && \
	cc -std=c99 -Wall -Wextra -o build/nob nob.c

build: nob
	./build/nob

site: dependencies build
	rm -rf build/dist && \
	set -a && \
	if [ -f .env ]; then . ./.env; fi && \
	set +a && \
	./build/blog-builder

serve: site
	wrangler pages dev build/dist --live-reload

deploy: site
	wrangler pages deploy build/dist --project-name blog

clean:
	rm -rf build
