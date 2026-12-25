#include "backend.h"
#include "blacklist/blacklistservice.h"
#include "downloads/searchdownloadservice.h"
#include "jobs/archiveimport.h"
#include "jobs/backup.h"
#include "jobs/collectionimportservice.h"
#include "library/albumservice.h"
#include "library/itemservice.h"
#include "lookup/imagelookupservice.h"
#include "media/mediaservices.h"
#include "notes/notesservice.h"
#include "source/booruregistry.h"
#include "source/boorusetup.h"
#include "source/sourceservice.h"
#include "workspaces/workspaceservice.h"

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
    // The registry pushes destinations to the fetcher once it has loaded (after `start`); the
    // fetcher is created in SourceService's constructor, so it exists by then.
    backend.addService<BooruRegistry>();
    backend.addService<SourceService>();
    backend.addService<BooruSetup>();
    backend.addService<NotesService>();
    backend.addService<library::ItemService>();
    backend.addService<AlbumService>();
    backend.addService<CollectionImportService>();
    backend.addService<SearchDownloadService>();
    backend.addService<jobs::ArchiveImportService>();
    backend.addService<jobs::BackupService>();
    backend.addService<WorkspaceService>();
    backend.addService<BlacklistService>();
    installMediaServices(backend);
    backend.addService<ImageLookupService>();
}

} // namespace panbooru::backend
