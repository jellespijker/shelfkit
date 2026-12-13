#pragma once

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtTypes>
#include <cstdint>
#include <utility>

// Why something the kit was asked couldn't be done, as a code and the words
// that fill it in (an address, a program's name, what a server said), never as
// a sentence: Omabook's ADR 0005, brought to the kit. The kit words nothing.
// Each app keeps its own table of sentences, in its own languages, and words a
// failure where it shows it; `codeName()` is what a log or a report goes by.
//
// The codes are those of the kit's parts. A code an app adds is in the app's
// own type; `Said` carries words from elsewhere, passed on as they were said.
namespace shelfkit {

class Failure {
    Q_GADGET

public:
    enum class Code : std::uint16_t {
        // Words from elsewhere (a server, a program), passed on as they were said: {words}.
        Said,

        // Choosing the language model (AiChoice).
        AiOff,          // {}: the app's settings say no model is to be asked
        AiNotSetUp,     // {}: automatic, and no harness is installed nor any key set
        AiNotInstalled, // {harness's id}: the one named isn't on PATH
        AiWantsKey,     // {where}: the API needs a key and none is set
        AiNoCommand,    // {}: a command of the person's own, and none is set

        // Asking it (AiProvider). "where" is a server's address, "name" a program's.
        // Whether another model is worth asking goes by these (aboutTheModel), never by the words.
        AiWontStart,       // {program}
        AiStopped,         // {name}: it ended without an answer, or was killed
        AiProgramSaid,     // {name, what it said}
        AiModelRefused,    // {name, model, what it said}: a program that wouldn't run the model named
        AiUnreachable,     // {where, the network's reason}
        AiTimedOut,        // {where}
        AiRefusedKey,      // {where}
        AiLimited,         // {where, what it said}: busy, or over a rate or a quota
        AiNoModel,         // {where, model}: the server has no model of that name
        AiAnswered,        // {where, what it said}: an error, in its own words
        AiError,           // {where, HTTP status}: an error, without words
        AiAnsweredNothing, // {name}

        // Said with `noted`: the request goes on (AiProvider::setTryAnotherModel).
        AiModelReplaced,  // {the model refused, the model asked instead}
        AiModelToDefault, // {the model refused}: the provider's own default is asked instead
    };
    Q_ENUM(Code)

    // An empty one says nothing; it is only there for Qt's containers and signals.
    Failure() = default;
    Failure(Code code, QStringList arguments, qint64 count = -1) : m_code(code), m_arguments(std::move(arguments)), m_count(count) {}
    explicit Failure(Code code) : m_code(code) {}
    [[nodiscard]] static Failure said(const QString &words) { return {Code::Said, {words}}; }

    [[nodiscard]] Code code() const { return m_code; }
    // The code's own name ("AiTimedOut"): what a log or a report tells it by, with none of its words.
    [[nodiscard]] QString codeName() const;
    [[nodiscard]] const QStringList &arguments() const { return m_arguments; }
    // The number a counted sentence stands for, or -1 when it counts nothing.
    [[nodiscard]] qint64 count() const { return m_count; }

    bool operator==(const Failure &) const = default;

private:
    Code m_code = Code::Said;
    QStringList m_arguments;
    qint64 m_count = -1;
};

} // namespace shelfkit

Q_DECLARE_METATYPE(shelfkit::Failure)
