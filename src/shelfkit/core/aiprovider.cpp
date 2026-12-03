#include "aiprovider.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <optional>

namespace shelfkit {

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
std::optional<Failure> problemOf(QNetworkReply *reply, const QString &where, const QString &model, QByteArray &body) {
    body = reply->isOpen() ? reply->readAll() : QByteArray();
    if (reply->error() == QNetworkReply::NoError)
        return std::nullopt;
    const QNetworkReply::NetworkError error = reply->error();
    return Ai::ofServer({.where = where,
                         .status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                         .timedOut = error == QNetworkReply::OperationCanceledError || error == QNetworkReply::TimeoutError,
                         .networkReason = reply->errorString(),
                         .body = body,
                         .model = model});
}

template <typename Reply> void drop(QPointer<Reply> &reply, QObject *owner) {
    if (!reply)
        return;
    reply->disconnect(owner);
    reply->abort();
    reply->deleteLater();
    reply = nullptr;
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

void CommandProvider::cancel() {
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
        delete m_process;
    }
    m_folder.reset();
}

void CommandProvider::ask(const AiRequest &request) {
    cancel();
    if (m_command.isEmpty()) {
        emit failed(Failure(Failure::Code::AiNoCommand));
        return;
    }
    m_model = modelFor(request);
    QStringList arguments = m_command.mid(1);
    if (!m_modelFlag.isEmpty() && !m_model.isEmpty()) {
        const qsizetype at = qMax<qsizetype>(0, arguments.size() - 1);
        arguments.insert(at, m_model);
        arguments.insert(at, m_modelFlag);
    }
    QProcessEnvironment environment = m_environment;
    if (!m_tierVariable.isEmpty())
        environment.insert(m_tierVariable, request.tier == AiRequest::Quick ? QStringLiteral("quick") : QStringLiteral("main"));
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
        emit failed(Failure(Failure::Code::AiWontStart, {m_command.first()}));
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) { finish(process, code, status); });
    process->start(m_command.first(), arguments);
    process->write((request.system + u"\n\n" + request.prompt).toUtf8());
    process->closeWriteChannel();
}

void CommandProvider::finish(QProcess *process, int code, QProcess::ExitStatus status) {
    if (process != m_process)
        return;
    m_process = nullptr;
    process->deleteLater();
    m_folder.reset();
    const QString answer = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
    if (status == QProcess::NormalExit && code == 0 && !answer.isEmpty()) {
        emit answered(answer);
        return;
    }
    if (status != QProcess::NormalExit) {
        emit failed(Failure(Failure::Code::AiStopped, {name()}));
        return;
    }
    QString said = QString::fromUtf8(process->readAllStandardError()).trimmed();
    if (said.isEmpty())
        said = answer;
    if (said.isEmpty()) {
        emit failed(code == 0 ? Failure(Failure::Code::AiAnsweredNothing, {name()}) : Failure(Failure::Code::AiStopped, {name()}));
        return;
    }
    emit failed(Ai::ofProgram(name(), m_model, said.right(400)));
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
    m_model = modelFor(request);
    QNetworkRequest http = jsonRequest(QUrl(m_baseUrl + u"/v1/messages"), timeout());
    http.setRawHeader("x-api-key", m_apiKey.toUtf8());
    http.setRawHeader("anthropic-version", "2023-06-01");
    QJsonObject body{{"model", m_model},
                     {"max_tokens", maxAnswerTokens},
                     {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", request.prompt}}}}};
    if (!request.system.isEmpty())
        body["system"] = request.system;
    QNetworkReply *reply = m_network.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_reply)
            return;
        m_reply = nullptr;
        reply->deleteLater();
        QByteArray body;
        if (const auto problem = problemOf(reply, m_baseUrl, m_model, body)) {
            emit failed(*problem);
            return;
        }
        QString text;
        for (const QJsonValue &block : QJsonDocument::fromJson(body).object().value("content").toArray()) {
            if (block.toObject().value("type").toString() == QLatin1String("text"))
                text += block.toObject().value("text").toString();
        }
        text = text.trimmed();
        if (text.isEmpty())
            emit failed(Failure(Failure::Code::AiAnsweredNothing, {name()}));
        else
            emit answered(text);
    });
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
    m_model = modelFor(request);
    QNetworkRequest http = jsonRequest(QUrl(m_baseUrl + u"/chat/completions"), timeout());
    if (!m_apiKey.isEmpty())
        http.setRawHeader("Authorization", "Bearer " + m_apiKey.toUtf8());
    QJsonArray messages;
    if (!request.system.isEmpty())
        messages.append(QJsonObject{{"role", "system"}, {"content", request.system}});
    messages.append(QJsonObject{{"role", "user"}, {"content", request.prompt}});
    QJsonObject body{{"messages", messages}, {"stream", false}};
    if (!m_model.isEmpty())
        body["model"] = m_model;
    QNetworkReply *reply = m_network.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_reply)
            return;
        m_reply = nullptr;
        reply->deleteLater();
        QByteArray body;
        if (const auto problem = problemOf(reply, m_baseUrl, m_model, body)) {
            emit failed(*problem);
            return;
        }
        const QString text = QJsonDocument::fromJson(body)
                                 .object()
                                 .value("choices")
                                 .toArray()
                                 .at(0)
                                 .toObject()
                                 .value("message")
                                 .toObject()
                                 .value("content")
                                 .toString()
                                 .trimmed();
        if (text.isEmpty())
            emit failed(Failure(Failure::Code::AiAnsweredNothing, {name()}));
        else
            emit answered(text);
    });
}

// ------------------------------------------------------------------ failures

namespace Ai {

Failure ofServer(const Reply &reply) {
    using Code = Failure::Code;
    if (reply.timedOut)
        return {Code::AiTimedOut, {reply.where}};
    if (reply.status == 0)
        return {Code::AiUnreachable, {reply.where, reply.networkReason}};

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
