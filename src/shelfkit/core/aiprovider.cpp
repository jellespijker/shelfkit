#include "aiprovider.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUrl>
#include <optional>

namespace shelfkit {

using namespace Qt::StringLiterals;

namespace {

constexpr int maxAnswerTokens = 8000;

// Nothing asked or answered is kept anywhere on the way: not in a cache, not
// on disk.
QNetworkRequest jsonRequest(const QUrl &url, int timeout) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(timeout);
    return request;
}

// What a finished reply says when it isn't an answer; nothing when it is one.
std::optional<Failure> problemOf(QNetworkReply *reply, const QString &where, const QString &model, const QString &key, QByteArray &body) {
    body = reply->isOpen() ? reply->readAll() : QByteArray();
    if (reply->error() == QNetworkReply::NoError)
        return std::nullopt;
    const QNetworkReply::NetworkError error = reply->error();
    return Ai::ofServer({.where = where,
                         .status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                         .timedOut = error == QNetworkReply::OperationCanceledError || error == QNetworkReply::TimeoutError,
                         .networkReason = reply->errorString(),
                         .body = body,
                         .model = model,
                         .key = key});
}

template <typename Reply> void drop(QPointer<Reply> &reply, QObject *owner) {
    if (!reply)
        return;
    reply->disconnect(owner);
    reply->abort();
    reply->deleteLater();
    reply = nullptr;
}

// What is sent before the answer: the system text, the turns and the prompt.
qint64 charactersOf(const AiRequest &request) {
    qint64 characters = request.system.size() + request.prompt.size();
    for (const AiTurn &turn : request.turns)
        characters += turn.text.size();
    return characters;
}

// The turns, then the prompt, as an API's messages. A prompt goes last unless
// it is empty and the conversation already ends with the person's turn.
QJsonArray messagesOf(const AiRequest &request) {
    QJsonArray messages;
    for (const AiTurn &turn : request.turns)
        messages.append(QJsonObject{{"role", turn.role}, {"content", turn.text}});
    if (!request.prompt.isEmpty() || request.turns.isEmpty())
        messages.append(QJsonObject{{"role", "user"}, {"content", request.prompt}});
    return messages;
}

// A program reads one text: the system text, then the conversation, each turn
// under who said it, then the prompt. With no turns, as it always was.
QString promptOf(const AiRequest &request) {
    if (request.turns.isEmpty())
        return request.system + u"\n\n" + request.prompt;
    QString prompt = request.system;
    const auto add = [&prompt](const QString &role, const QString &text) {
        prompt += (role == QLatin1String("assistant") ? u"\n\nAssistant:\n"_s : u"\n\nUser:\n"_s) + text;
    };
    for (const AiTurn &turn : request.turns)
        add(turn.role, turn.text);
    if (!request.prompt.isEmpty())
        add(QStringLiteral("user"), request.prompt);
    return prompt;
}

// Server-sent events: each `data:` line of what came, whole lines only; the
// rest waits in `buffer` for more.
QList<QByteArray> eventsIn(QByteArray &buffer) {
    QList<QByteArray> events;
    for (qsizetype end = buffer.indexOf('\n'); end >= 0; end = buffer.indexOf('\n')) {
        const QByteArray line = buffer.left(end).trimmed();
        buffer.remove(0, end + 1);
        if (line.startsWith("data:"))
            events.append(line.mid(5).trimmed());
    }
    return events;
}

// An error sent as a plain body rather than as events is kept up to this much.
constexpr qsizetype mostErrorBody = 65536;

// What a streamed reply says when it isn't an answer, once it has ended:
// the body it sent instead of events, or an error event inside them.
std::optional<Failure> problemOfStream(QNetworkReply *reply, const QString &where, const QString &model, const QString &key,
                                       const QByteArray &body, const QByteArray &streamError) {
    const QNetworkReply::NetworkError error = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (error == QNetworkReply::NoError && streamError.isEmpty())
        return std::nullopt;
    Ai::Reply said{.where = where,
                   .status = status,
                   .timedOut = error == QNetworkReply::OperationCanceledError || error == QNetworkReply::TimeoutError,
                   .networkReason = reply->errorString(),
                   .body = error == QNetworkReply::NoError ? streamError : body,
                   .model = model,
                   .key = key};
    // Cut off on its way after it began: the network's doing.
    if (error != QNetworkReply::NoError && status == 200)
        said.status = 0;
    return Ai::ofServer(said);
}

QString withoutTrailingSlashes(QString url) {
    while (url.endsWith(u'/'))
        url.chop(1);
    return url;
}

} // namespace

QString AiProvider::modelFor(const AiRequest &request) const {
    if (!request.model.isEmpty())
        return request.model;
    if (request.tier == AiRequest::Quick) {
        if (!m_models.quick.isEmpty())
            return m_models.quick;
        if (!m_defaults.quick.isEmpty())
            return m_defaults.quick;
    }
    return m_models.main.isEmpty() ? m_defaults.main : m_models.main;
}

std::optional<QString> AiProvider::anotherModel(const QString &refused, const Failure &failure) const {
    if (refused.isEmpty() || !Ai::aboutTheModel(failure))
        return std::nullopt;
    if (!m_models.main.isEmpty() && refused != m_models.main)
        return m_models.main;
    if (m_defaults.main == refused)
        return std::nullopt;
    return m_defaults.main;
}

void AiProvider::begin(const AiRequest &request, const QString &model) {
    if (!m_retrying) {
        // A new request; another model for the same one keeps its clock.
        m_retried = false;
        m_began = QDateTime::currentMSecsSinceEpoch();
        m_report = {.provider = name(),
                    .model = {},
                    .tier = request.tier,
                    .sent = charactersOf(request),
                    .received = 0,
                    .milliseconds = 0,
                    .failure = {}};
    }
    m_retrying = false;
    m_report.model = model;
    m_report.received = 0;
    m_wrote = false;
}

void AiProvider::write(const QString &piece) {
    if (piece.isEmpty())
        return;
    m_report.received += piece.size();
    if (!m_streamed)
        return;
    m_wrote = true;
    emit delta(piece);
}

void AiProvider::answer(const QString &text) {
    AiReport report = m_report;
    report.milliseconds = QDateTime::currentMSecsSinceEpoch() - m_began;
    emit ended(report);
    emit answered(text.trimmed());
}

void AiProvider::fail(const Failure &failure) {
    AiReport report = m_report;
    report.milliseconds = QDateTime::currentMSecsSinceEpoch() - m_began;
    report.failure = failure;
    emit ended(report);
    emit failed(failure);
}

std::optional<QString> AiProvider::retryAfter(const QString &refused, const Failure &failure) {
    if (!m_tryAnother || m_retried || m_wrote)
        return std::nullopt;
    const auto instead = anotherModel(refused, failure);
    if (!instead)
        return std::nullopt;
    m_retried = m_retrying = true;
    const bool theDefault = m_models.main.isEmpty() || refused == m_models.main;
    emit noted(theDefault ? Failure(Failure::Code::AiModelToDefault, {refused})
                          : Failure(Failure::Code::AiModelReplaced, {refused, *instead}));
    return instead;
}

// ---------------------------------------------------------------- command

CommandProvider::CommandProvider(const QStringList &command, QObject *parent) : AiProvider(parent), m_command(command) {}

CommandProvider::~CommandProvider() { cancel(); }

void CommandProvider::setModelVariables(const QString &tier, const QString &model) {
    m_tierVariable = tier;
    m_modelVariable = model;
}

QString CommandProvider::name() const {
    if (!m_name.isEmpty() || m_command.isEmpty())
        return m_name;
    return QFileInfo(m_command.first()).fileName();
}

void CommandProvider::drop() {
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
        delete m_process;
    }
    m_folder.reset();
    m_promptFile.reset();
}

void CommandProvider::cancel() { drop(); }

void CommandProvider::ask(const AiRequest &request) {
    cancel();
    m_request = request;
    m_prompt = promptOf(request);
    if (m_command.isEmpty()) {
        begin(request, {});
        fail(Failure(Failure::Code::AiNoCommand));
        return;
    }
    start(modelFor(request));
}

void CommandProvider::start(const QString &model) {
    drop();
    m_model = model;
    m_answer.clear();
    m_given = 0;
    begin(m_request, m_model);
    QStringList arguments = m_command.mid(1);
    if (!m_modelFlag.isEmpty() && !m_model.isEmpty()) {
        const qsizetype at = qMax<qsizetype>(0, arguments.size() - 1);
        arguments.insert(at, m_model);
        arguments.insert(at, m_modelFlag);
    }
    const QString placeholder = QStringLiteral("{prompt-file}");
    for (QString &argument : arguments) {
        if (!argument.contains(placeholder))
            continue;
        if (!m_promptFile) {
            // Named .md, so a harness that goes by the extension reads it as text.
            m_promptFile = std::make_unique<QTemporaryFile>(QDir::tempPath() + u"/shelfkit-prompt-XXXXXX.md");
            if (!m_promptFile->open() || m_promptFile->write(m_prompt.toUtf8()) < 0 || !m_promptFile->flush()) {
                m_promptFile.reset();
                fail(Failure(Failure::Code::AiWontStart, {m_command.first()}));
                return;
            }
        }
        argument.replace(placeholder, m_promptFile->fileName());
    }
    QProcessEnvironment environment = m_environment;
    if (!m_tierVariable.isEmpty())
        environment.insert(m_tierVariable, m_request.tier == AiRequest::Quick ? QStringLiteral("quick") : QStringLiteral("main"));
    if (!m_modelVariable.isEmpty())
        environment.insert(m_modelVariable, m_model);

    m_folder = std::make_unique<QTemporaryDir>();
    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessEnvironment(environment);
    if (m_folder->isValid())
        process->setWorkingDirectory(m_folder->path());
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || process != m_process)
            return;
        m_process = nullptr;
        process->deleteLater();
        m_folder.reset();
        m_promptFile.reset();
        fail(Failure(Failure::Code::AiWontStart, {m_command.first()}));
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] { read(process); });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) { finish(process, code, status); });
    process->start(m_command.first(), arguments);
    if (!m_promptFile)
        process->write(m_prompt.toUtf8());
    process->closeWriteChannel();
}

// Longer than any refusal a harness says on standard output: an answer.
constexpr qsizetype longestRefusal = 600;

void CommandProvider::read(QProcess *process) {
    if (process != m_process)
        return;
    m_answer += QString::fromUtf8(process->readAllStandardOutput());
    if (m_model.isEmpty() || m_given > 0 || m_answer.size() > longestRefusal) {
        write(m_answer.mid(m_given));
        m_given = m_answer.size();
    }
}

void CommandProvider::finish(QProcess *process, int code, QProcess::ExitStatus status) {
    if (process != m_process)
        return;
    read(process);
    m_process = nullptr;
    process->deleteLater();
    m_folder.reset();
    m_promptFile.reset();
    const QString answered = m_answer.trimmed();
    if (status == QProcess::NormalExit && code == 0 && !answered.isEmpty()) {
        write(m_answer.mid(m_given));
        answer(m_answer);
        return;
    }
    if (status != QProcess::NormalExit) {
        fail(Failure(Failure::Code::AiStopped, {name()}));
        return;
    }
    QString said = QString::fromUtf8(process->readAllStandardError()).trimmed();
    if (said.isEmpty())
        said = answered;
    if (said.isEmpty()) {
        fail(code == 0 ? Failure(Failure::Code::AiAnsweredNothing, {name()}) : Failure(Failure::Code::AiStopped, {name()}));
        return;
    }
    const Failure problem = Ai::ofProgram(name(), m_model, said.right(400));
    if (const auto next = retryAfter(m_model, problem)) {
        start(*next);
        return;
    }
    fail(problem);
}

// ---------------------------------------------------------------- Anthropic

AnthropicProvider::AnthropicProvider(const QString &apiKey, const QString &baseUrl, QObject *parent)
    : AiProvider(parent), m_apiKey(apiKey),
      m_baseUrl(baseUrl.isEmpty() ? QStringLiteral("https://api.anthropic.com") : withoutTrailingSlashes(baseUrl)) {
    setDefaults({.main = QString::fromLatin1(defaultMain), .quick = QString::fromLatin1(defaultQuick)});
}

AnthropicProvider::~AnthropicProvider() { cancel(); }

void AnthropicProvider::cancel() { drop(m_reply, this); }

void AnthropicProvider::ask(const AiRequest &request) {
    cancel();
    m_request = request;
    send(modelFor(request));
}

void AnthropicProvider::send(const QString &model) {
    m_model = model;
    begin(m_request, m_model);
    QNetworkRequest http = jsonRequest(QUrl(m_baseUrl + u"/v1/messages"), timeout());
    http.setRawHeader("x-api-key", m_apiKey.toUtf8());
    http.setRawHeader("anthropic-version", "2023-06-01");
    QJsonObject body{{"model", m_model}, {"max_tokens", maxAnswerTokens}, {"messages", messagesOf(m_request)}};
    if (!m_request.system.isEmpty())
        body["system"] = m_request.system;
    if (streamed())
        body["stream"] = true;
    m_buffer.clear();
    m_body.clear();
    m_answer.clear();
    m_streamError.clear();
    QNetworkReply *reply = m_network.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    if (streamed())
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] { read(reply); });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { done(reply); });
}

// The event stream: the answer in `content_block_delta` events, and an
// `error` event when it breaks off.
void AnthropicProvider::read(QNetworkReply *reply) {
    if (reply != m_reply)
        return;
    const QByteArray chunk = reply->readAll();
    if (m_body.size() < mostErrorBody)
        m_body += chunk;
    m_buffer += chunk;
    for (const QByteArray &data : eventsIn(m_buffer)) {
        const QJsonObject event = QJsonDocument::fromJson(data).object();
        const QString type = event.value("type").toString();
        if (type == QLatin1String("content_block_delta")) {
            const QJsonObject change = event.value("delta").toObject();
            if (change.value("type").toString() == QLatin1String("text_delta")) {
                const QString piece = change.value("text").toString();
                m_answer += piece;
                write(piece);
            }
        } else if (type == QLatin1String("error")) {
            m_streamError = data;
        }
    }
}

void AnthropicProvider::done(QNetworkReply *reply) {
    if (reply != m_reply)
        return;
    std::optional<Failure> problem;
    QString text;
    if (streamed()) {
        read(reply);
        problem = problemOfStream(reply, m_baseUrl, m_model, m_apiKey, m_body, m_streamError);
        text = m_answer;
    } else {
        QByteArray body;
        problem = problemOf(reply, m_baseUrl, m_model, m_apiKey, body);
        for (const QJsonValue &block : QJsonDocument::fromJson(body).object().value("content").toArray()) {
            if (block.toObject().value("type").toString() == QLatin1String("text"))
                text += block.toObject().value("text").toString();
        }
    }
    m_reply = nullptr;
    reply->deleteLater();
    if (problem) {
        if (const auto next = retryAfter(m_model, *problem)) {
            send(*next);
            return;
        }
        fail(*problem);
        return;
    }
    if (text.trimmed().isEmpty()) {
        fail(Failure(Failure::Code::AiAnsweredNothing, {name()}));
        return;
    }
    if (!streamed())
        write(text);
    answer(text);
}

// ------------------------------------------------------- OpenAI-compatible

OpenAiProvider::OpenAiProvider(const QString &baseUrl, const QString &apiKey, QObject *parent)
    : AiProvider(parent), m_baseUrl(withoutTrailingSlashes(baseUrl)), m_apiKey(apiKey) {}

OpenAiProvider::~OpenAiProvider() { cancel(); }

QString OpenAiProvider::name() const { return QUrl(m_baseUrl).host(); }

bool OpenAiProvider::local() const {
    const QString host = QUrl(m_baseUrl).host();
    return host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1") || host == QLatin1String("::1");
}

void OpenAiProvider::cancel() { drop(m_reply, this); }

void OpenAiProvider::ask(const AiRequest &request) {
    cancel();
    m_request = request;
    send(modelFor(request));
}

void OpenAiProvider::send(const QString &model) {
    m_model = model;
    begin(m_request, m_model);
    QNetworkRequest http = jsonRequest(QUrl(m_baseUrl + u"/chat/completions"), timeout());
    if (!m_apiKey.isEmpty())
        http.setRawHeader("Authorization", "Bearer " + m_apiKey.toUtf8());
    QJsonArray messages = messagesOf(m_request);
    if (!m_request.system.isEmpty())
        messages.prepend(QJsonObject{{"role", "system"}, {"content", m_request.system}});
    QJsonObject body{{"messages", messages}, {"stream", streamed()}};
    if (!m_model.isEmpty())
        body["model"] = m_model;
    // The chat API's way to ask for a shape; Ollama, llama.cpp's server and
    // vLLM hold the model to it as OpenAI does.
    if (!m_request.format.isEmpty())
        body["response_format"] =
            QJsonObject{{"type", "json_schema"}, {"json_schema", QJsonObject{{"name", "answer"}, {"schema", m_request.format}}}};
    m_buffer.clear();
    m_body.clear();
    m_answer.clear();
    m_streamError.clear();
    QNetworkReply *reply = m_network.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    if (streamed())
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] { read(reply); });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { done(reply); });
}

// Each `data:` line is a chunk of the answer, `data: [DONE]` ends it, and one
// with an "error" says why it broke off.
void OpenAiProvider::read(QNetworkReply *reply) {
    if (reply != m_reply)
        return;
    const QByteArray chunk = reply->readAll();
    if (m_body.size() < mostErrorBody)
        m_body += chunk;
    m_buffer += chunk;
    for (const QByteArray &data : eventsIn(m_buffer)) {
        if (data == "[DONE]")
            continue;
        const QJsonObject event = QJsonDocument::fromJson(data).object();
        if (event.contains("error")) {
            m_streamError = data;
            continue;
        }
        const QString piece = event.value("choices").toArray().at(0).toObject().value("delta").toObject().value("content").toString();
        m_answer += piece;
        write(piece);
    }
}

void OpenAiProvider::done(QNetworkReply *reply) {
    if (reply != m_reply)
        return;
    std::optional<Failure> problem;
    QString text;
    if (streamed()) {
        read(reply);
        problem = problemOfStream(reply, m_baseUrl, m_model, m_apiKey, m_body, m_streamError);
        text = m_answer;
    } else {
        QByteArray body;
        problem = problemOf(reply, m_baseUrl, m_model, m_apiKey, body);
        text = QJsonDocument::fromJson(body)
                   .object()
                   .value("choices")
                   .toArray()
                   .at(0)
                   .toObject()
                   .value("message")
                   .toObject()
                   .value("content")
                   .toString();
    }
    m_reply = nullptr;
    reply->deleteLater();
    if (problem) {
        if (const auto next = retryAfter(m_model, *problem)) {
            send(*next);
            return;
        }
        fail(*problem);
        return;
    }
    if (text.trimmed().isEmpty()) {
        fail(Failure(Failure::Code::AiAnsweredNothing, {name()}));
        return;
    }
    if (!streamed())
        write(text);
    answer(text);
}

// ------------------------------------------------------------------ failures

namespace {

// A key shorter than this is no secret worth blanking words for.
constexpr qsizetype shortestKey = 6;

// Some servers say the key back to whoever used it, and an app may log or show
// what they said: the key is blanked before it leaves (#8, as Omabook's #329).
QString withoutThe(const QString &key, QString said) {
    if (key.size() >= shortestKey)
        said.replace(key, u"***"_s);
    return said;
}

} // namespace

namespace Ai {

Failure ofServer(const Reply &reply) {
    using Code = Failure::Code;
    if (reply.timedOut)
        return {Code::AiTimedOut, {reply.where}};
    if (reply.status == 0)
        return {Code::AiUnreachable, {reply.where, withoutThe(reply.key, reply.networkReason)}};

    const QJsonValue error = QJsonDocument::fromJson(reply.body).object().value("error");
    QString message, kind;
    if (error.isObject()) {
        message = error.toObject().value("message").toString();
        kind = error.toObject().value("type").toString();
        if (kind.isEmpty())
            kind = error.toObject().value("code").toVariant().toString();
    } else {
        message = error.toString();
    }
    message = withoutThe(reply.key, message);

    if (reply.status == 401 || reply.status == 403)
        return {Code::AiRefusedKey, {reply.where}};
    if (reply.status == 429 || reply.status == 529 || kind.contains(u"rate_limit") || kind.contains(u"overloaded"))
        return {Code::AiLimited, {reply.where, message}};
    const bool namesTheModel = !reply.model.isEmpty() && (message.contains(reply.model) || kind.contains(u"model"));
    if (reply.status == 404 && (namesTheModel || kind == QLatin1String("not_found_error") || message.contains(u"model")))
        return {Code::AiNoModel, {reply.where, reply.model}};
    if (reply.status == 400 && namesTheModel)
        return {Code::AiNoModel, {reply.where, reply.model}};
    if (!message.isEmpty())
        return {Code::AiAnswered, {reply.where, message}};
    return {Code::AiError, {reply.where, QString::number(reply.status)}};
}

Failure ofProgram(const QString &name, const QString &model, const QString &said) {
    static const QRegularExpression aboutAModel(QStringLiteral("\\bmodel\\b"), QRegularExpression::CaseInsensitiveOption);
    if (!model.isEmpty() && (said.contains(model, Qt::CaseInsensitive) || aboutAModel.match(said).hasMatch()))
        return {Failure::Code::AiModelRefused, {name, model, said}};
    return {Failure::Code::AiProgramSaid, {name, said}};
}

bool aboutTheModel(const Failure &failure) {
    return failure.code() == Failure::Code::AiNoModel || failure.code() == Failure::Code::AiModelRefused;
}

QByteArray extractJson(const QString &answer) {
    // The first opening bracket to its partner, minding strings.
    static const QRegularExpression opening(QStringLiteral("[\\[{]"));
    const qsizetype start = answer.indexOf(opening);
    if (start < 0)
        return {};
    int depth = 0;
    bool inString = false, escaped = false;
    for (qsizetype i = start; i < answer.size(); ++i) {
        const QChar c = answer[i];
        if (inString) {
            if (escaped)
                escaped = false;
            else if (c == u'\\')
                escaped = true;
            else if (c == u'"')
                inString = false;
        } else if (c == u'"') {
            inString = true;
        } else if (c == u'{' || c == u'[') {
            ++depth;
        } else if (c == u'}' || c == u']') {
            if (--depth == 0)
                return answer.mid(start, i - start + 1).toUtf8();
        }
    }
    return {};
}

} // namespace Ai

} // namespace shelfkit
