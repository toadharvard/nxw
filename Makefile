PREFIX ?= $(HOME)/.local
BINDIR ?= $(PREFIX)/bin
LIBEXECDIR ?= $(PREFIX)/libexec

CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
MTP_CFLAGS := $(shell pkg-config --cflags libmtp 2>/dev/null)
MTP_LIBS := $(shell pkg-config --libs libmtp 2>/dev/null)
MTP_LIBDIR := $(shell pkg-config --variable=libdir libmtp 2>/dev/null)

ifeq ($(MTP_LIBS),)
  MTP_LIBS := -lmtp
endif

COMMA := ,
RPATH_FLAG := $(if $(MTP_LIBDIR),-Wl$(COMMA)-rpath$(COMMA)$(MTP_LIBDIR),)

.PHONY: all clean install uninstall install-skill test

all: build/nxw-mtp

build/nxw-mtp: src/nxw-mtp.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(MTP_CFLAGS) -o $@ $< $(MTP_LIBS) $(RPATH_FLAG)

install: all
	install -d $(BINDIR) $(LIBEXECDIR)
	install -m 755 bin/nxw $(BINDIR)/nxw
	install -m 755 build/nxw-mtp $(LIBEXECDIR)/nxw-mtp

uninstall:
	rm -f $(BINDIR)/nxw $(LIBEXECDIR)/nxw-mtp

install-skill:
	@for d in $(HOME)/.agents/skills $(HOME)/.claude/skills $(HOME)/.codex/skills; do \
	  if [ -d "$$d" ]; then \
	    rm -rf "$$d/switch"; \
	    ln -s "$(CURDIR)/skill/switch" "$$d/switch"; \
	    echo "Linked $$d/switch -> $(CURDIR)/skill/switch"; \
	  fi; \
	done

test: all
	python3 -m unittest discover -s tests -v

clean:
	rm -rf build
