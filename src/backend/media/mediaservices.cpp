#include "mediaservices.h"

#include "backend/jobs/exportservice.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/streamserver.h"

namespace panbooru::backend
{

void installMediaServices(Backend &backend)
{
    backend.addService<OriginalStore>();
    backend.addService<MediaStreamServer>();
    backend.addService<DerivativeService>();
    backend.addService<JobService>();
    backend.addService<ExportService>();
}

} // namespace panbooru::backend
