# shelfkit

The few parts that Omabook and a second Qt Quick app by the same author, not yet
published, would otherwise each write: C++23 and Qt 6, MIT.

It is not a framework and has no releases. An app takes it as a git submodule pinned
to a commit and compiles it into its own binary. Why, and what never goes in here:
[docs/adr/0001](docs/adr/0001-a-kit-of-leaves-pinned-as-a-submodule.md).

| Target | Holds | May use |
|---|---|---|
| `shelfkit_core` | what runs with no window | Qt Core, Qt Network |
| `shelfkit_quick` | what is drawn | `shelfkit_core`, Qt Quick |

In it so far, the graph view:

- `shelfkit::GraphLayout` (core): a force-directed simulation that settles to the
  same picture for the same graph. Nodes the caller places and fixes stay put; with
  every node fixed nothing is simulated at all.
- `shelfkit::GraphDrawing` (quick): a graph as the canvas draws it. An app subclasses
  it and says its graph in the glossary's terms: nodes with a kind, a name and a
  colour, edges with a kind. It lays itself out between frames, and says where the
  keyboard goes from a node (`toward`). A node may be outlined, faint or larger; an
  edge may have its own colour, width, line and be faint. **Guides** and **rim
  labels** (GLOSSARY.md) are drawn besides, and names keep clear of them, or are left
  out.
- `shelfkit::GraphCanvas` (quick): the `QQuickPaintedItem` that draws a drawing, pans,
  zooms and finds the node under a point. With `sideBySide`, two edges between the
  same nodes are drawn apart. The app registers it with QML itself.

Next: a provider of language models with a main and a quick tier.

## In an app

```cmake
find_package(Qt6 REQUIRED COMPONENTS Core Network Quick)
add_subdirectory(shelfkit)                                 # the submodule
target_link_libraries(app_core PUBLIC shelfkit_core)       # below the window
target_link_libraries(app_window PRIVATE shelfkit_quick)   # the window only
```

Headers are included from the kit's `src`: `#include "shelfkit/quick/graphcanvas.h"`. Added
this way the kit builds no tests, and a warning in it does not fail the app's build.

## Building it alone

`bin/build` builds, `bin/test` builds and runs everything offscreen: one test binary
per target, `bin/check`, and the kit added to a stand-in app (`tests/consumer`). It
needs CMake, a C++23 compiler, Python, and Qt 6 (base and declarative).
[AGENTS.md](AGENTS.md) has the rules for working in it.

The words its code uses: [GLOSSARY.md](GLOSSARY.md).
