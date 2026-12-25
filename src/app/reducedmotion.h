#pragma once

namespace panbooru::app
{

/// True when the system asks apps to reduce motion (macOS: Accessibility > Display > Reduce
/// motion). Asked fresh on every call; false where the platform has no such setting we can read.
/// `PANBOORU_REDUCED_MOTION=0` or `1` answers instead of the system: the tests set 0, since they
/// measure motion and a machine may have it reduced (GitHub's macOS runners do).
bool systemReducedMotion();

} // namespace panbooru::app
