#pragma once

namespace panbooru::app
{

/// True when the system asks apps to reduce motion (macOS: Accessibility > Display > Reduce
/// motion). Asked fresh on every call; false where the platform has no such setting we can read.
bool systemReducedMotion();

} // namespace panbooru::app
