#pragma once

namespace panbooru::core
{

/// Pure part of `gallery-scroll.ts` (`scrollGalleryToPost`): how far to scroll so the row
/// containing a post sits at the vertical center of the visible area below the search bar.
/// All arguments are in one coordinate space (the row's and the view's top/bottom edges; the
/// view top already includes the toolbar inset). Returns the amount to add to the scroll
/// position, or 0 when the row is within half a pixel of the center.
double galleryScrollDelta(double rowTop, double rowBottom, double viewTop, double viewBottom);

} // namespace panbooru::core
