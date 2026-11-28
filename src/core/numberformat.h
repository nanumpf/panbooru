#pragma once

#include <QString>

namespace panbooru::core
{

/// JavaScript `String(number)`: shortest round-trip digits, exponent form from 1e21 and below 1e-6.
QString jsNumberString(double value);

/// JavaScript `Number.prototype.toFixed` (ties round up, exact binary value), for non-negative
/// digits up to 20.
QString toFixedJs(double value, int digits);

/// `Intl.NumberFormat('en-US').format(value)`: comma grouping, at most three fraction digits.
QString formatCount(double value);

} // namespace panbooru::core
