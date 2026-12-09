#include "root4duckdb/reader/root_path.hpp"

int main()
{
    using duckdb::rootlake::RootPath;
    const RootPath canonical("/PaEvent//vecTrack/chi2tot/");
    if (canonical.Canonical() != "/PaEvent/vecTrack/chi2tot" || canonical.ObjectKey() != "PaEvent/vecTrack/chi2tot" ||
        canonical.RootClass() != "PaEvent" || canonical.Fields().size() != 2)
    {
        return 1;
    }
    const RootPath events("events/Event/tracks");
    const auto fields = events.Fields();
    if (events.RootClass() != "events" || fields.size() != 2 || fields[0] != "Event" || fields[1] != "tracks")
    {
        return 2;
    }
    const RootPath root("/");
    return root.Canonical() == "/" && root.Empty() ? 0 : 3;
}
