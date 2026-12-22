# GNU make wrapper around the Meson build system.

MESON ?= meson
NINJA ?= ninja
BUILDDIR ?= build
MESON_FLAGS ?=
DESTDIR ?=

.PHONY: all test install clean

all:
	@if [ ! -f "$(BUILDDIR)/build.ninja" ]; then \
		$(MESON) setup $(MESON_FLAGS) "$(BUILDDIR)"; \
	fi
	$(NINJA) -C "$(BUILDDIR)"

test: all
	$(MESON) test -C "$(BUILDDIR)" --print-errorlogs

install: all
	DESTDIR="$(DESTDIR)" $(MESON) install -C "$(BUILDDIR)"

clean:
	rm -rf "$(BUILDDIR)"
