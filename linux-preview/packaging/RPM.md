# RPM package for ALT p11 (x86_64)

The RPM is assembled **from the verified portable tarball** of an exact clean git
revision — the payload bytes are the proven ones, nothing is recompiled. The
portable publication contract (atomic no-clobber link, complete artifacts only)
is unchanged; the RPM is a separate single-file artifact under
`linux-preview/work/packages/rpm/`.

## Versioning (NEVRA) vs tarball naming

The tarball keeps the whole git describe string `v8.9.9.1-141-g071ec685f` in its
name. RPM splits it: `Version: 8.9.9.1` (upstream numeric base) and
`Release: alt1.141` — the commit count — so `rpmvercmp` orders releases along the
line (`alt1.139 < alt1.141`) and `rpm -U` is a genuine upgrade. The two naming
rules differ deliberately: tar versions compare lexically as strings, rpm
compares version/release numerically.

## Layout and dependencies

```
/usr/bin/notepad-plus-plus                 symlink to the payload binary
/usr/lib64/notepad-plus-plus/              npp-linux-preview, libpreview-window.so,
                                           engines/ (Scintilla, Lexilla),
                                           ui-languages.rcc, api-dictionaries.rcc,
                                           plugins/xmltools/
/usr/share/applications/… .desktop         freedesktop/KDE integration
/usr/share/icons/hicolor/256x256/apps/…    icon
/usr/share/mime/packages/… .xml            workspace MIME type
/usr/share/doc/notepad-plus-plus/          documentation
```

Private libraries resolve through the `$ORIGIN` rpath — the installed editor
never references the source or build tree. System-level dependencies are **not
bundled**: the automatic dependency generator of ALT rpm-build captures exact
versioned soname requires — Qt6 (Widgets/Gui/Core/DBus + **PrintSupport**),
**Qt6Core5Compat**, glib2/gio, libc/libstdc++/libgcc. Verify with:

```
rpm -qp --requires work/packages/rpm/notepad-plus-plus-8.9.9.1-alt1.141.x86_64.rpm
rpm -qpl          work/packages/rpm/notepad-plus-plus-8.9.9.1-alt1.141.x86_64.rpm
```

## Private rpmbuild toolchain (host untouched)

rpmbuild is absent on the host by design. `packaging/fetch-rpmbuild.sh <dir>`
resolves the rpm-build closure through the configured ALT repository metadata
(`apt-get --print-uris`), downloads every `.rpm` — falling back to
`mirror.yandex.ru/altlinux/p11` when `ftp.altlinux.org` is unreachable — verifies
**size and BLAKE2b against the signed branch metadata** (the 128-hex blob after
the MD5 field in the binary pkglist record), and extracts everything with
`rpm2cpio` into the private directory. Nothing is installed on the host.

## Building

```
packaging/fetch-rpmbuild.sh /tmp/rpmbuild-toolchain          # once per machine
packaging/build-rpm.sh <portable.tar.xz> /tmp/rpmbuild-toolchain
# artifact: work/packages/rpm/notepad-plus-plus-8.9.9.1-alt1.<count>.x86_64.rpm
```

The build runs inside a bubblewrap namespace: the toolchain additions are merged
into a private copy of `/usr/lib/rpm` bound over the real one (overlay copy-up of
host directories is impossible in this doubly-namespaced environment, but a
complete merged replacement needs no copy-up). ALT policy refuses builds as
root, so the namespace keeps the real user id. `notepad-plus-plus.spec` is the
template — pure ASCII, because rpm 4.13 rejects spec files with non-printable
bytes in the C locale.

## Acceptance in a private namespace

`tests/rpm-package.py` proves on two real consecutive revisions, inside a
bubblewrap namespace with a **copy** of the system rpmdb bound over
`/var/lib/rpm` and symlink-merged writable replacements over the target
directories (host `/usr` and the real database are never modified).
Before any rpm transaction the driver proves the isolation itself: the
mounted database is the private copy (`os.path.samefile` against the copy),
a write probe into `/usr/bin` does not leak into the read-only host mirror,
and the process runs as a namespaced root. The whole private layer lives at
a fixed namespace location under a fresh tmpfs `/run`, so the documented
command works unchanged from any checkout placement — a home clone or a
clean clone under a space/cyrillic-named `/tmp` path alike (bind sources
are resolved by bubblewrap against the host filesystem, while everything
dereferenced inside the namespace uses the fixed path). If the copied
database already carries the package — a host-installed instance or a seeded
baseline of either revision — it is removed inside the private layer only
(otherwise `rpm -U` of the older package would refuse as already-installed
or a downgrade and prove nothing) and the exact starting state is restored
afterwards when the baseline is a member of the pair under test. The payload
paths of the package itself are never mirrored from the host — the private
layer owns them, so a host-installed instance can neither conflict with the
honest install nor be endangered by any transaction:

* `rpm -Uvh` of the older RPM — the honest rpm transaction dependency check,
  never `--nodeps` (`--ignoresize` only skips free-space accounting, which is
  meaningless across the mirror binds; `--nosignature` only skips gpg);
* the installed binary runs `--version` far from any build tree;
* a seeded setting (zoom) and a SIGKILL-interrupted draft produced by the
  rpm-installed binary survive `rpm -U` into the new binary — same probe
  contract as `tests/upgrade.py` (draft bytes exact, zoom intact);
* a foreign file planted inside the payload tree survives both the upgrade and
  the final `rpm -e`;
* `rpm -e` removes exactly the package's own files and the rpmdb copy no longer
  lists the package.

```
PKG_CONFIG_PATH=… NPP_QT_CORE5COMPAT_INCLUDE=… python3 -B tests/rpm-package.py
# explicit pair: NPP_RPM_OLD=…rpm NPP_RPM_NEW=…rpm
```

## User installation (documented, not performed here)

```
sudo rpm -Uvh notepad-plus-plus-8.9.9.1-alt1.141.x86_64.rpm      # install or upgrade
notepad-plus-plus                                              # run
sudo rpm -e notepad-plus-plus                                  # erase (own files only)
```

On ALT p11 the requires are satisfied by the standard branch packages
(qt6-base, qt6-5compat, qt6-printsupport component of qt6-base or its split,
glib2/libgio) — apt resolves them from the same repository.

## Контракт целостности публикации (build-rpm.sh)

Независимая приёмка нашла две дырки первой версии — сборка с кодом 0 при
несовпадающей контрольной сумме входного tar и «already published» на 34
байтах мусора в конечном имени. Теперь:

- rpmbuild читает только неизменную частную копию входного tar, снятую один
  раз в начале: digest sidecar `.sha256` сверяется с байтами копии и проверка
  распаковки относится к ней же — публичный путь может перезаписываться
  длительным копированием, на упаковку это не влияет; неполный/расходящийся
  вход — отказ с ненулевым кодом, новый пакет не появляется;
- все решения о конечном имени (reuse, отказ чужого, карантин, публикация)
  принимаются под одним `.publish.lock` над согласованным состоянием; вне
  блокировки только затратный rpmbuild, перед публикацией состояние
  проверяется заново — уже исправленный конкурентом пригодный RPM не
  перемещается;
- существующий файл конечного имени перед reuse проверяется штатным
  `rpm -K` (digest, пользовательская подпись не требуется), ожидаемым NEVRA
  и той же полной ревизией `v<version>-<count>-g<hash>`, вписанной в
  changelog пакета: один счётчик коммитов на двух разных коммитах не
  подтверждается — валидный чужеревизионный пакет остаётся нетронутым,
  сборка отказывает; мусор (не-RPM) карантинится в `.invalid.XXXXXX` без
  удаления и заменяется собственной сборкой;
- успех объявляется только после повторной проверки конечного файла — голый
  успех `ln` или победа параллельного сборщика не подтверждаются вслепую.

Целевая регрессия на крошечных payload без сборки редактора:

```
python3 -B tests/rpm-integrity.py [/tmp/rpmbuild-toolchain]
```
