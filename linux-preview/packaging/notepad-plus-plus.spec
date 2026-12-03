# ALT p11 x86_64 package of the Notepad++ Linux preview, repackaged from the
# verified portable tarball of an exact clean git revision - no rebuild here:
# the payload bytes are the proven ones. Version mapping differs from the
# tarball naming on purpose: the tarball keeps the whole git describe string
# (v8.9.9.1-137-g3799727f2), while RPM splits it - Version is the upstream
# numeric base and Release carries the commit count monotonically
# (alt1.136 < alt1.137 by rpmvercmp), so rpm -U upgrades along the line.
%define debug_package %{nil}
# No debuginfo subpackage: the payload is the verified portable build as-is.
%define __find_debuginfo_files %nil
%define _use_internal_dependency_generator 1
%define __brp_check_none 1
%define __brp_strip_none 1
%define _unpackaged_files_terminate_build 0
# The /usr/bin symlink is skipped by the requires scan on purpose: rpm resolves
# relative symlinks only inside their own subtree, and nothing is lost - the real
# binary is scanned at its own path, where $ORIGIN finds the private libs and
# every genuine system dependency is captured.
%add_findreq_skiplist /usr/bin/notepad-plus-plus

# Payload layout: private binaries and engines live in /usr/lib64/notepad-plus-plus
# and resolve each other through their own $ORIGIN rpath - the installed editor
# never references the source or build tree. System-level dependencies (Qt6
# including PrintSupport, Qt5Compat, glib/gio, X11) are provided by the
# distribution and captured by the automatic dependency generator.

Name: notepad-plus-plus
Version: @UPSTREAM@
Release: alt1.@COUNT@
Summary: Free source code editor - Linux preview (Notepad++ port)
License: GPL-2.0-or-later
Group: Editors
URL: https://notepad-plus-plus.org
Source0: @TARBALLNAME@

%description
Notepad++ Linux preview: the native Qt/Scintilla port of the Notepad++
editor - tabbed editing, session recovery of unsaved drafts, encodings,
search/replace, XML Tools pilot - packaged for ALT p11 from the verified
portable build of an exact git revision.

%prep
# The portable tarball is the payload itself; its top-level directory is
# moved into place by %install verbatim.

%build
# Nothing to compile: the portable build is already verified end to end.

%install
mkdir -p %buildroot
cd %buildroot
mkdir -p usr/bin usr/lib64 usr/share/applications usr/share/icons/hicolor/256x256/apps \
    usr/share/mime/packages usr/share/doc/%name
tar -xJf %SOURCE0
inner=$(echo notepad-plus-plus-linux-x86_64-*)
# Private payload under the ALT libdir convention.
mkdir -p usr/lib64/%name
cp -a "$inner"/lib/notepad-plus-plus/. usr/lib64/%name/
ln -sfn ../lib64/%name/npp-linux-preview usr/bin/notepad-plus-plus
cp -a "$inner"/share/applications/notepad-plus-plus.desktop usr/share/applications/
cp -a "$inner"/share/icons/hicolor/256x256/apps/notepad-plus-plus.png usr/share/icons/hicolor/256x256/apps/
cp -a "$inner"/share/mime/packages/notepad-plus-plus.xml usr/share/mime/packages/
cp -a "$inner"/share/doc/notepad-plus-plus/. usr/share/doc/%name/
rm -rf "$inner"

%files
/usr/bin/notepad-plus-plus
/usr/lib64/%name
/usr/share/applications/notepad-plus-plus.desktop
/usr/share/icons/hicolor/256x256/apps/notepad-plus-plus.png
/usr/share/mime/packages/notepad-plus-plus.xml
/usr/share/doc/%name

%changelog
* Thu Dec 03 2026 Notepad++ Linux preview <noreply@localhost> @UPSTREAM@-alt1.@COUNT@
- Repackaged the verified portable build @REVISION@.
