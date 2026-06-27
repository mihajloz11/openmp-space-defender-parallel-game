# OpenMP Space Defender Parallel Game

Small SDL2 arcade game in C for a multiprocessor programming assignment. Each part of the game runs in its own OpenMP thread: rendering and input, the player, and one thread per asteroid.

## Project structure

- `space_defender.c` - game logic, SDL rendering, OpenMP thread coordination, and shared-state locking.
- `docs/space-defender-report.pdf` - original project report.
- `.vscode/tasks.json` - VS Code build task that calls `make`.

## Requirements

- GCC with OpenMP support.
- SDL2 and SDL2_ttf development packages.
- `pkg-config`.

On Debian/Ubuntu:

```sh
sudo apt install build-essential pkg-config libsdl2-dev libsdl2-ttf-dev
```

## Build

```sh
make
```

## Run

```sh
./space_defender 4 10
```

Arguments:

- `4` - number of asteroids.
- `10` - target score needed to win.

Controls:

- Move left: `A` or left arrow.
- Move right: `D` or right arrow.
- Fire: `W` or space.
- Exit: `Esc`.

## How it is parallelized

- Thread 0 handles SDL render/input.
- Thread 1 updates the player and bullets.
- Threads 2..N update individual asteroids.
- `omp_lock_t` protects shared game state during updates and collision checks.
