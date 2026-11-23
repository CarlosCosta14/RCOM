# download — minimal FTP client (RCOM Lab 2, Part 1)
#
# Usage:
#   make          build ./download
#   make clean    remove build artifacts

CC      = gcc
# -std=c99 keeps us portable; _DEFAULT_SOURCE exposes POSIX/BSD functions
# (gethostbyname, strncasecmp, ...) that strict C99 hides.
CFLAGS  = -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -g -Iinclude
# -MMD -MP: generate .d files so that editing a header rebuilds the .c files that include it
DEPFLAGS = -MMD -MP

TARGET  = download
SRC     = $(wildcard src/*.c)
OBJ     = $(SRC:src/%.c=build/%.o)
DEP     = $(OBJ:.o=.d)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

build/%.o: src/%.c | build
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

build:
	mkdir -p build

clean:
	rm -rf build $(TARGET)

-include $(DEP)
