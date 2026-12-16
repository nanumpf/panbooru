#pragma once

#include <QString>

namespace panbooru::core
{

/// Gelbooru HTML-escapes tag names in a post's `tags` field (`girls&#039;_frontline`), while its
/// tag API answers with the plain name. Decodes `&#NN;`, `&#xHH;`, `&amp;`, `&quot;`, `&apos;`,
/// `&lt;` and `&gt;`; anything else is left as it is. A native addition: the legacy server stored
/// the escaped names.
QString decodeEntities(const QString &text);

} // namespace panbooru::core
