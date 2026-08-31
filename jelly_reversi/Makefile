# Jelly Reversi (젤리버시) - Raylib static build (MinGW)
# Usage (from jelly_reversi/):
#   make
#   make size

RAYLIB_SRC ?= third_party/raylib/src
CC = gcc
WINDRES ?= windres
CFLAGS = -O2 -std=c99 -Wall -Wextra -DPLATFORM_DESKTOP -I$(RAYLIB_SRC) -Isrc
LDFLAGS = -Lbuild -lraylib -lopengl32 -lgdi32 -lwinmm -lshell32 -s
LDFLAGS_GUI = -mwindows $(LDFLAGS)

SRCS = src/main.c src/game.c src/audio.c src/window_icon.c src/tutorial_font.c
OBJS = $(SRCS:src/%.c=build/%.o) build/app_icon.o

.PHONY: all clean size raylib run icon

all: build/jelly_reversi.exe size

build:
	mkdir -p build

build/%.o: src/%.c src/game.h src/tutorial_font.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/libraylib.a: | build
	$(MAKE) -C $(RAYLIB_SRC) PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC CC=$(CC)
	cp $(RAYLIB_SRC)/libraylib.a build/libraylib.a

build/app_icon.ico: src/window_icon.c build/libraylib.a | build
	$(CC) $(CFLAGS) -DICON_GEN_MAIN -c src/window_icon.c -o build/window_icon_gen.o
	$(CC) -o build/gen_icon.exe build/window_icon_gen.o $(LDFLAGS)
	./build/gen_icon.exe build/app_icon.ico

build/app_icon.o: src/app_icon.rc build/app_icon.ico
	$(WINDRES) src/app_icon.rc -o build/app_icon.o

build/jelly_reversi.exe: $(OBJS) build/libraylib.a
	$(CC) -o $@ $(OBJS) $(LDFLAGS_GUI)

size: build/jelly_reversi.exe
	@echo ==== EXE SIZE ====
	@ls -la build/jelly_reversi.exe
	@python -c "import os; n=os.path.getsize('build/jelly_reversi.exe'); print(n,'bytes'); print('OK under 1.44MB' if n<=1474560 else 'OVER LIMIT')"

run: build/jelly_reversi.exe
	./build/jelly_reversi.exe

icon: build/app_icon.ico

clean:
	rm -rf build
	-$(MAKE) -C $(RAYLIB_SRC) clean
