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
    if (id != QLatin1String("claude") && id != QLatin1String("codex"))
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
    } else {
        // Codex has no switch for "no tools": it runs without the person's
        // config (which is where its MCP servers are), in its read-only
        // sandbox, keeping no session. "-" has it read the prompt from
        // standard input; only the last message goes to standard output.
        provider =
            std::make_unique<CommandProvider>(QStringList{program, "exec", "--skip-git-repo-check", "--ephemeral", "--ignore-user-config",
                                                          "--sandbox", "read-only", "--color", "never", "-"});
        provider->setDefaults({.main = {}, .quick = QStringLiteral("gpt-6-luna")});
        useOmarchysAccount(*provider, id, QStringLiteral("CODEX_HOME"));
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
    if (choice == QLatin1String("claude") || choice == QLatin1String("codex")) {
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
