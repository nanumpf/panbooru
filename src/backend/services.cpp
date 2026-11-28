#include "backend.h"
<<<<<<< HEAD
#include "source/sourceservice.h"
=======
#include "library/itemservice.h"
>>>>>>> worktree-agent-a8bd7d40a98a1c958

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
<<<<<<< HEAD
    backend.addService<SourceService>();
=======
    backend.addService<library::ItemService>();
>>>>>>> worktree-agent-a8bd7d40a98a1c958
}

} // namespace panbooru::backend
