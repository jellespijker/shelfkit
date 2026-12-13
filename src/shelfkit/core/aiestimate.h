#pragma once

#include <QtTypes>

#include "aiprovider.h"

// What a batch of requests would cost, before any is sent: the app counts in
// what it would ask, and shows the sum to the person, who says yes or no.
// Tokens are counted roughly, four characters to one, as Omabook always has;
// what they cost is the app's to know, by the prices it is given.
namespace shelfkit {

struct AiEstimate {
    struct Count {
        int requests = 0;
        qint64 characters = 0;
    };
    Count main, quick;
    // Tokens every request carries beyond what is counted in, such as
    // instructions an app adds when it sends it.
    qint64 overhead = 0;

    static constexpr int charactersPerToken = 4;

    // One request as it would be sent.
    void add(const AiRequest &request) {
        qint64 characters = request.system.size() + request.prompt.size();
        for (const AiTurn &turn : request.turns)
            characters += turn.text.size();
        add(request.tier, characters);
    }
    // Requests of a tier that would send so many characters between them.
    void add(AiRequest::Tier tier, qint64 characters, int requests = 1) {
        Count &count = tier == AiRequest::Quick ? quick : main;
        count.requests += requests;
        count.characters += characters;
    }

    [[nodiscard]] int requests() const { return main.requests + quick.requests; }
    [[nodiscard]] qint64 tokens(AiRequest::Tier tier) const {
        const Count &count = tier == AiRequest::Quick ? quick : main;
        return (count.characters + charactersPerToken - 1) / charactersPerToken + count.requests * overhead;
    }
    [[nodiscard]] qint64 tokens() const { return tokens(AiRequest::Main) + tokens(AiRequest::Quick); }

    // What each tier's model asks per million tokens sent, in whatever money
    // the app shows.
    struct Prices {
        double main = 0;
        double quick = 0;
    };
    [[nodiscard]] double cost(const Prices &prices) const {
        return (static_cast<double>(tokens(AiRequest::Main)) * prices.main + static_cast<double>(tokens(AiRequest::Quick)) * prices.quick)
               / 1e6;
    }
};

} // namespace shelfkit
