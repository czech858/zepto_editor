PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
SYSCONFDIR ?= /etc
APPDIR ?= $(PREFIX)/share/applications
DOCDIR ?= $(PREFIX)/share/doc/zepto
CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -pedantic -O2

all: zepto

zepto: zepto.c
	$(CC) $(CFLAGS) -o zepto zepto.c

install: zepto
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(SYSCONFDIR)/zepto $(DESTDIR)$(APPDIR) $(DESTDIR)$(DOCDIR)
	install -m 0755 zepto $(DESTDIR)$(BINDIR)/zepto
	install -m 0644 zepto.conf $(DESTDIR)$(SYSCONFDIR)/zepto/zepto.conf
	install -m 0644 packaging/linux/zepto.desktop $(DESTDIR)$(APPDIR)/zepto.desktop
	install -m 0644 README.md $(DESTDIR)$(DOCDIR)/README.md

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/zepto
	rm -f $(DESTDIR)$(APPDIR)/zepto.desktop
	rm -f $(DESTDIR)$(DOCDIR)/README.md

clean:
	rm -f zepto

.PHONY: all install uninstall clean
