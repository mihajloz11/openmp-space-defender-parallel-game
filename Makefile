CC ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -fopenmp
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 SDL2_ttf)
SDL_LIBS := $(shell pkg-config --libs sdl2 SDL2_ttf)

TARGET := space_defender

.PHONY: all run clean

all: $(TARGET)

$(TARGET): space_defender.c
	$(CC) $(CFLAGS) $(SDL_CFLAGS) $< -o $@ $(SDL_LIBS)

run: $(TARGET)
	./$(TARGET) 4 10

clean:
	rm -f $(TARGET) *.o
