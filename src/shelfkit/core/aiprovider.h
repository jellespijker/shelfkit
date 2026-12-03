#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <memory>

#include "failure.h"

class QNetworkReply;
class QTemporaryDir;

// A language model an app asks: a system text and a prompt in, words out.
// Where the model runs is one subclass each: a program that reads the prompt
// on standard input (an agent harness run for one answer, or a command of the
// person's own), the Anthropic API, or any server that speaks the OpenAI
// chat API.
//
// Nothing here logs or caches what is asked or answered. Whether a prompt may
// go to a computer that is not the person's own is the app's rule, asked
// before it calls the kit; `local()` is what it asks it by.
namespace shelfkit {

struct AiRequest {
    // What kind of work it is, which decides the model that does it. Main is
    // for what a person reads; quick is for reading and parsing into
    // structure, which a small, fast model does well and for far less.
    enum class Tier { Main, Quick };
    using enum Tier;

    QString system;
    QString prompt;
    Tier tier = Main;
    // A model named for this one request, over its tier's.
    QString model;
};

// The model each tier goes to, by the name the provider knows it under.
// Empty is the provider's own default for that tier.
struct AiModels {
    QString main;
    QString quick;

    bool operator==(const AiModels &) const = default;
};

class AiProvider : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // What to call it, such as "claude" or a server's address; the app words it.
    [[nodiscard]] virtual QString name() const = 0;
    // Whether what is asked stays on this computer.
    [[nodiscard]] virtual bool local() const = 0;
    // One request at a time: a second cancels the first, and a cancelled one
    // says nothing more.
    virtual void ask(const AiRequest &request) = 0;
    virtual void cancel() = 0;

    // The models the app chose for each tier.
    void setModels(const AiModels &models) { m_models = models; }
    [[nodiscard]] AiModels models() const { return m_models; }
    // What a tier goes to when the app chose nothing for it; for quick work,
    // nothing here means the main model.
    void setDefaults(const AiModels &defaults) { m_defaults = defaults; }
    [[nodiscard]] AiModels defaults() const { return m_defaults; }
    // The model this request goes to: the one it names, else its tier's
    // choice, else its tier's default; quick work with none of those goes to
    // the main model. Empty leaves it to the provider.
    [[nodiscard]] QString modelFor(const AiRequest &request) const;

    // How long a request may take before it is given up, in milliseconds.
    void setTimeout(int milliseconds) { m_timeout = milliseconds; }
    [[nodiscard]] int timeout() const { return m_timeout; }

signals:
    void answered(const QString &text);
    void failed(const shelfkit::Failure &failure);

private:
    AiModels m_models, m_defaults;
    int m_timeout = 180000;
};

// Any program that reads a prompt on standard input and writes its answer to
// standard output. It runs in an empty folder of its own, so a harness that
// reads files whatever it is told finds none.
class CommandProvider : public AiProvider {
    Q_OBJECT

public:
    // The program and its arguments; a command typed in an app's settings is
    // split the way a shell would, with QProcess::splitCommand.
    explicit CommandProvider(const QStringList &command, QObject *parent = nullptr);
    ~CommandProvider() override;

    // What to call it, when the program's file name isn't it.
    void setDisplayName(const QString &name) { m_name = name; }
    // How the program is told which model to use: this flag and the name go
    // before its last argument, which for some is where the prompt comes from.
    void setModelFlag(const QString &flag) { m_modelFlag = flag; }
    // For a program that has no such flag: the variables it is told the tier
    // ("main" or "quick") and the model in. Either may be empty.
    void setModelVariables(const QString &tier, const QString &model);
    void setEnvironment(const QString &variable, const QString &value) { m_environment.insert(variable, value); }

    [[nodiscard]] QString name() const override;
    [[nodiscard]] bool local() const override { return m_local; }
    // A command of the person's own may be a model on this computer; the app knows.
    void setLocal(bool local) { m_local = local; }
    void ask(const AiRequest &request) override;
    void cancel() override;

private:
    void finish(QProcess *process, int code, QProcess::ExitStatus status);

    QStringList m_command;
    QString m_name, m_modelFlag, m_tierVariable, m_modelVariable, m_model;
    QProcessEnvironment m_environment = QProcessEnvironment::systemEnvironment();
    bool m_local = false;
    QPointer<QProcess> m_process;
    std::unique_ptr<QTemporaryDir> m_folder;
};

// Claude through the Anthropic API.
class AnthropicProvider : public AiProvider {
    Q_OBJECT

public:
    static constexpr auto defaultMain = "claude-opus-5-5";
    static constexpr auto defaultQuick = "claude-haiku-5-5";

    explicit AnthropicProvider(const QString &apiKey, const QString &baseUrl = {}, QObject *parent = nullptr);
    ~AnthropicProvider() override;

    [[nodiscard]] QString name() const override { return QStringLiteral("anthropic"); }
    [[nodiscard]] bool local() const override { return false; }
    void ask(const AiRequest &request) override;
    void cancel() override;

private:
    QString m_apiKey, m_baseUrl, m_model;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
};

// Any server that speaks the OpenAI chat API: Ollama, llama.cpp's server,
// LM Studio, vLLM, or a hosted one. Pointed at this computer, nothing leaves it.
class OpenAiProvider : public AiProvider {
    Q_OBJECT

public:
    // `baseUrl` is the API's root, such as http://localhost:11434/v1.
    explicit OpenAiProvider(const QString &baseUrl, const QString &apiKey = {}, QObject *parent = nullptr);
    ~OpenAiProvider() override;

    [[nodiscard]] QString name() const override;
    [[nodiscard]] bool local() const override;
    void ask(const AiRequest &request) override;
    void cancel() override;

private:
    QString m_baseUrl, m_apiKey, m_model;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
};

namespace Ai {

// What a server said when it didn't answer, read once where it is received:
// {"error": {"message", "type" or "code"}}, as OpenAI and Anthropic write it,
// or a plain {"error": "..."}.
struct Reply {
    QString where;  // the server's address, as an app's sentences name it
    int status = 0; // its HTTP status; 0 when the network was the trouble
    bool timedOut = false;
    QString networkReason;
    QByteArray body;
    QString model; // the model it was asked for
};
[[nodiscard]] Failure ofServer(const Reply &reply);
// A program that stopped without an answer, and what it said instead. One
// that speaks of the model, when one was named, refused it.
[[nodiscard]] Failure ofProgram(const QString &name, const QString &model, const QString &said);
// Whether the failure is about which model was asked: only then may another
// model mend it. One about the network, a key or a limit would fail the same
// way again, on a dearer model.
[[nodiscard]] bool aboutTheModel(const Failure &failure);

// The first JSON object or array in an answer, whatever the model wrapped
// around it; empty when there is none.
[[nodiscard]] QByteArray extractJson(const QString &answer);

} // namespace Ai

} // namespace shelfkit
