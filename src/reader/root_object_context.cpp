#include "root4duckdb/reader/root_object_context.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include <algorithm>
#include <cctype>

namespace duckdb::rootlake
{

RootObjectContext::RootObjectContext() = default;

RootObjectContext::~RootObjectContext() noexcept
{
    Reset();
}

void RootObjectContext::Bind(TTree* tree_p, TBranch* branch_p, TClass* root_class_p,
                             RootDictionaryCleanupMode cleanup_mode_p, std::string class_name_p)
{
    Reset();
    tree = tree_p;
    branch = branch_p;
    root_class = root_class_p;
    cleanup_mode = cleanup_mode_p;
    class_name =
        class_name_p.empty() && root_class && root_class->GetName() ? root_class->GetName() : std::move(class_name_p);
    if (!tree || !branch || !root_class)
    {
        throw InvalidInputException("Cannot bind null ROOT tree/branch/class");
    }
    // Bind metadata only; create the root object for validation or fallback on demand.
    RootDebug("OBJECT.LAZY_BOUND", "class=" + class_name);
}

void* RootObjectContext::Read(uint64_t entry)
{
    if (!tree || !branch || !root_class)
    {
        return nullptr;
    }
    if (!address_slot)
    {
        RootDebug("OBJECT.BEFORE_NEW", "class=" + class_name);
        owned_object = root_class->New();
        if (!owned_object)
        {
            throw IOException("TClass::New failed for " + class_name);
        }
        address_slot = owned_object;
        branch->SetAutoDelete(kFALSE);
        branch->SetAddress(&address_slot);
        if (address_slot != owned_object)
        {
            throw IOException("ROOT branch replaced the caller-owned object during binding: " + class_name);
        }
        RootDebug("OBJECT.BOUND", "class=" + class_name);
    }
    const auto bytes = tree->GetEntry(static_cast<Long64_t>(entry));
    if (address_slot != owned_object)
    {
        throw IOException("ROOT branch replaced the caller-owned object while reading: " + class_name);
    }
    if (bytes < 0)
    {
        throw IOException("ROOT TTree::GetEntry failed for class " + class_name + " at entry " + std::to_string(entry));
    }
    return address_slot;
}

void* RootObjectContext::CurrentObject() const
{
    return address_slot;
}

void RootObjectContext::Reset() noexcept
{
    // Clear ownership before external cleanup to prevent double destruction.
    auto* bound_branch = branch;
    auto* object_class = root_class;
    auto* object = owned_object;
    const bool object_still_owned = object == address_slot;
    const auto mode = cleanup_mode;
    tree = nullptr;
    branch = nullptr;
    root_class = nullptr;
    owned_object = nullptr;
    address_slot = nullptr;
    cleanup_mode = RootDictionaryCleanupMode::FULL;
    class_name.clear();
    try
    {
        if (bound_branch)
        {
            bound_branch->ResetAddress();
        }
    }
    catch (...)
    {
        // DCL57-CPP: cleanup must never escape a destructor/noexcept boundary.
    }
    try
    {
        // If ROOT unexpectedly replaced the pointer, do not delete an object
        // that may already have been destroyed by the branch.
        if (object && object_class && object_still_owned)
        {
            switch (mode)
            {
            case RootDictionaryCleanupMode::FULL:
                object_class->Destructor(object, kFALSE);
                break;
            case RootDictionaryCleanupMode::DESTRUCT_ONLY:
                object_class->Destructor(object, kTRUE);
                break;
            case RootDictionaryCleanupMode::RETAIN:
                break;
            }
        }
    }
    catch (...)
    {
        // A third-party custom streamer/destructor cannot cross this ABI edge.
    }
}

bool RootObjectContext::IsBound() const noexcept
{
    return tree && branch && root_class;
}

TTree* RootObjectContext::Tree() const noexcept
{
    return tree;
}

TBranch* RootObjectContext::Branch() const noexcept
{
    return branch;
}

TClass* RootObjectContext::Class() const noexcept
{
    return root_class;
}

RootDictionaryCleanupMode ParseDictionaryCleanupMode(std::string mode, RootDictionaryCleanupMode automatic_mode)
{
    std::transform(mode.begin(), mode.end(), mode.begin(),
                   [](unsigned char character)
                   {
                       return static_cast<char>(std::tolower(character));
                   });
    if (mode.empty() || mode == "auto")
    {
        return automatic_mode;
    }
    if (mode == "retain" || mode == "none" || mode == "skip")
    {
        return RootDictionaryCleanupMode::RETAIN;
    }
    if (mode == "destruct_only" || mode == "dtor_only")
    {
        return RootDictionaryCleanupMode::DESTRUCT_ONLY;
    }
    if (mode == "full" || mode == "strict" || mode == "delete")
    {
        return RootDictionaryCleanupMode::FULL;
    }
    throw InvalidInputException("dictionary_cleanup must be one of: auto, retain, destruct_only, full");
}

} // namespace duckdb::rootlake
