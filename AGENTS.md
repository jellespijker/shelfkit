# AGENTS.md — shelfkit

Parts shared by apps that each keep a collection: C++23 on Qt 6, built with CMake.
Read [docs/adr/0001](docs/adr/0001-a-kit-of-leaves-pinned-as-a-submodule.md) for what
belongs here and what never does, and [GLOSSARY.md](GLOSSARY.md) for the words the
code uses.

## What the kit may reach

- `src/shelfkit/core/` is `shelfkit_core`: Qt Core and Qt Network, no window.
  `src/shelfkit/quick/` is `shelfkit_quick`: the core and Qt Quick.
- No source includes a header of an app, and the kit names no app's domain.
- Dependencies come from the system by `find_package` and pkg-config. A system
  library's header is named in `SYSTEM_HEADERS` in `bin/check`.
- `bin/check` holds all of this, and runs as the `boundaries` test.

The repository is public. Omabook may be named; a second app that uses the kit is
not published: call it "a second app", and never name it or anything of it.

## Style

`.clang-format` is Omabook's, so code moved between an app and the kit keeps its
shape: `clang-format -i` the files you change.

## Building

`bin/build`, or pass `-j"$(bin/jobs)"` to `cmake --build`. Never a bare `-j` or
`-j$(nproc)`: on a low-memory machine the compile thrashes until systemd-oomd kills
the session. One build at a time. A compiler warning fails the kit's own build.

## Testing

`bin/test` builds and runs everything offscreen. A behaviour change comes with a
test that fails without it.

- One binary per target. A new `tests/core/<area>_tests.cpp` or
  `tests/quick/<area>_tests.cpp` is found by its folder: a QObject with its tests as
  private slots, then `SHELFKIT_TEST(TheClass)` and `#include "<area>_tests.moc"`
  (`tests/suite.h`).
- A new source in `src/shelfkit/core/` or `src/shelfkit/quick/` needs no line in
  `CMakeLists.txt` either.
- `tests/consumer` is a stand-in app that adds the kit with `add_subdirectory`.

## Commits

Every commit message names the GitHub issue it belongs to: `... (#1)`.
