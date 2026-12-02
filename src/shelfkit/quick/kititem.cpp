#include "shelfkit/quick/kititem.h"

#include "shelfkit/core/kit.h"

namespace shelfkit {

QString KitItem::kitName() const
{
    return shelfkit::kitName();
}

} // namespace shelfkit
