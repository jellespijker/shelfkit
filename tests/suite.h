#pragma once

#include <QObject>

#include <functional>
#include <memory>
#include <vector>

// One test binary per target, however many files of tests it grows: a file
// defines a QObject with its test functions as private slots and ends with
// SHELFKIT_TEST(TheClass) and its own #include "<file>.moc"; tests/main.cpp
// runs every class so named.
namespace shelfkit::tests {

using Suite = std::function<std::unique_ptr<QObject>()>;

std::vector<Suite> &suites();

struct Registered {
    explicit Registered(Suite suite) { suites().push_back(std::move(suite)); }
};

} // namespace shelfkit::tests

#define SHELFKIT_TEST(Class)                                                                                                               \
    static const shelfkit::tests::Registered registered##Class{[] -> std::unique_ptr<QObject> { return std::make_unique<Class>(); }};
