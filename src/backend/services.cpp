#include "backend.h"
#include "library/albumservice.h"
#include "library/itemservice.h"
#include "source/sourceservice.h"

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
    backend.addService<SourceService>();
    backend.addService<library::ItemService>();
    backend.addService<AlbumService>();
}

} // namespace panbooru::backend
