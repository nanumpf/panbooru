package org.panbooru.core.library

/** Qt's `QChar::isSpace`: separators plus tab, LF, VT, FF, CR and U+0085. */
internal fun isQtSpace(c: Char): Boolean = when (Character.getType(c).toByte()) {
    Character.SPACE_SEPARATOR, Character.LINE_SEPARATOR, Character.PARAGRAPH_SEPARATOR -> true
    else -> c.code in 0x09..0x0d || c.code == 0x85
}

/** Qt's `QString::trimmed`. */
internal fun qtTrim(s: String): String = s.trim { isQtSpace(it) }

/** ECMAScript WhiteSpace and LineTerminator: what `\s` and `String.prototype.trim` use. */
internal fun isJsSpace(c: Char): Boolean = when (c.code) {
    0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x20, 0xa0, 0x1680, 0x2028, 0x2029, 0x202f, 0x205f, 0x3000, 0xfeff -> true
    else -> c.code in 0x2000..0x200a
}
