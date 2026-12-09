#include "root4duckdb/reader/root_object_reader.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include <utility>

namespace duckdb::rootlake
{

RootObjectReader::RootObjectReader() : context(std::make_unique<RootObjectContext>())
{
}
RootObjectReader::~RootObjectReader() noexcept = default;
RootObjectReader::RootObjectReader(RootObjectReader&& other) noexcept
    : file(other.file), context(std::move(other.context))
{
    other.file.reset();
}

RootObjectReader& RootObjectReader::operator=(RootObjectReader&& other) noexcept
{
    if (this != &other)
    {
        Reset();
        file = other.file;
        context = std::move(other.context);
        other.file.reset();
    }
    return *this;
}

void RootObjectReader::Bind(TFile& file_ref, const std::string& tree_name, const std::string& root_class_name,
                            RootDictionaryCleanupMode cleanup_mode)
{
    Reset();
    if (!context)
    {
        context = std::make_unique<RootObjectContext>();
    }
    if (file_ref.IsZombie())
    {
        throw InvalidInputException("Cannot bind a zombie ROOT file");
    }
    auto* root_class = TClass::GetClass(root_class_name.c_str());
    if (!root_class || !root_class->HasDictionary())
    {
        throw InvalidInputException("ROOT dictionary is unavailable for class " + root_class_name);
    }
    auto* tree = FindTree(file_ref, tree_name, root_class_name);
    if (!tree)
    {
        throw InvalidInputException("No TTree found for ROOT class " + root_class_name);
    }
    auto* branch = FindObjectBranch(*tree, root_class_name);
    if (!branch)
    {
        throw InvalidInputException("No object branch for ROOT class " + root_class_name);
    }
    context->Bind(tree, branch, root_class, cleanup_mode, root_class_name);
    file = std::ref(file_ref);
}

void RootObjectReader::Reset() noexcept
{
    if (context)
    {
        context->Reset();
    }
    file.reset();
}

void* RootObjectReader::Read(uint64_t entry)
{
    return context ? context->Read(entry) : nullptr;
}

bool RootObjectReader::IsBound() const
{
    return file.has_value() && context && context->IsBound();
}

TFile* RootObjectReader::File() const
{
    return file ? &file->get() : nullptr;
}

TTree* RootObjectReader::Tree() const
{
    return context ? context->Tree() : nullptr;
}

TBranch* RootObjectReader::ObjectBranch() const
{
    return context ? context->Branch() : nullptr;
}

TClass* RootObjectReader::RootClass() const
{
    return context ? context->Class() : nullptr;
}

void* RootObjectReader::CurrentObject() const
{
    return context ? context->CurrentObject() : nullptr;
}

} // namespace duckdb::rootlake
