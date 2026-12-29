SUBDIRS = po

AUTOMAKE_OPTIONS =

pkgdatadir  = $(datadir)/@PACKAGE@

bin_PROGRAMS = wxcopy wxpaste wdwrite wdread getstyle setstyle convertfonts \
	seticons geticonset wmsetbg wmagnify wmgenmenu wmmenugen wmiv

bin_SCRIPTS = wmaker.inst wm-oldmenu2new wkdemenu.pl

EXTRA_DIST = wmaker.inst.in bughint wm-oldmenu2new wkdemenu.pl ext-input-observation-v1.xml

AM_CPPFLAGS = \
	 $(DFLAGS) -I$(top_srcdir)/WINGs -I$(top_builddir)/wrlib \
	@HEADER_SEARCH_PATH@ \
	-DETCDIR=\"sysconfdir\" -DDATADIR=\"pkgdatadir\"

liblist= @LIBRARY_SEARCH_PATH@ @INTLIBS@

wdwrite_LDADD = $(top_builddir)/WINGs/libWUtil.la $(liblist)

wdread_LDADD = $(top_builddir)/WINGs/libWUtil.la $(liblist)

wxcopy_LDADD = @XLFLAGS@ @XLIBS@

wxpaste_LDADD = @XLFLAGS@ @XLIBS@

getstyle_LDADD = $(top_builddir)/WINGs/libWUtil.la $(liblist)

getstyle_SOURCES = getstyle.c fontconv.c common.h

setstyle_LDADD = \
	$(top_builddir)/WINGs/libWUtil.la \
	@XLFLAGS@ @XLIBS@ $(liblist)

setstyle_SOURCES = setstyle.c fontconv.c common.h

convertfonts_LDADD = $(top_builddir)/WINGs/libWUtil.la $(liblist)

convertfonts_SOURCES = convertfonts.c fontconv.c common.h

seticons_LDADD= $(top_builddir)/WINGs/libWUtil.la $(liblist)

geticonset_LDADD= $(top_builddir)/WINGs/libWUtil.la $(liblist)

wmagnify_LDADD = \
	$(top_builddir)/WINGs/libWINGs.la \
	$(top_builddir)/WINGs/libWUtil.la \
	$(top_builddir)/wrlib/libwraster.la \
	@XLFLAGS@ @XLIBS@ @INTLIBS@ @LIBM@ @WAYLAND_LIBS@

wmagnify_CFLAGS = @WAYLAND_CFLAGS@

wmagnify_SOURCES = wmagnify.c

if USE_WAYLAND
wmagnify_SOURCES += wmagnify-wayland.c wmagnify-wayland.h

nodist_wmagnify_SOURCES = \
	ext-input-observation-v1-protocol.c ext-input-observation-v1-client-protocol.h \
	wlr-layer-shell-unstable-v1-protocol.c wlr-layer-shell-unstable-v1-client-protocol.h \
	wlr-screencopy-unstable-v1-protocol.c wlr-screencopy-unstable-v1-client-protocol.h \
	xdg-output-unstable-v1-protocol.c xdg-output-unstable-v1-client-protocol.h \
	xdg-shell-protocol.c

BUILT_SOURCES = $(nodist_wmagnify_SOURCES)
endif

ext-input-observation-v1-protocol.c: $(srcdir)/ext-input-observation-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) private-code $(srcdir)/ext-input-observation-v1.xml $@

ext-input-observation-v1-client-protocol.h: $(srcdir)/ext-input-observation-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) client-header $(srcdir)/ext-input-observation-v1.xml $@

wlr-layer-shell-unstable-v1-protocol.c: $(WLR_PROTOCOLS_DIR)/unstable/wlr-layer-shell-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) private-code $(WLR_PROTOCOLS_DIR)/unstable/wlr-layer-shell-unstable-v1.xml $@

wlr-layer-shell-unstable-v1-client-protocol.h: $(WLR_PROTOCOLS_DIR)/unstable/wlr-layer-shell-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) client-header $(WLR_PROTOCOLS_DIR)/unstable/wlr-layer-shell-unstable-v1.xml $@

wlr-screencopy-unstable-v1-protocol.c: $(WLR_PROTOCOLS_DIR)/unstable/wlr-screencopy-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) private-code $(WLR_PROTOCOLS_DIR)/unstable/wlr-screencopy-unstable-v1.xml $@

wlr-screencopy-unstable-v1-client-protocol.h: $(WLR_PROTOCOLS_DIR)/unstable/wlr-screencopy-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) client-header $(WLR_PROTOCOLS_DIR)/unstable/wlr-screencopy-unstable-v1.xml $@

xdg-output-unstable-v1-protocol.c: $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) private-code $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml $@

xdg-output-unstable-v1-client-protocol.h: $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) client-header $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml $@

xdg-shell-protocol.c: $(WAYLAND_PROTOCOLS_DIR)/stable/xdg-shell/xdg-shell.xml
	$(AM_V_GEN)$(WAYLAND_SCANNER) private-code $(WAYLAND_PROTOCOLS_DIR)/stable/xdg-shell/xdg-shell.xml $@

wmsetbg_LDADD = \
	$(top_builddir)/WINGs/libWINGs.la \
	$(top_builddir)/WINGs/libWUtil.la \
	$(top_builddir)/wrlib/libwraster.la \
	@XLFLAGS@ @LIBXINERAMA@ @XLIBS@ @INTLIBS@

wmgenmenu_LDADD = \
	$(top_builddir)/WINGs/libWUtil.la \
	@INTLIBS@

wmgenmenu_SOURCES = wmgenmenu.c wmgenmenu.h

wmmenugen_LDADD = \
	$(top_builddir)/WINGs/libWUtil.la \
	@INTLIBS@

wmmenugen_SOURCES = wmmenugen.c wmmenugen.h wmmenugen_misc.c \
	wmmenugen_parse_wmconfig.c \
	wmmenugen_parse_xdg.c

wmiv_CFLAGS = @PANGO_CFLAGS@ @PTHREAD_CFLAGS@

wmiv_LDADD = \
	$(top_builddir)/wrlib/libwraster.la \
	$(top_builddir)/WINGs/libWINGs.la \
	@XLFLAGS@ @XLIBS@ @GFXLIBS@ \
	@PANGO_LIBS@ @PTHREAD_LIBS@ @LIBEXIF@ \
	@LIBARCHIVE_LIBS@ @LIBM@ @LIBXRANDR@

wmiv_SOURCES = wmiv.c wmiv.h xdnd.c xdnd.h

CLEANFILES = wmaker.inst $(nodist_wmagnify_SOURCES)

wmaker.inst: $(srcdir)/wmaker.inst.in ./Makefile
	$(AM_V_GEN)sed -e "s|#pkgdatadir#|$(pkgdatadir)|" \
		-e "s|#sysconfdir#|$(sysconfdir)/WindowMaker|" \
		-e "s|#version#|$(VERSION)|" \
		-e "s|#bindir#|$(bindir)|" \
			$(srcdir)/wmaker.inst.in >wmaker.inst ; \
	chmod 755 wmaker.inst
