#pragma once

#include <QString>
#include <memory>

#include "aiprovider.h"

// Which provider an app's settings name, set up to run. The app keeps the
// settings and its own word for each choice; the kit knows the harnesses
// Omarchy names and how to run each for one answer with its tools off: what
// is asked about is material to talk about, and must never make an agent act.
namespace shelfkit {

struct AiSettings {
    // "auto", "claude", "codex", "grok", "pi", "anthropic", "openai",
    // "command" or "off".
    //
    //   auto       Omarchy's default agent (~/.config/omarchy/defaults/agent)
    //              when the kit can run it with its tools off, then Claude
    //              Code, then Codex, then the Anthropic API when a key is set.
    //              It never picks a server by itself: where the text goes
    //              changes only when asked.
    //   claude, codex, grok, pi   that harness, signed in with its own
    //              subscription
    //   anthropic  the API, with `anthropicKey`
    //   openai     the server at `url`, with `key` when it wants one
    //   command    `command`, a program of the person's own
    QString provider = QStringLiteral("auto");
    AiModels models;
    QString url = QStringLiteral("http://localhost:11434/v1"); // Ollama's
    QString key;
    QString command;
    QString anthropicKey; // an app reads it from ANTHROPIC_API_KEY or its keyring
};

namespace Ai {

// Where Omarchy keeps its default agent's id, and the id in it: empty when
// there is no file or it names none.
[[nodiscard]] QString omarchyDefaultFile();
[[nodiscard]] QString omarchyDefault(const QString &file = {});

// The harness by its Omarchy id ("claude", "codex", "grok", "pi"), set up as
// above and with the models each calls its tiers by; null for an id the kit
// can't run that way, or one that isn't on PATH.
[[nodiscard]] std::unique_ptr<CommandProvider> agent(const QString &id);

// The provider for these settings, with the models they name. Null when there
// is none, and then `why` says why. `defaultsFile` is Omarchy's (tests pass
// their own); harnesses are looked for on PATH.
[[nodiscard]] std::unique_ptr<AiProvider> provider(const AiSettings &settings, Failure *why = nullptr, const QString &defaultsFile = {});

} // namespace Ai

} // namespace shelfkit
