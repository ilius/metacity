NULL =

SUBDIRS = \
	data \
	dialog \
	libmetacity \
	theme-viewer \
	doc \
	src \
	po \
	$(NULL)

EXTRA_DIST = \
	AUTHORS \
	COPYING \
	HACKING \
	README.md \
	rationales.txt \
	$(NULL)

MAINTAINERCLEANFILES = \
	$(GITIGNORE_MAINTAINERCLEANFILES_TOPLEVEL) \
	$(GITIGNORE_MAINTAINERCLEANFILES_MAKEFILE_IN) \
	$(GITIGNORE_MAINTAINERCLEANFILES_M4_LIBTOOL) \
	$(GITIGNORE_MAINTAINERCLEANFILES_M4_GETTEXT) \
	`find "$(srcdir)/m4" -type f -name "*.m4" -print` \
	$(srcdir)/ABOUT-NLS \
	$(srcdir)/INSTALL \
	$(srcdir)/config.h.in~ \
	$(srcdir)/configure \
	$(srcdir)/po/Makefile.in.in \
	$(srcdir)/po/Makevars.template \
	$(srcdir)/po/Rules-quot \
	$(srcdir)/po/boldquot.sed \
	$(srcdir)/po/en@boldquot.header \
	$(srcdir)/po/en@quot.header \
	$(srcdir)/po/metacity.pot \
	$(srcdir)/po/insert-header.sin \
	$(srcdir)/po/quot.sed \
	$(srcdir)/po/remove-potcdate.sin \
	$(srcdir)/po/stamp-po \
	$(NULL)

GITIGNOREFILES = $(PACKAGE)-\*.tar.{gz,bz2,xz}

# Build a self-contained, relocatable copy of metacity in ./portable.
# The resulting directory can be moved or copied anywhere and run in place:
#
#   make portable
#   cp -a portable /somewhere/else
#   /somewhere/else/portable/metacity
#
.PHONY: portable clean-portable

portable:
	$(MAKE) $(AM_MAKEFLAGS) -C libmetacity libmetacity-portable.la
	$(MAKE) $(AM_MAKEFLAGS) -C src metacity-portable
	$(MAKE) $(AM_MAKEFLAGS) -C dialog metacity-dialog
	$(MKDIR_P) $(top_builddir)/portable/share/glib-2.0/schemas
	cp $(top_builddir)/src/metacity-portable $(top_builddir)/portable/metacity
	cp $(top_builddir)/dialog/metacity-dialog $(top_builddir)/portable/metacity-dialog
	$(GLIB_COMPILE_SCHEMAS) --targetdir=$(top_builddir)/portable/share/glib-2.0/schemas \
		$(srcdir)/data/schemas
	@echo ""
	@echo "Portable metacity is ready in $(top_builddir)/portable"
	@echo "Run it with: $(top_builddir)/portable/metacity"

clean-portable:
	rm -rf $(top_builddir)/portable

-include $(top_srcdir)/git.mk
