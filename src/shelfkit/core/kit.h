#pragma once

#include <QString>

// Stands in until the kit's first part lands (the graph's layout, #2), so
// shelfkit_core has a source to compile and its tests something to call.
// Remove it then.
namespace shelfkit {

// The kit's name, as an app might show it among what it is built from.
[[nodiscard]] QString kitName();

} // namespace shelfkit
