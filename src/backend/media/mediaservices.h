#pragma once

#include "backend/backend.h"

namespace panbooru::backend
{

/// Installs the media services: OriginalStore, MediaStreamServer, DerivativeService, JobService (original download
/// queue) and ExportService, in dependency order. Called from `installServices`.
void installMediaServices(Backend &backend);

} // namespace panbooru::backend
