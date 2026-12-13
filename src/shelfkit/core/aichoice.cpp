#include "aichoice.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

namespace shelfkit::Ai {

namespace {

// Omarchy lets several subscriptions of one harness be signed in and picks one
// for new sessions; its helper says which, and the answer goes to the harness
// as `variable`, unless that is set already.
void useOmarchysAccount(CommandProvider &provider, const QString &id, const QString &variable) {
    if (qEnvironmentVariableIsSet(qPrintable(variable)))
        return;
    const QString helper = QStandardPaths::findExecutable(QStringLiteral("omarchy-agent-account-home"));
    if (helper.isEmpty())
        return;
    QProcess ask;
    ask.start(helper, {id});
    if (!ask.waitForFinished(2000) || ask.exitStatus() != QProcess::NormalExit || ask.exitCode() != 0)
        return;
    const QString home = QString::fromUtf8(ask.readAllStandardOutput()).trimmed();
    if (!home.isEmpty())
        provider.setEnvironment(variable, home);
}

} // namespace

QString omarchyDefaultFile() { return QDir::homePath() + u"/.config/omarchy/defaults/agent"; }

QString omarchyDefault(const QString &file) {
    QFile defaults(file.isEmpty() ? omarchyDefaultFile() : file);
    if (!defaults.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(defaults.readAll()).trimmed();
}

std::unique_ptr<CommandProvider> agent(const QString &id) {
    static const QStringList runnable{QStringLiteral("claude"), QStringLiteral("codex"), QStringLiteral("grok"), QStringLiteral("pi")};
    if (!runnable.contains(id))
        return nullptr;
    const QString program = QStandardPaths::findExecutable(id);
    if (program.isEmpty())
        return nullptr;
    std::unique_ptr<CommandProvider> provider;
    if (id == QLatin1String("claude")) {
        // The empty argument is what turns the tools off, so this is a list:
        // a command line would lose it when split.
        provider =
            std::make_unique<CommandProvider>(QStringList{program, "-p", "--tools", "", "--strict-mcp-config", "--no-session-persistence"});
        // Claude Code takes these aliases for the newest of each family.
        provider->setDefaults({.main = {}, .quick = QStringLiteral("haiku")});
        useOmarchysAccount(*provider, id, QStringLiteral("CLAUDE_CONFIG_DIR"));
    } else if (id == QLatin1String("codex")) {
        // Codex has no switch for "no tools": it runs without the person's
        // config (which is where its MCP servers are), in its read-only
        // sandbox, keeping no session. "-" has it read the prompt from
        // standard input; only the last message goes to standard output.
        provider =
            std::make_unique<CommandProvider>(QStringList{program, "exec", "--skip-git-repo-check", "--ephemeral", "--ignore-user-config",
                                                          "--sandbox", "read-only", "--color", "never", "-"});
        provider->setDefaults({.main = {}, .quick = QStringLiteral("gpt-6-luna")});
        useOmarchysAccount(*provider, id, QStringLiteral("CODEX_HOME"));
    } else if (id == QLatin1String("grok")) {
        // Grok has no switch for "no tools" either: it runs in plan mode,
        // where it may change nothing, with no subagents and no web. It takes
        // a prompt as an argument or from a file, and a long one is far
        // longer than an argument may be. No small model of it is known.
        provider = std::make_unique<CommandProvider>(QStringList{program, "--prompt-file", "{prompt-file}", "--output-format", "plain",
                                                                 "--permission-mode", "plan", "--no-subagents", "--disable-web-search"});
        useOmarchysAccount(*provider, id, QStringLiteral("GROK_HOME"));
    } else {
        // Pi has a switch for each thing it could reach, and reads the prompt
        // from the file named after "@".
        provider =
            std::make_unique<CommandProvider>(QStringList{program, "-p", "--no-session", "--no-tools", "--no-mcp", "--no-extensions",
                                                          "--no-skills", "--no-prompt-templates", "--no-context-files", "@{prompt-file}"});
    }
    provider->setDisplayName(id);
    provider->setModelFlag(QStringLiteral("--model"));
    return provider;
}

std::unique_ptr<AiProvider> provider(const AiSettings &settings, Failure *why, const QString &defaultsFile) {
    const auto none = [why](Failure reason) -> std::unique_ptr<AiProvider> {
        if (why)
            *why = std::move(reason);
        return nullptr;
    };
    const auto chosen = [&settings](std::unique_ptr<AiProvider> provider) {
        provider->setModels(settings.models);
        return provider;
    };
    const auto anthropic = [&settings] { return std::make_unique<AnthropicProvider>(settings.anthropicKey); };
    const QString &choice = settings.provider;
    using Code = Failure::Code;

    if (choice == QLatin1String("off"))
        return none(Failure(Code::AiOff));
    if (choice == QLatin1String("openai"))
        return chosen(std::make_unique<OpenAiProvider>(settings.url, settings.key));
    if (choice == QLatin1String("anthropic")) {
        if (settings.anthropicKey.isEmpty())
            return none(Failure(Code::AiWantsKey, {QStringLiteral("https://api.anthropic.com")}));
        return chosen(anthropic());
    }
    if (choice == QLatin1String("command")) {
        const QStringList command = QProcess::splitCommand(settings.command);
        if (command.isEmpty())
            return none(Failure(Code::AiNoCommand));
        return chosen(std::make_unique<CommandProvider>(command));
    }
    if (choice == QLatin1String("claude") || choice == QLatin1String("codex") || choice == QLatin1String("grok")
        || choice == QLatin1String("pi")) {
        if (auto found = agent(choice))
            return chosen(std::move(found));
        return none(Failure(Code::AiNotInstalled, {choice}));
    }
    for (const QString &id : {omarchyDefault(defaultsFile), QStringLiteral("claude"), QStringLiteral("codex")}) {
        if (auto found = agent(id))
            return chosen(std::move(found));
    }
    if (!settings.anthropicKey.isEmpty())
        return chosen(anthropic());
    return none(Failure(Code::AiNotSetUp));
}

} // namespace shelfkit::Ai
