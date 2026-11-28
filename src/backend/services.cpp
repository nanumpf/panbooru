#include "backend.h"
#include "media/mediaservices.h"

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
    installMediaServices(backend);
}

} // namespace panbooru::backend
