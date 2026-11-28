#include "backend.h"
#include "library/itemservice.h"

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
    backend.addService<library::ItemService>();
}

} // namespace panbooru::backend
