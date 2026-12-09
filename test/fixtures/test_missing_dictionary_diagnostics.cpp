#include "root4duckdb/core/root_missing_dictionary_scope.hpp"

#include <TError.h>
#include <TROOT.h>

#include <thread>

int main()
{
    ROOT::EnableThreadSafety();
    duckdb::rootlake::InitializeRootDictionaryDiagnostics();
    {
        duckdb::rootlake::RootMissingDictionaryScope scope;
        Warning("TClass::Init", "no dictionary for class Zed is available");
        {
            duckdb::rootlake::RootMissingDictionaryScope nested;
            Warning("TClass::Init", "no dictionary for class Alpha::Type is available");
            Warning("TClass::Init", "no dictionary for class Zed is available");
        }
        std::thread worker([]
        {
            duckdb::rootlake::RootMissingDictionaryScope scope;
            Warning("TClass::Init", "no dictionary for class Worker is available");
        });
        worker.join();
        Error("TBufferFile::ReadObject", "regression error must remain visible");
        Warning("Other", "no dictionary for class Unrelated is available");
    }
    Warning("TClass::Init", "no dictionary for class Outside is available");
    return 0;
}
