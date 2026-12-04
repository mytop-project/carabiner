PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
SESSIONDIR ?= $(DATADIR)/wayland-sessions
PORTALDIR ?= $(DATADIR)/xdg-desktop-portal

.PHONY: install check
install:
	@case "$(BINDIR)" in /*) ;; *) echo 'BINDIR must be absolute for desktop launchers.' >&2; exit 1;; esac
	@case "$(DATADIR)" in /*) ;; *) echo 'DATADIR must be absolute for session assets.' >&2; exit 1;; esac
	@case "$(SESSIONDIR)" in /*) ;; *) echo 'SESSIONDIR must be absolute for display manager entries.' >&2; exit 1;; esac
	@case "$(PORTALDIR)" in /*) ;; *) echo 'PORTALDIR must be absolute for desktop portal settings.' >&2; exit 1;; esac
	install -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(DATADIR)/mytop-session" "$(DESTDIR)$(SESSIONDIR)" "$(DESTDIR)$(PORTALDIR)"
	install -m 644 mytop-portals.conf mytop-lxqt-portals.conf "$(DESTDIR)$(PORTALDIR)/"
	install -d "$(DESTDIR)$(DATADIR)/mytop-session/lxqt-managed-panel/autostart"
	install -m 644 lxqt-managed-panel/autostart/*.desktop "$(DESTDIR)$(DATADIR)/mytop-session/lxqt-managed-panel/autostart/"
	asset_path=$$(printf '%s' "$(DATADIR)/mytop-session" | sed 's/[&|]/\\&/g'); \
		sed "s|@MYTOP_SESSION_DATADIR@|$$asset_path|g" mytop-session > "$(DESTDIR)$(BINDIR)/mytop-session"
	chmod 755 "$(DESTDIR)$(BINDIR)/mytop-session"
	set -e; session_path=$$(printf '%s' "$(BINDIR)/mytop-session" | sed 's/[&|]/\\&/g'); \
	for session in mytop mytop-lxqt mytop-native mytop-native-lxqt; do \
		sed -e "s|@MYTOP_SESSION_EXEC@|$$session_path|g" "$$session.desktop" > "$(DESTDIR)$(SESSIONDIR)/$$session.desktop"; \
		chmod 644 "$(DESTDIR)$(SESSIONDIR)/$$session.desktop"; \
	done
	install -m 644 sway.conf waybar.json native-waybar.json style.css "$(DESTDIR)$(DATADIR)/mytop-session/"

check:
	@/bin/sh -n mytop-session || exit 1
