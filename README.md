# Jelly Reversi (젤리버시)

Othello + merge turn-based jelly RPG for the [1.44MB contest](https://2pgarcade.com/contest-144mb.html).

## Build (Windows / MinGW)

1. MinGW-w64 `gcc` on PATH (WinLibs OK).
2. Raylib 5.5 under `third_party/raylib`:

```bat
git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git third_party/raylib
```

3. Build:

```bat
build.bat
```

Or `mingw32-make` if Make is configured.

Output: `build/jelly_reversi.exe` — see `SIZE.txt` for last measured size.

## Controls

- Title / Result: click or Enter/Space
- Game: click legal board cell to place
- Click enemy jelly to set focus target
- AI plays automatically after your move

## Scope (week 1 prototype)

- Othello rules, legal highlight, pass / board end
- Direction summon + lane merge (8 dirs)
- Auto battle 1 round / turn, symmetric wipe win/lose
- Simple AI heuristic
- Procedural teal/pink graphics (no external PNG)
