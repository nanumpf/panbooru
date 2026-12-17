#include "backend.h"
#include "blacklist/blacklistservice.h"
#include "downloads/searchdownloadservice.h"
#include "jobs/archiveimport.h"
#include "jobs/backup.h"
#include "jobs/collectionimportservice.h"
#include "library/albumservice.h"
#include "library/itemservice.h"
#include "media/mediaservices.h"
#include "notes/notesservice.h"
#include "source/booruregistry.h"
#include "source/sourceservice.h"
#include "workspaces/workspaceservice.h"

// The single list of backend services. One line per service, in dependency order.
// Each service owner adds their own line (and its #include) here.

namespace panbooru::backend
{

void installServices(Backend &backend)
{
    backend.addService<BooruRegistry>();
    backend.addService<SourceService>();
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
}

} // namespace panbooru::backend
