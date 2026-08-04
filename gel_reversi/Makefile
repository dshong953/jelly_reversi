# Gel Reversi (젤리버시) — Raylib static build (MinGW)
# Usage (from gel_reversi/):
#   make
#   make size

RAYLIB_SRC ?= third_party/raylib/src
CC = gcc
CFLAGS = -O2 -std=c99 -Wall -Wextra -DPLATFORM_DESKTOP -I$(RAYLIB_SRC) -Isrc
LDFLAGS = -Lbuild -lraylib -lopengl32 -lgdi32 -lwinmm

SRCS = src/main.c src/game.c
OBJS = $(SRCS:src/%.c=build/%.o)

.PHONY: all clean size raylib run

all: build/gel_reversi.exe size

build:
	mkdir -p build

build/%.o: src/%.c src/game.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/libraylib.a: | build
	$(MAKE) -C $(RAYLIB_SRC) PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC CC=$(CC)
	cp $(RAYLIB_SRC)/libraylib.a build/libraylib.a

build/gel_reversi.exe: $(OBJS) build/libraylib.a
	$(CC) -o $@ $(OBJS) $(LDFLAGS)

size: build/gel_reversi.exe
	@echo ==== EXE SIZE ====
	@ls -la build/gel_reversi.exe
	@python -c "import os; n=os.path.getsize('build/gel_reversi.exe'); print(n,'bytes'); print('OK under 1.44MB' if n<=1474560 else 'OVER LIMIT')"

run: build/gel_reversi.exe
	./build/gel_reversi.exe

clean:
	rm -rf build
	-$(MAKE) -C $(RAYLIB_SRC) clean
