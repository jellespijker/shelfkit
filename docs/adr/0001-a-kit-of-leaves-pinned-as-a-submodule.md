# 1. A kit of leaves, pinned as a submodule

- Status: accepted (#1)
- Date: 2026-12-02

## Context

Two apps by one author keep a collection each (books; music) and have grown alike:
C++23 and Qt Quick, one static core in one binary, dependencies from the system only,
a catalogue looked up for details, a provider of language models, an MCP server whose
tools are the commands, sync between one's own computers, a knowledge graph. A survey
of both (2 December 2026) found that most of it is alike in shape and not in code.
What was actually written twice is small and quiet. What is about to be written twice
is not: the graph's layout and canvas (about 1,200 lines in the first app, nothing in
the second yet) and a provider with tiers.

## Decision

- **The kit exists for what both apps would change for the same reason**, judged a
  part at a time. A part that is merely alike stays a copy in each app.
- **Only leaves that know no domain.** In: the graph layout and canvas, the provider
  of language models, and as they come up the translator's loader, a failure as a code
  with arguments, the portal file picker. **Never**: a collection or its schema, a
  catalogue's candidates or their scoring, sync, a plugin host, an MCP tool table.
  The two apps decided sync and plugins differently on purpose, and a common
  "collection" would tie two schemas' migrations together.
- **The desktop theme is not in the kit.** Both apps carry the same file from the
  Omarchy app template; a fix to it goes to the template.
- **Two static targets.** `shelfkit_core` uses Qt Core and Network and runs with no
  window; `shelfkit_quick` holds what is drawn. An app links `shelfkit_quick` only into
  its window, and neither into code that must stay free of Qt.
- **A git submodule pinned to a commit, compiled into the app.** No package of its
  own, no version numbers. `main` may break an app; the app that moves its pin fixes
  its side. The kit's CI runs the kit's own tests, offscreen.
- **An app's package recipe fetches the kit as a second source**, the commit its
  submodule pins, with its own checksum: a forge's tag tarball leaves a submodule
  empty. The app's release check holds the two commits equal.
- **In the kit's code a graph is nodes, edges and kinds** (GLOSSARY.md); each app
  keeps its own words where a person reads them.

## Considered options

- **A package of its own** (a static library in omarchy-pkgs and the AUR): a third
  thing to version, sign and release in step, for a couple of thousand lines.
- **Copies, with a check that flags drift**: no change to any recipe, and the way
  out if a packager refuses a second source. It leaves the graph view written or
  copied twice, which is the case the kit is for.
- **Conan or FetchContent**: both apps find their dependencies with `find_package`
  and pkg-config, and their package recipe is the one list of them.
- **A shared base for collections, catalogues and sync**: see above.

## Consequences

- A worktree or a fresh clone of an app needs `git submodule update --init`.
- Kit code is compiled once in each app, as it was when each had its own.
- Leaving is cheap: copy the pinned files into the app and remove the submodule.
