CC ?= cc
VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
CPPFLAGS ?=
LDFLAGS ?=
PREFIX ?= /usr/local
INSTALL_DIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man
MAN1_DIR ?= $(MANDIR)/man1
MANPAGE := docs/git-snaptree.1

BIN_DIR := bin
BUILD_DIR := build
TARGET := $(BIN_DIR)/git-snaptree

SRCS := src/main.c src/cli.c src/snaptree.c src/util.c src/git.c src/state.c
HEADERS := src/cli.h src/util.h src/git.h src/state.h
OBJS := $(SRCS:src/%.c=$(BUILD_DIR)/%.o)

VERSION_DEF := -DSNAPTREE_VERSION=\"$(VERSION)\"

UNITY_DIR := vendor/unity
UNITY_SRC := $(UNITY_DIR)/unity.c
UNITY_OBJ := $(BUILD_DIR)/unity.o

UNITY_CFLAGS := -std=c11 -O0 -g -Wall -Wextra -I$(UNITY_DIR)
TEST_CFLAGS := -std=c11 -O0 -g -Wall -Wextra -Wpedantic -Werror -I$(UNITY_DIR)
TEST_LIB_SRCS := src/cli.c src/util.c src/git.c src/state.c
TEST_SRCS := $(wildcard tests/test_*.c)
TEST_BINS := $(TEST_SRCS:tests/%.c=$(BUILD_DIR)/%)

.PHONY: all clean test unit-test smoke-test install uninstall

all: $(TARGET)

$(BIN_DIR) $(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/%.o: src/%.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(VERSION_DEF) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS) | $(BIN_DIR)
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(UNITY_OBJ): $(UNITY_SRC) | $(BUILD_DIR)
	$(CC) $(UNITY_CFLAGS) -c $< -o $@

$(BUILD_DIR)/test_%: tests/test_%.c $(TEST_LIB_SRCS) $(HEADERS) $(UNITY_OBJ) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(VERSION_DEF) $(TEST_CFLAGS) $< $(TEST_LIB_SRCS) $(UNITY_OBJ) -o $@

unit-test: $(TEST_BINS)
	@status=0; \
	for t in $(TEST_BINS); do \
		printf '=== %s ===\n' "$$t"; \
		"$$t" || status=1; \
	done; \
	exit $$status

smoke-test: $(TARGET)
	sh ./tests/smoke.sh

test: unit-test smoke-test

install: $(TARGET)
	mkdir -p "$(DESTDIR)$(INSTALL_DIR)" "$(DESTDIR)$(MAN1_DIR)"
	install -m 755 "$(TARGET)" "$(DESTDIR)$(INSTALL_DIR)/git-snaptree"
	install -m 644 "$(MANPAGE)" "$(DESTDIR)$(MAN1_DIR)/git-snaptree.1"

uninstall:
	rm -f "$(DESTDIR)$(INSTALL_DIR)/git-snaptree" "$(DESTDIR)$(MAN1_DIR)/git-snaptree.1"

clean:
	rm -rf "$(BUILD_DIR)" "$(BIN_DIR)"
