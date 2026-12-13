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

The graph view:

- `shelfkit::GraphLayout` (core): a force-directed simulation that settles to the
  same picture for the same graph. Nodes the caller places and fixes stay put; with
  every node fixed nothing is simulated at all.
- `shelfkit::GraphDrawing` (quick): a graph as the canvas draws it. An app subclasses
  it and says its graph in the glossary's terms: nodes with a kind, a name and a
  colour, edges with a kind. It lays itself out between frames, and says where the
  keyboard goes from a node (`toward`). A node may be outlined, faint or larger, and
  carry a short mark inside its disc; an edge may have its own colour, width, line and
  be faint. **Guides** and **rim labels** (GLOSSARY.md) are drawn besides, a rim label
  at a side or at an angle, and faint if asked; names keep clear of them, or are left
  out.
- `shelfkit::GraphCanvas` (quick): the `QQuickPaintedItem` that draws a drawing, pans,
  zooms, and finds the node under a point and how large it is drawn (`radiusOf`). With
  `sideBySide`, two edges between the same nodes are drawn apart; with `stepBack`
  off, a selection dims nothing. `viewChanged` says when anything on screen moved, once
  the canvas has caught up. The app registers it with QML itself.

A provider of language models, all of it in the core:

- `shelfkit::AiProvider`: a system text and a prompt in, words out, one request at a
  time. Each request is of a **tier**: main, for what a person reads, or quick, for
  reading into structure, each with its own model. Subclasses run a program that
  reads the prompt on standard input or from a file (`CommandProvider`, which runs
  Claude Code, Codex, Grok and Pi with their tools off), the Anthropic API, or any
  server that speaks the OpenAI chat API. It logs and caches nothing asked or
  answered, and says whether what is asked stays on this computer (`local()`);
  whether it may leave is the app's rule, asked before it calls the kit.
  Off or empty until an app asks for them: the answer as it is written (`delta`,
  `setStreamed`), the **turns** of a conversation before the prompt, a JSON Schema
  for the answer's shape (`format`), another model once after a refused one
  (`setTryAnotherModel`, said by `noted`), and `ended`, what a request did for the
  app's log: provider, model, tier, sizes, time and failure, never the text.
- `shelfkit::Ai::provider` (`aichoice.h`): the provider an app's settings name, or
  Omarchy's default agent, set up to run.
- `shelfkit::AiEstimate`: the requests, tokens and cost of a batch, before any is
  sent.
- `shelfkit::Failure`: why it didn't answer, as a code and its arguments (Omabook's
  ADR 0005). The kit words nothing: each app keeps its own table of sentences.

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
