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

Nothing is in it yet. First to come: the graph view (a force-directed layout and its
canvas); then a provider of language models with a main and a quick tier.

The words its code uses: [GLOSSARY.md](GLOSSARY.md).
