CC      ?= gcc
CFLAGS  ?= -O3 -march=x86-64-v2 -Wall -Wextra
ifneq ($(shell uname -m),x86_64)
CFLAGS  := -O3 -Wall -Wextra
endif
CFLAGS  += -std=gnu11 -ffast-math -fno-finite-math-only -fopenmp
PREFIX  ?= /usr/local
SDL_C   = $(shell sdl2-config --cflags)
SDL_L   = $(shell sdl2-config --libs)
CORE    = build/course.o build/physics.o build/ai.o
GAME    = $(CORE) build/render.o build/figure.o build/draw.o build/audio.o build/main.o

skerry: $(GAME)
	$(CC) $(CFLAGS) -o $@ $^ $(SDL_L) -lm
build/%.o: src/%.c src/golf.h Makefile | build
	$(CC) $(CFLAGS) -DDATADIR='"$(PREFIX)/share/skerry"' $(if $(filter build/main.o build/audio.o,$@),$(SDL_C)) -c -o $@ $<
build:
	mkdir -p build
build/test: tests/test.c $(CORE)
	$(CC) $(CFLAGS) -o $@ $^ -lm
test: build/test
	./build/test
install: skerry
	install -Dm755 skerry $(DESTDIR)$(PREFIX)/bin/skerry
	install -Dm644 courses/skerry.course $(DESTDIR)$(PREFIX)/share/skerry/skerry.course
clean:
	rm -rf build skerry
.PHONY: test install clean
