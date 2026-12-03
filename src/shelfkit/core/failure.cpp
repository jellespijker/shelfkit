#include "failure.h"

#include <QMetaEnum>

namespace shelfkit {

QString Failure::codeName() const { return QString::fromLatin1(QMetaEnum::fromType<Code>().valueToKey(static_cast<int>(m_code))); }

} // namespace shelfkit
