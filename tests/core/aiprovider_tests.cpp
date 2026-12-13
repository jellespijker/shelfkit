#include "suite.h"

#include <shelfkit/core/aichoice.h>
#include <shelfkit/core/aiestimate.h>
#include <shelfkit/core/aiprovider.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <functional>

using namespace shelfkit;
using Code = Failure::Code;

namespace {

constexpr int patience = 10000;

// A server on this computer that takes one request at a time and answers it
// as it is told, or never.
class FakeServer {
public:
    // What it answers a request with, by what was asked.
    using Answer = std::function<std::pair<int, QByteArray>(const QJsonObject &asked)>;

    explicit FakeServer(int status = 200, QByteArray body = {}, bool silent = false)
        : m_status(status), m_body(std::move(body)), m_silent(silent) {
        listen();
    }
    explicit FakeServer(Answer answer) : m_status(200), m_silent(false), m_answer(std::move(answer)) { listen(); }

    [[nodiscard]] QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }
    [[nodiscard]] QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }

    QByteArray head, body;
    QList<QJsonObject> asked; // every request's body, in turn
    int requests = 0;

private:
    void listen() {
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                socket->setParent(&m_server);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { read(socket); });
            }
        });
    }

    void read(QTcpSocket *socket) {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray headers = buffer.left(end);
        qsizetype length = 0;
        for (const QByteArray &line : headers.split('\n')) {
            if (line.toLower().startsWith("content-length:"))
                length = line.mid(15).trimmed().toLongLong();
        }
        if (buffer.size() < end + 4 + length)
            return;
        head = headers;
        body = buffer.mid(end + 4, length);
        buffer.clear();
        ++requests;
        asked.append(json());
        if (m_silent)
            return;
        const auto [status, reply] = m_answer ? m_answer(json()) : std::pair{m_status, m_body};
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Status\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply);
        socket->disconnectFromHost();
    }

    QTcpServer m_server;
    int m_status;
    QByteArray m_body;
    bool m_silent;
    Answer m_answer;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

// Server-sent events, as the Anthropic API streams an answer in these pieces.
QByteArray anthropicStreams(const QStringList &pieces, const QByteArray &ending = {}) {
    QByteArray events = "event: message_start\ndata: {\"type\":\"message_start\"}\n\n";
    for (const QString &piece : pieces) {
        const QJsonObject event{{"type", "content_block_delta"}, {"delta", QJsonObject{{"type", "text_delta"}, {"text", piece}}}};
        events += "event: content_block_delta\ndata: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n";
    }
    return events + ending + "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
}

// As a server that speaks the OpenAI chat API streams one.
QByteArray openAiStreams(const QStringList &pieces, const QByteArray &ending = {}) {
    QByteArray events;
    for (const QString &piece : pieces) {
        const QJsonObject chunk{{"choices", QJsonArray{QJsonObject{{"delta", QJsonObject{{"content", piece}}}}}}};
        events += "data: " + QJsonDocument(chunk).toJson(QJsonDocument::Compact) + "\n\n";
    }
    return events + ending + "data: [DONE]\n\n";
}

QByteArray anthropicSays(const QString &text) {
    return QJsonDocument(QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}}).toJson();
}

QByteArray openAiSays(const QString &text) {
    return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"content", text}}}}}}}).toJson();
}

QByteArray errorSaying(const QString &type, const QString &message) {
    return QJsonDocument(QJsonObject{{"error", QJsonObject{{"type", type}, {"message", message}}}}).toJson();
}

// A program in `folder`, written as a shell script that uses nothing from PATH.
QString program(const QTemporaryDir &folder, const QString &name, const QByteArray &script) {
    const QString path = folder.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write("#!/bin/sh\n" + script);
    file.close();
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

struct Outcome {
    std::optional<QString> answer;
    std::optional<Failure> failure;
};

AiRequest asking(const QString &prompt, AiRequest::Tier tier = AiRequest::Main, const QString &system = {}) {
    return {.system = system, .prompt = prompt, .tier = tier, .model = {}};
}

// Every piece a streamed request gave, joined by "|", and how it ended.
struct Streamed {
    QString pieces;
    Outcome outcome;
};

// Asks, and waits for whichever it says.
Outcome ask(AiProvider &provider, const AiRequest &request) {
    QSignalSpy answered(&provider, &AiProvider::answered);
    QSignalSpy failed(&provider, &AiProvider::failed);
    provider.ask(request);
    (void)QTest::qWaitFor([&] { return answered.count() + failed.count() > 0; }, patience);
    QTest::qWait(50); // and nothing more after it
    Outcome outcome;
    if (!answered.isEmpty())
        outcome.answer = answered.first().first().toString();
    if (!failed.isEmpty())
        outcome.failure = failed.first().first().value<Failure>();
    if (answered.count() + failed.count() != 1)
        qWarning("A request ended %lld times", static_cast<long long>(answered.count() + failed.count()));
    return outcome;
}

// The answer, or the failure's code name in brackets, so a comparison shows which.
QString answerOf(const Outcome &outcome) {
    if (outcome.answer)
        return *outcome.answer;
    return outcome.failure ? u'<' + outcome.failure->codeName() + u'>' : QStringLiteral("<nothing>");
}

// The failure, or a Said one that says there was none.
Failure failureOf(const Outcome &outcome) {
    return outcome.failure.value_or(Failure::said(QStringLiteral("no failure: ") + outcome.answer.value_or(QString())));
}

Streamed askStreamed(AiProvider &provider, const AiRequest &request) {
    QStringList pieces;
    const QMetaObject::Connection keep =
        QObject::connect(&provider, &AiProvider::delta, [&pieces](const QString &piece) { pieces << piece; });
    Streamed streamed;
    streamed.outcome = ask(provider, request);
    QObject::disconnect(keep);
    streamed.pieces = pieces.join(u'|');
    return streamed;
}

// PATH holds nothing but this folder while it lives.
class OnlyOnPath {
public:
    explicit OnlyOnPath(const QString &folder) : m_before(qgetenv("PATH")) { qputenv("PATH", folder.toUtf8()); }
    ~OnlyOnPath() { qputenv("PATH", m_before); }
    OnlyOnPath(const OnlyOnPath &) = delete;
    OnlyOnPath &operator=(const OnlyOnPath &) = delete;

private:
    QByteArray m_before;
};

QStringList messagesLogged;
void keepMessage(QtMsgType, const QMessageLogContext &, const QString &message) { messagesLogged << message; }

} // namespace

class AiProviderTests : public QObject {
    Q_OBJECT

private slots:
    void aModelIsTheRequestsThenItsTiersThenItsDefault() {
        OpenAiProvider provider(QStringLiteral("http://localhost:1/v1"));
        AiRequest main{.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Main, .model = {}};
        AiRequest quick = main;
        quick.tier = AiRequest::Quick;
        QCOMPARE(provider.modelFor(main), QString());
        QCOMPARE(provider.modelFor(quick), QString());

        provider.setDefaults({.main = QStringLiteral("big"), .quick = {}});
        QCOMPARE(provider.modelFor(quick), QStringLiteral("big")); // no quick model at all: the main one
        provider.setDefaults({.main = QStringLiteral("big"), .quick = QStringLiteral("small")});
        QCOMPARE(provider.modelFor(main), QStringLiteral("big"));
        QCOMPARE(provider.modelFor(quick), QStringLiteral("small"));

        provider.setModels({.main = QStringLiteral("chosen"), .quick = {}});
        QCOMPARE(provider.modelFor(main), QStringLiteral("chosen"));
        QCOMPARE(provider.modelFor(quick), QStringLiteral("small")); // quick's default, over main's choice
        provider.setModels({.main = QStringLiteral("chosen"), .quick = QStringLiteral("chosen-quick")});
        QCOMPARE(provider.modelFor(quick), QStringLiteral("chosen-quick"));

        quick.model = QStringLiteral("named");
        QCOMPARE(provider.modelFor(quick), QStringLiteral("named"));
    }

    void anthropicSendsTheTiersModelAndAnswers() {
        FakeServer server(200, anthropicSays(QStringLiteral("  Words out.\n")));
        AnthropicProvider provider(QStringLiteral("the-key"), server.url());
        const Outcome quick =
            ask(provider,
                {.system = QStringLiteral("Be brief."), .prompt = QStringLiteral("Words in."), .tier = AiRequest::Quick, .model = {}});
        QCOMPARE(answerOf(quick), QStringLiteral("Words out."));
        QVERIFY(server.head.startsWith("POST /v1/messages "));
        QVERIFY2(server.head.toLower().contains("x-api-key: the-key"), server.head.constData());
        const QJsonObject sent = server.json();
        QCOMPARE(sent.value("model").toString(), QString::fromLatin1(AnthropicProvider::defaultQuick));
        QCOMPARE(sent.value("system").toString(), QStringLiteral("Be brief."));
        QCOMPARE(sent.value("messages").toArray().at(0).toObject().value("content").toString(), QStringLiteral("Words in."));

        provider.setModels({.main = QStringLiteral("claude-sonnet-5-5"), .quick = {}});
        QVERIFY(
            !answerOf(ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Main, .model = {}})).startsWith(u'<'));
        QCOMPARE(server.json().value("model").toString(), QStringLiteral("claude-sonnet-5-5"));
        QVERIFY(!server.json().contains("system")); // none given, none sent
        QVERIFY(!provider.local());
    }

    void anOpenAiServerIsSentTheSystemTextAndThePrompt() {
        FakeServer server(200, openAiSays(QStringLiteral("Words out.")));
        OpenAiProvider provider(server.url() + u"/v1/");
        const Outcome outcome =
            ask(provider, {.system = QStringLiteral("Be brief."), .prompt = QStringLiteral("Words in."), .tier = {}, .model = {}});
        QCOMPARE(answerOf(outcome), QStringLiteral("Words out."));
        QVERIFY(server.head.startsWith("POST /v1/chat/completions "));
        QVERIFY(!server.head.toLower().contains("authorization"));
        const QJsonArray messages = server.json().value("messages").toArray();
        QCOMPARE(messages.size(), 2);
        QCOMPARE(messages.at(0).toObject().value("role").toString(), QStringLiteral("system"));
        QCOMPARE(messages.at(1).toObject().value("content").toString(), QStringLiteral("Words in."));
        QVERIFY(!server.json().contains("model")); // the server's own default
        QVERIFY(provider.local());
        QCOMPARE(provider.name(), QStringLiteral("127.0.0.1"));

        OpenAiProvider withKey(server.url() + u"/v1", QStringLiteral("sk-1"));
        withKey.setModels({.main = QStringLiteral("llama"), .quick = QStringLiteral("tiny")});
        QVERIFY(
            !answerOf(ask(withKey, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Quick, .model = {}})).startsWith(u'<'));
        QVERIFY2(server.head.toLower().contains("authorization: bearer sk-1"), server.head.constData());
        QCOMPARE(server.json().value("model").toString(), QStringLiteral("tiny"));
        QVERIFY(!OpenAiProvider(QStringLiteral("https://api.example.com/v1")).local());
    }

    void whatAServerSaysWentWrongIsACode_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<Failure>("expected");
        const QString model = QString::fromLatin1(AnthropicProvider::defaultMain);
        QTest::newRow("key") << 401 << errorSaying("authentication_error", "invalid x-api-key") << Failure(Code::AiRefusedKey, {"WHERE"});
        QTest::newRow("limit") << 429 << errorSaying("rate_limit_error", "slow down") << Failure(Code::AiLimited, {"WHERE", "slow down"});
        QTest::newRow("overloaded") << 529 << errorSaying("overloaded_error", "busy") << Failure(Code::AiLimited, {"WHERE", "busy"});
        QTest::newRow("model") << 404 << errorSaying("not_found_error", "model: " + model) << Failure(Code::AiNoModel, {"WHERE", model});
        QTest::newRow("said") << 500 << errorSaying("api_error", "it broke") << Failure(Code::AiAnswered, {"WHERE", "it broke"});
        QTest::newRow("plain") << 500 << QByteArray(R"({"error": "it broke"})") << Failure(Code::AiAnswered, {"WHERE", "it broke"});
        QTest::newRow("silent") << 502 << QByteArray() << Failure(Code::AiError, {"WHERE", "502"});
        QTest::newRow("nothing") << 200 << anthropicSays({}) << Failure(Code::AiAnsweredNothing, {"anthropic"});
    }

    void whatAServerSaysWentWrongIsACode() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(Failure, expected);
        FakeServer server(status, body);
        AnthropicProvider provider(QStringLiteral("k"), server.url());
        const Outcome outcome = ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QVERIFY(!outcome.answer);
        QStringList arguments = expected.arguments();
        arguments.replaceInStrings(QStringLiteral("WHERE"), server.url());
        QCOMPARE(failureOf(outcome), Failure(expected.code(), arguments));
        QCOMPARE(Ai::aboutTheModel(failureOf(outcome)), expected.code() == Code::AiNoModel);
    }

    // Some servers say the key back to whoever used it; an app may log or show
    // what they said (#8, as jellespijker/omabook#329).
    void aKeyAServerSaysBackIsBlanked() {
        const QString key = QStringLiteral("sk-secret-123");
        FakeServer anthropic(500, errorSaying("api_error", "no use for " + key + " here"));
        AnthropicProvider api(key, anthropic.url());
        QCOMPARE(failureOf(ask(api, asking(QStringLiteral("p")))), Failure(Code::AiAnswered, {anthropic.url(), "no use for *** here"}));

        FakeServer openAi(429, errorSaying("rate_limit_exceeded", key + " is over its limit"));
        OpenAiProvider streamed(openAi.url(), key);
        streamed.setStreamed(true);
        QCOMPARE(failureOf(askStreamed(streamed, asking(QStringLiteral("p"))).outcome),
                 Failure(Code::AiLimited, {openAi.url(), "*** is over its limit"}));

        QCOMPARE(Ai::ofServer({.where = QStringLiteral("W"),
                               .status = 0,
                               .timedOut = false,
                               .networkReason = "refused " + key,
                               .body = {},
                               .model = {},
                               .key = key}),
                 Failure(Code::AiUnreachable, {"W", "refused ***"}));

        // A key this short is no secret worth blanking words for.
        FakeServer shortKey(500, errorSaying("api_error", "the k in kind"));
        AnthropicProvider k(QStringLiteral("k"), shortKey.url());
        QCOMPARE(failureOf(ask(k, asking(QStringLiteral("p")))), Failure(Code::AiAnswered, {shortKey.url(), "the k in kind"}));
    }

    void aServerNobodyRunsIsUnreachable() {
        QString url;
        {
            const FakeServer gone;
            url = gone.url();
        }
        OpenAiProvider provider(url);
        const Outcome outcome = ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QCOMPARE(failureOf(outcome).code(), Code::AiUnreachable);
        QCOMPARE(failureOf(outcome).arguments().value(0), url);
    }

    void aServerThatNeverAnswersTimesOut() {
        FakeServer server(200, {}, true);
        OpenAiProvider provider(server.url());
        provider.setTimeout(300);
        const Outcome outcome = ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QCOMPARE(failureOf(outcome), Failure(Code::AiTimedOut, {server.url()}));
    }

    void aCancelledRequestSaysNothingMore() {
        FakeServer server(200, {}, true);
        OpenAiProvider provider(server.url());
        QSignalSpy answered(&provider, &AiProvider::answered);
        QSignalSpy failed(&provider, &AiProvider::failed);
        provider.ask({.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QTRY_COMPARE_WITH_TIMEOUT(server.requests, 1, patience);
        provider.cancel();
        QTest::qWait(300);
        QCOMPARE(answered.count() + failed.count(), 0);
    }

    void aSecondRequestCancelsTheFirst() {
        QTemporaryDir folder;
        // The first sleeps; the second answers at once.
        const QString slow = program(folder, QStringLiteral("model"),
                                     "read -r first\n"
                                     "[ \"$first\" = slow ] && exec /bin/sleep 5\n"
                                     "printf 'second'\n");
        CommandProvider provider({slow});
        QSignalSpy answered(&provider, &AiProvider::answered);
        QSignalSpy failed(&provider, &AiProvider::failed);
        provider.ask({.system = QStringLiteral("slow"), .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        provider.ask({.system = QStringLiteral("fast"), .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QTRY_COMPARE_WITH_TIMEOUT(answered.count(), 1, patience);
        QTest::qWait(100);
        QCOMPARE(answered.first().first().toString(), QStringLiteral("second"));
        QCOMPARE(failed.count(), 0);
    }

    void aProgramReadsTheSystemTextAndThePromptAndAnswers() {
        QTemporaryDir folder;
        const QString echo = program(folder, QStringLiteral("echo-model"), "exec /bin/cat\n");
        CommandProvider provider({echo});
        QCOMPARE(provider.name(), QStringLiteral("echo-model"));
        const Outcome outcome =
            ask(provider, {.system = QStringLiteral("Be brief."), .prompt = QStringLiteral("Words in."), .tier = {}, .model = {}});
        QCOMPARE(answerOf(outcome), QStringLiteral("Be brief.\n\nWords in."));
    }

    void aProgramRunsInAnEmptyFolder() {
        QTemporaryDir folder;
        const QString look = program(folder, QStringLiteral("look"),
                                     "for f in * .[!.]*; do [ -e \"$f\" ] && printf 'found %s\\n' \"$f\"; done\n"
                                     "printf 'here: %s\\n' \"$PWD\"\n");
        CommandProvider provider({look});
        const Outcome outcome = ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}});
        QVERIFY(outcome.answer);
        QVERIFY2(!outcome.answer->contains(u"found"), qPrintable(*outcome.answer));
    }

    void aProgramIsToldTheModelByFlagOrByVariable() {
        QTemporaryDir folder;
        const QString args = program(folder, QStringLiteral("args"),
                                     "for a in \"$@\"; do printf '[%s]' \"$a\"; done\n"
                                     "printf ' %s %s' \"$THE_TIER\" \"$THE_MODEL\"\n");
        CommandProvider flagged({args, QStringLiteral("run"), QStringLiteral("-")});
        flagged.setModelFlag(QStringLiteral("--model"));
        flagged.setModels({.main = QStringLiteral("big"), .quick = QStringLiteral("small")});
        QCOMPARE(answerOf(ask(flagged, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Quick, .model = {}})),
                 QStringLiteral("[run][--model][small][-]"));

        CommandProvider unflagged({args});
        unflagged.setModelVariables(QStringLiteral("THE_TIER"), QStringLiteral("THE_MODEL"));
        unflagged.setModels({.main = QStringLiteral("big"), .quick = {}});
        QCOMPARE(answerOf(ask(unflagged, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Main, .model = {}})),
                 QStringLiteral("main big"));
    }

    void whatAProgramSaysWentWrongIsACode() {
        QTemporaryDir folder;
        const auto failureFrom = [&folder](const QByteArray &script, const QString &model = {}) {
            CommandProvider provider({program(folder, QStringLiteral("m"), script)});
            provider.setModels({.main = model, .quick = {}});
            return failureOf(ask(provider, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}}));
        };
        QCOMPARE(failureFrom("echo 'no credit left' >&2; exit 1\n"), Failure(Code::AiProgramSaid, {"m", "no credit left"}));
        QCOMPARE(failureFrom("echo 'it went wrong'; exit 3\n"), Failure(Code::AiProgramSaid, {"m", "it went wrong"}));
        QCOMPARE(failureFrom("echo 'unknown model: opux' >&2; exit 1\n", QStringLiteral("opux")),
                 Failure(Code::AiModelRefused, {"m", "opux", "unknown model: opux"}));
        QVERIFY(Ai::aboutTheModel(Failure(Code::AiModelRefused, {"m", "opux", "x"})));
        QCOMPARE(failureFrom("exit 0\n"), Failure(Code::AiAnsweredNothing, {"m"}));
        QCOMPARE(failureFrom("exit 2\n"), Failure(Code::AiStopped, {"m"}));
        QCOMPARE(failureFrom("kill -9 $$\n"), Failure(Code::AiStopped, {"m"}));

        CommandProvider missing({folder.filePath(QStringLiteral("not-there"))});
        QCOMPARE(failureOf(ask(missing, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}})),
                 Failure(Code::AiWontStart, {folder.filePath(QStringLiteral("not-there"))}));
        CommandProvider none({});
        QCOMPARE(failureOf(ask(none, {.system = {}, .prompt = QStringLiteral("p"), .tier = {}, .model = {}})), Failure(Code::AiNoCommand));
    }

    void aHarnessRunsWithItsToolsOffAndItsQuickModel() {
        QTemporaryDir folder;
        program(folder, QStringLiteral("claude"), "for a in \"$@\"; do printf '[%s]' \"$a\"; done\n");
        program(folder, QStringLiteral("codex"), "for a in \"$@\"; do printf '[%s]' \"$a\"; done\n");
        const OnlyOnPath path(folder.path());
        const auto claude = Ai::agent(QStringLiteral("claude"));
        QVERIFY(claude);
        QCOMPARE(claude->name(), QStringLiteral("claude"));
        QCOMPARE(answerOf(ask(*claude, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Quick, .model = {}})),
                 QStringLiteral("[-p][--tools][][--strict-mcp-config][--model][haiku][--no-session-persistence]"));
        QCOMPARE(answerOf(ask(*claude, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Main, .model = {}})),
                 QStringLiteral("[-p][--tools][][--strict-mcp-config][--no-session-persistence]"));
        const auto codex = Ai::agent(QStringLiteral("codex"));
        QCOMPARE(answerOf(ask(*codex, {.system = {}, .prompt = QStringLiteral("p"), .tier = AiRequest::Quick, .model = {}})),
                 QStringLiteral("[exec][--skip-git-repo-check][--ephemeral][--ignore-user-config][--sandbox][read-only][--color][never]"
                                "[--model][gpt-6-luna][-]"));
        QVERIFY(!Ai::agent(QStringLiteral("grok"))); // not on PATH
        QVERIFY(!Ai::agent(QStringLiteral("agy")));  // nor one the kit runs
    }

    void theSettingsChooseTheProvider() {
        QTemporaryDir folder;
        program(folder, QStringLiteral("claude"), "exit 0\n");
        program(folder, QStringLiteral("codex"), "exit 0\n");
        const QString codexByDefault = folder.filePath(QStringLiteral("agent"));
        QFile defaults(codexByDefault);
        QVERIFY(defaults.open(QIODevice::WriteOnly));
        defaults.write("codex\n");
        defaults.close();
        QCOMPARE(Ai::omarchyDefault(codexByDefault), QStringLiteral("codex"));
        const QString noDefaults = folder.filePath(QStringLiteral("none"));
        const OnlyOnPath path(folder.path());

        const auto choose = [](AiSettings settings, const QString &defaultsFile) {
            Failure why;
            auto provider = Ai::provider(settings, &why, defaultsFile);
            return std::pair{std::move(provider), why};
        };
        AiSettings settings;
        settings.models = {.main = QStringLiteral("big"), .quick = QStringLiteral("small")};

        auto [automatic, unused] = choose(settings, codexByDefault);
        QCOMPARE(automatic->name(), QStringLiteral("codex")); // Omarchy's default, over Claude Code
        QCOMPARE(automatic->models(), settings.models);
        QCOMPARE(choose(settings, noDefaults).first->name(), QStringLiteral("claude"));

        settings.provider = QStringLiteral("openai");
        settings.url = QStringLiteral("http://localhost:8080/v1");
        auto [server, unusedToo] = choose(settings, noDefaults);
        QVERIFY(qobject_cast<OpenAiProvider *>(server.get()));
        QVERIFY(server->local());

        settings.provider = QStringLiteral("command");
        settings.command = QStringLiteral("my-model --quiet 'two words'");
        QCOMPARE(choose(settings, noDefaults).first->name(), QStringLiteral("my-model"));

        settings.provider = QStringLiteral("anthropic");
        QCOMPARE(choose(settings, noDefaults).second, Failure(Code::AiWantsKey, {"https://api.anthropic.com"}));
        settings.anthropicKey = QStringLiteral("k");
        QVERIFY(qobject_cast<AnthropicProvider *>(choose(settings, noDefaults).first.get()));

        settings.provider = QStringLiteral("off");
        QCOMPARE(choose(settings, noDefaults).second, Failure(Code::AiOff));
        settings.provider = QStringLiteral("command");
        settings.command.clear();
        QCOMPARE(choose(settings, noDefaults).second, Failure(Code::AiNoCommand));

        QFile::remove(folder.filePath(QStringLiteral("claude")));
        QFile::remove(folder.filePath(QStringLiteral("codex")));
        settings.provider = QStringLiteral("claude");
        QCOMPARE(choose(settings, noDefaults).second, Failure(Code::AiNotInstalled, {"claude"}));
        settings.provider = QStringLiteral("auto");
        QVERIFY(qobject_cast<AnthropicProvider *>(choose(settings, noDefaults).first.get())); // the API, with a key
        settings.anthropicKey.clear();
        auto [nothing, why] = choose(settings, noDefaults);
        QVERIFY(!nothing);
        QCOMPARE(why, Failure(Code::AiNotSetUp));
    }

    void aBatchIsEstimatedBeforeItIsSent() {
        AiEstimate estimate;
        estimate.add({.system = QStringLiteral("12345678"), .prompt = QStringLiteral("1234"), .tier = AiRequest::Main, .model = {}});
        estimate.add(AiRequest::Quick, 4001, 3);
        QCOMPARE(estimate.requests(), 4);
        QCOMPARE(estimate.main.characters, qint64{12});
        QCOMPARE(estimate.tokens(AiRequest::Main), qint64{3});
        QCOMPARE(estimate.tokens(AiRequest::Quick), qint64{1001}); // rounded up
        QCOMPARE(estimate.tokens(), qint64{1004});

        estimate.overhead = 1000;
        QCOMPARE(estimate.tokens(AiRequest::Main), qint64{1003});
        QCOMPARE(estimate.tokens(AiRequest::Quick), qint64{4001});
        QCOMPARE(estimate.cost({.main = 15, .quick = 1}), (1003 * 15.0 + 4001 * 1.0) / 1e6);
    }

    void nothingAskedOrAnsweredIsLogged() {
        const QString secret = QStringLiteral("the-prompt-nobody-may-read");
        const QString answer = QStringLiteral("the-answer-nobody-may-read");
        messagesLogged.clear();
        const QtMessageHandler before = qInstallMessageHandler(keepMessage);
        {
            FakeServer server(200, anthropicSays(answer));
            AnthropicProvider api(QStringLiteral("k"), server.url());
            ask(api, {.system = secret, .prompt = secret, .tier = {}, .model = {}});
            FakeServer refusing(500, errorSaying("api_error", answer));
            AnthropicProvider refused(QStringLiteral("k"), refusing.url());
            ask(refused, {.system = secret, .prompt = secret, .tier = {}, .model = {}});
            QTemporaryDir folder;
            CommandProvider command({program(folder, QStringLiteral("m"), "exec /bin/cat\n")});
            ask(command, {.system = secret, .prompt = secret, .tier = {}, .model = {}});
        }
        qInstallMessageHandler(before);
        for (const QString &message : std::as_const(messagesLogged)) {
            QVERIFY2(!message.contains(secret), qPrintable(message));
            QVERIFY2(!message.contains(answer), qPrintable(message));
        }
    }

    void theJsonInAnAnswerIsFound() {
        QCOMPARE(Ai::extractJson(QStringLiteral("Here you are:\n```json\n{\"a\": [1, \"}\"]}\n```\nDone.")),
                 QByteArray("{\"a\": [1, \"}\"]}"));
        QCOMPARE(Ai::extractJson(QStringLiteral("[{\"b\": \"\\\"]\"}] and {\"c\": 1}")), QByteArray("[{\"b\": \"\\\"]\"}]"));
        QCOMPARE(Ai::extractJson(QStringLiteral("No structure here.")), QByteArray());
        QCOMPARE(Ai::extractJson(QStringLiteral("{\"cut\": ")), QByteArray());
    }

    void aFailureIsACodeAndItsWords() {
        const Failure failure(Code::AiTimedOut, {QStringLiteral("http://localhost")});
        QCOMPARE(failure.codeName(), QStringLiteral("AiTimedOut"));
        QCOMPARE(failure.count(), qint64{-1});
        QCOMPARE(Failure::said(QStringLiteral("as it was said")).arguments(), QStringList{QStringLiteral("as it was said")});
        QCOMPARE(Failure(Code::AiError, {}, 3).count(), qint64{3});
        QVERIFY(failure != Failure(Code::AiTimedOut, {QStringLiteral("elsewhere")}));
    }

    // --------------------------------------------------- the answer as it is written

    void anAnswerIsWholeUnlessItIsStreamed() {
        FakeServer server(200, anthropicSays(QStringLiteral("Words out.")));
        AnthropicProvider provider(QStringLiteral("k"), server.url());
        QVERIFY(!provider.streamed());
        const Streamed whole = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(answerOf(whole.outcome), QStringLiteral("Words out."));
        QCOMPARE(whole.pieces, QString()); // no pieces before it
        QVERIFY(!server.json().contains("stream"));
    }

    void theAnthropicApiStreamsTheAnswer() {
        FakeServer server(200, anthropicStreams({QStringLiteral("Words "), QStringLiteral("out.\n")}));
        AnthropicProvider provider(QStringLiteral("k"), server.url());
        provider.setStreamed(true);
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(streamed.pieces, QStringLiteral("Words |out.\n"));
        QCOMPARE(answerOf(streamed.outcome), QStringLiteral("Words out."));
        QCOMPARE(server.json().value("stream"), QJsonValue(true));
    }

    void anOpenAiServerStreamsTheAnswer() {
        FakeServer server(200, openAiStreams({QStringLiteral("Words "), QString(), QStringLiteral("out.")}));
        OpenAiProvider provider(server.url());
        provider.setStreamed(true);
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(streamed.pieces, QStringLiteral("Words |out."));
        QCOMPARE(answerOf(streamed.outcome), QStringLiteral("Words out."));
        QCOMPARE(server.json().value("stream"), QJsonValue(true));

        OpenAiProvider whole(server.url());
        (void)ask(whole, asking(QStringLiteral("p")));
        QCOMPARE(server.json().value("stream"), QJsonValue(false)); // as it always was
    }

    void aStreamThatEndsInAnErrorFails() {
        const QByteArray overloaded = R"(event: error
data: {"type":"error","error":{"type":"overloaded_error","message":"busy"}}

)";
        FakeServer anthropic(200, anthropicStreams({}, overloaded));
        AnthropicProvider api(QStringLiteral("k"), anthropic.url());
        api.setStreamed(true);
        QCOMPARE(failureOf(askStreamed(api, asking(QStringLiteral("p"))).outcome), Failure(Code::AiLimited, {anthropic.url(), "busy"}));

        FakeServer openAi(200, openAiStreams({}, "data: {\"error\":{\"message\":\"it broke\"}}\n\n"));
        OpenAiProvider server(openAi.url());
        server.setStreamed(true);
        QCOMPARE(failureOf(askStreamed(server, asking(QStringLiteral("p"))).outcome),
                 Failure(Code::AiAnswered, {openAi.url(), "it broke"}));

        // An error before the stream began is said as a whole one is.
        FakeServer refusing(401, errorSaying("authentication_error", "invalid x-api-key"));
        AnthropicProvider refused(QStringLiteral("k"), refusing.url());
        refused.setStreamed(true);
        QCOMPARE(failureOf(askStreamed(refused, asking(QStringLiteral("p"))).outcome), Failure(Code::AiRefusedKey, {refusing.url()}));

        FakeServer empty(200, openAiStreams({}));
        OpenAiProvider nothing(empty.url());
        nothing.setStreamed(true);
        QCOMPARE(failureOf(askStreamed(nothing, asking(QStringLiteral("p"))).outcome), Failure(Code::AiAnsweredNothing, {"127.0.0.1"}));
    }

    void aProgramsAnswerIsStreamedAsItWritesIt() {
        QTemporaryDir folder;
        const QString writer = program(folder, QStringLiteral("writer"),
                                       "printf 'Words '\n"
                                       "/bin/sleep 0.3\n"
                                       "printf 'out.'\n");
        CommandProvider provider({writer});
        provider.setStreamed(true);
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(streamed.pieces, QStringLiteral("Words |out."));
        QCOMPARE(answerOf(streamed.outcome), QStringLiteral("Words out."));
    }

    void aProgramsFirstWordsAreHeldWhileTheyMayBeARefusal() {
        QTemporaryDir folder;
        // Says its refusal on standard output, as a harness does, then stops.
        const QString refusing = program(folder, QStringLiteral("refusing"),
                                         "printf 'There is no model opux.'\n"
                                         "exit 1\n");
        CommandProvider provider({refusing});
        provider.setStreamed(true);
        provider.setModelVariables({}, QStringLiteral("THE_MODEL"));
        provider.setModels({.main = QStringLiteral("opux"), .quick = {}});
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(streamed.pieces, QString());
        QCOMPARE(failureOf(streamed.outcome), Failure(Code::AiModelRefused, {"refusing", "opux", "There is no model opux."}));
    }

    // --------------------------------------------------------------- a conversation

    void aConversationGoesToAnApiAsItsMessages() {
        const QList<AiTurn> turns{{.role = QStringLiteral("user"), .text = QStringLiteral("First question.")},
                                  {.role = QStringLiteral("assistant"), .text = QStringLiteral("First answer.")}};
        AiRequest request = asking(QStringLiteral("Second question."), AiRequest::Main, QStringLiteral("Be brief."));
        request.turns = turns;
        const auto rolesAndTexts = [](const QJsonArray &messages) {
            QStringList said;
            for (const QJsonValue &message : messages)
                said << message.toObject().value("role").toString() + u':' + message.toObject().value("content").toString();
            return said;
        };

        FakeServer anthropic(200, anthropicSays(QStringLiteral("Second answer.")));
        AnthropicProvider api(QStringLiteral("k"), anthropic.url());
        QCOMPARE(answerOf(ask(api, request)), QStringLiteral("Second answer."));
        QCOMPARE(rolesAndTexts(anthropic.json().value("messages").toArray()),
                 QStringList({"user:First question.", "assistant:First answer.", "user:Second question."}));
        QCOMPARE(anthropic.json().value("system").toString(), QStringLiteral("Be brief."));

        FakeServer openAi(200, openAiSays(QStringLiteral("Second answer.")));
        OpenAiProvider server(openAi.url());
        QCOMPARE(answerOf(ask(server, request)), QStringLiteral("Second answer."));
        QCOMPARE(rolesAndTexts(openAi.json().value("messages").toArray()),
                 QStringList({"system:Be brief.", "user:First question.", "assistant:First answer.", "user:Second question."}));
    }

    void aProgramReadsTheConversationBeforeThePrompt() {
        QTemporaryDir folder;
        CommandProvider provider({program(folder, QStringLiteral("echo-model"), "exec /bin/cat\n")});
        AiRequest request = asking(QStringLiteral("Second question."), AiRequest::Main, QStringLiteral("Be brief."));
        request.turns = {{.role = QStringLiteral("user"), .text = QStringLiteral("First question.")},
                         {.role = QStringLiteral("assistant"), .text = QStringLiteral("First answer.")}};
        QCOMPARE(answerOf(ask(provider, request)),
                 QStringLiteral("Be brief.\n\nUser:\nFirst question.\n\nAssistant:\nFirst answer.\n\nUser:\nSecond question."));
    }

    // ---------------------------------------------------------- a shape for the answer

    void aShapeGoesToAServerThatCanHoldTheModelToIt() {
        const QJsonObject shape{{"type", "object"}, {"properties", QJsonObject{{"title", QJsonObject{{"type", "string"}}}}}};
        AiRequest request = asking(QStringLiteral("p"), AiRequest::Quick);
        request.format = shape;

        FakeServer openAi(200, openAiSays(QStringLiteral("{\"title\": \"x\"}")));
        OpenAiProvider server(openAi.url());
        QVERIFY(!answerOf(ask(server, request)).startsWith(u'<'));
        const QJsonObject format = openAi.json().value("response_format").toObject();
        QCOMPARE(format.value("type").toString(), QStringLiteral("json_schema"));
        QCOMPARE(format.value("json_schema").toObject().value("schema").toObject(), shape);
        QVERIFY(!format.value("json_schema").toObject().value("name").toString().isEmpty());
        (void)ask(server, asking(QStringLiteral("p")));
        QVERIFY(!openAi.json().contains("response_format")); // none asked, none sent

        FakeServer anthropic(200, anthropicSays(QStringLiteral("{}")));
        AnthropicProvider api(QStringLiteral("k"), anthropic.url());
        (void)ask(api, request);
        QCOMPARE(QJsonObject(anthropic.json()).keys(), QStringList({"max_tokens", "messages", "model"})); // left to the prompt
    }

    // ------------------------------------------------ another model after a refused one

    void aRefusedModelIsTheFailureUnlessAnotherMayBeTried() {
        FakeServer server([](const QJsonObject &asked) {
            if (asked.value("model").toString() == QLatin1String("gone"))
                return std::pair{404, errorSaying("not_found_error", "model: gone")};
            return std::pair{200, anthropicSays(QStringLiteral("From ") + asked.value("model").toString())};
        });
        AnthropicProvider provider(QStringLiteral("k"), server.url());
        provider.setModels({.main = QStringLiteral("chosen"), .quick = QStringLiteral("gone")});
        QSignalSpy noted(&provider, &AiProvider::noted);
        QCOMPARE(failureOf(ask(provider, asking(QStringLiteral("p"), AiRequest::Quick))), Failure(Code::AiNoModel, {server.url(), "gone"}));
        QCOMPARE(server.requests, 1);

        provider.setTryAnotherModel(true);
        QCOMPARE(answerOf(ask(provider, asking(QStringLiteral("p"), AiRequest::Quick))), QStringLiteral("From chosen"));
        QCOMPARE(server.requests, 3);
        QCOMPARE(noted.count(), 1);
        QCOMPARE(noted.first().first().value<Failure>(), Failure(Code::AiModelReplaced, {"gone", "chosen"}));

        // The main model refused: the provider's own default, once.
        provider.setModels({.main = QStringLiteral("gone"), .quick = {}});
        QCOMPARE(answerOf(ask(provider, asking(QStringLiteral("p")))), QStringLiteral("From ") + AnthropicProvider::defaultMain);
        QCOMPARE(noted.last().first().value<Failure>(), Failure(Code::AiModelToDefault, {"gone"}));
    }

    void anotherModelIsTriedOnceAndOnlyForTheModel() {
        int asked = 0;
        FakeServer refusing([&asked](const QJsonObject &) {
            ++asked;
            return std::pair{404, errorSaying("not_found_error", "model: any")};
        });
        OpenAiProvider server(refusing.url());
        server.setTryAnotherModel(true);
        server.setModels({.main = QStringLiteral("one"), .quick = QStringLiteral("two")});
        QCOMPARE(failureOf(ask(server, asking(QStringLiteral("p"), AiRequest::Quick))).code(), Code::AiNoModel);
        QCOMPARE(asked, 2); // "two", then "one", and no more

        FakeServer limited(429, errorSaying("rate_limit_error", "slow down"));
        OpenAiProvider busy(limited.url());
        busy.setTryAnotherModel(true);
        busy.setModels({.main = QStringLiteral("one"), .quick = QStringLiteral("two")});
        QCOMPARE(failureOf(ask(busy, asking(QStringLiteral("p"), AiRequest::Quick))).code(), Code::AiLimited);
        QCOMPARE(limited.requests, 1); // a limit is no better on another model

        // Nothing to try when the provider's own default was the one refused.
        QCOMPARE(busy.anotherModel(QString(), Failure(Code::AiNoModel, {"x", "y"})), std::nullopt);
        QCOMPARE(busy.anotherModel(QStringLiteral("two"), Failure(Code::AiNoModel, {"x", "y"})), std::optional(QStringLiteral("one")));
        QCOMPARE(busy.anotherModel(QStringLiteral("one"), Failure(Code::AiNoModel, {"x", "y"})), std::optional(QString()));
    }

    void aProgramThatRefusesAModelIsAskedWithoutIt() {
        QTemporaryDir folder;
        const QString picky = program(folder, QStringLiteral("picky"),
                                      "[ \"$1\" = --model ] && { echo \"unknown model $2\" >&2; exit 1; }\n"
                                      "printf 'answered by its default'\n");
        CommandProvider provider({picky});
        provider.setModelFlag(QStringLiteral("--model"));
        provider.setModels({.main = QStringLiteral("opux"), .quick = {}});
        provider.setTryAnotherModel(true);
        provider.setStreamed(true);
        QSignalSpy noted(&provider, &AiProvider::noted);
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QCOMPARE(answerOf(streamed.outcome), QStringLiteral("answered by its default"));
        QCOMPARE(streamed.pieces, QStringLiteral("answered by its default"));
        QCOMPARE(noted.count(), 1);
        QCOMPARE(noted.first().first().value<Failure>(), Failure(Code::AiModelToDefault, {"opux"}));
    }

    void noOtherModelOnceTheAnswerHasBegun() {
        QTemporaryDir folder;
        // Writes more than any refusal, then fails saying "model".
        const QString breaks = program(folder, QStringLiteral("breaks"),
                                       "i=0; while [ $i -lt 70 ]; do printf 'ten words '; i=$((i+1)); done\n"
                                       "/bin/sleep 0.2\n"
                                       "echo 'the model went away' >&2; exit 1\n");
        CommandProvider provider({breaks});
        provider.setModelVariables({}, QStringLiteral("THE_MODEL"));
        provider.setModels({.main = QStringLiteral("opux"), .quick = {}});
        provider.setTryAnotherModel(true);
        provider.setStreamed(true);
        QSignalSpy noted(&provider, &AiProvider::noted);
        const Streamed streamed = askStreamed(provider, asking(QStringLiteral("p")));
        QVERIFY(streamed.pieces.startsWith(QStringLiteral("ten words ")));
        QCOMPARE(failureOf(streamed.outcome).code(), Code::AiModelRefused);
        QCOMPARE(noted.count(), 0);
    }

    // ------------------------------------------------- more harnesses Omarchy names

    void grokAndPiRunWithTheirToolsOffAndReadThePromptFromAFile() {
        QTemporaryDir folder;
        // Each prints its arguments, and what is in a file one of them names.
        const QByteArray script =
            "for a in \"$@\"; do printf '[%s]' \"$a\"; f=\"${a#@}\"; [ -f \"$f\" ] && printf '{%s}' \"$(/bin/cat \"$f\")\"; done\n"
            "printf ' %s %s' \"$GROK_HOME\" \"$PWD\"\n";
        program(folder, QStringLiteral("grok"), script);
        program(folder, QStringLiteral("pi"), script);
        program(folder, QStringLiteral("omarchy-agent-account-home"), "printf '/accounts/%s\\n' \"$1\"\n");
        const OnlyOnPath path(folder.path());
        qunsetenv("GROK_HOME");

        const auto grok = Ai::agent(QStringLiteral("grok"));
        QVERIFY(grok);
        QCOMPARE(grok->name(), QStringLiteral("grok"));
        grok->setModels({.main = QStringLiteral("grok-4.6"), .quick = {}});
        const QString answer = answerOf(ask(*grok, asking(QStringLiteral("Words in."), AiRequest::Main, QStringLiteral("Be brief."))));
        static const QRegularExpression file(QStringLiteral("\\[[^\\]]*\\.md\\]"));
        QString plain = answer;
        plain.replace(file, QStringLiteral("[FILE]"));
        QVERIFY2(
            plain.startsWith(QStringLiteral("[--prompt-file][FILE]{Be brief.\n\nWords in.}[--output-format][plain][--permission-mode][plan]"
                                            "[--no-subagents][--model][grok-4.6][--disable-web-search] /accounts/grok ")),
            qPrintable(answer));
        QVERIFY2(!answer.contains(folder.path()), qPrintable(answer)); // an empty folder of its own

        const auto pi = Ai::agent(QStringLiteral("pi"));
        QVERIFY(pi);
        const QString piAnswer = answerOf(ask(*pi, asking(QStringLiteral("Words in."))));
        static const QRegularExpression atFile(QStringLiteral("\\[@[^\\]]*\\.md\\]"));
        QString piPlain = piAnswer;
        piPlain.replace(atFile, QStringLiteral("[@FILE]"));
        QVERIFY2(piPlain.startsWith(QStringLiteral("[-p][--no-session][--no-tools][--no-mcp][--no-extensions][--no-skills]"
                                                   "[--no-prompt-templates][--no-context-files][@FILE]{\n\nWords in.}  ")),
                 qPrintable(piAnswer));

        // The prompt's file is gone once the program is.
        static const QRegularExpression named(QStringLiteral("\\[@([^\\]]*\\.md)\\]"));
        QVERIFY(!QFile::exists(named.match(piAnswer).captured(1)));

        AiSettings settings;
        settings.provider = QStringLiteral("pi");
        QCOMPARE(Ai::provider(settings)->name(), QStringLiteral("pi"));
    }

    // ------------------------------------------------- what a request did, for a log

    void aRequestReportsWhatItDidAndNeverWhatItSaid() {
        FakeServer server(200, anthropicSays(QStringLiteral("12345")));
        AnthropicProvider provider(QStringLiteral("k"), server.url());
        QSignalSpy ended(&provider, &AiProvider::ended);
        AiRequest request = asking(QStringLiteral("1234"), AiRequest::Quick, QStringLiteral("12"));
        request.turns = {{.role = QStringLiteral("user"), .text = QStringLiteral("123")}};
        (void)ask(provider, request);
        QCOMPARE(ended.count(), 1);
        const auto report = ended.first().first().value<AiReport>();
        QCOMPARE(report.provider, QStringLiteral("anthropic"));
        QCOMPARE(report.model, QString::fromLatin1(AnthropicProvider::defaultQuick));
        QCOMPARE(report.tier, AiRequest::Quick);
        QCOMPARE(report.sent, qint64{9});
        QCOMPARE(report.received, qint64{5});
        QVERIFY(report.milliseconds >= 0);
        QVERIFY(!report.failure);

        FakeServer refusing(500, errorSaying("api_error", "it broke"));
        AnthropicProvider refused(QStringLiteral("k"), refusing.url());
        QSignalSpy failedEnded(&refused, &AiProvider::ended);
        (void)ask(refused, asking(QStringLiteral("p")));
        QCOMPARE(failedEnded.count(), 1);
        QCOMPARE(failedEnded.first().first().value<AiReport>().failure,
                 std::optional(Failure(Code::AiAnswered, {refusing.url(), "it broke"})));

        // A cancelled request says nothing, a report least of all.
        FakeServer silent(200, {}, true);
        OpenAiProvider waiting(silent.url());
        QSignalSpy none(&waiting, &AiProvider::ended);
        waiting.ask(asking(QStringLiteral("p")));
        QTRY_COMPARE_WITH_TIMEOUT(silent.requests, 1, patience);
        waiting.cancel();
        QTest::qWait(200);
        QCOMPARE(none.count(), 0);
    }

    void aBatchCountsItsConversations() {
        AiEstimate estimate;
        AiRequest request = asking(QStringLiteral("1234"));
        request.turns = {{.role = QStringLiteral("user"), .text = QStringLiteral("12345678")}};
        estimate.add(request);
        QCOMPARE(estimate.main.characters, qint64{12});
    }
};

SHELFKIT_TEST(AiProviderTests)
#include "aiprovider_tests.moc"
