#include "root4duckdb/reader/root_physical_basket.hpp"

#include "TBranch.h"
#include "TBasket.h"
#include "TBufferFile.h"
#include "TFile.h"
#include "TTree.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 2;
    }
    {
        TFile file(argv[1], "RECREATE", "", 101);
        TTree tree("Test", "Test");
        Int_t scalar = 0;
        Int_t count = 0;
        Int_t array[32]{};
        tree.Branch("scalar", &scalar, "scalar/I");
        tree.Branch("count", &count, "count/I");
        tree.Branch("array", array, "array[count]/I");
        for (auto* name : {"scalar", "count", "array"})
        {
            tree.GetBranch(name)->SetBasketSize(32000);
        }
        for (int i = 0; i < 12000; ++i)
        {
            scalar = i * 13;
            count = i % 32;
            for (int j = 0; j < count; ++j)
            {
                array[j] = i * 17 + j;
            }
            tree.Fill();
        }
        tree.Write();
    }
    TFile file(argv[1], "READ");
    auto* tree = file.Get<TTree>("Test");
    if (!tree)
    {
        return 3;
    }
    tree->SetCacheSize(0);
    uint64_t checked = 0;
    uint64_t checked_reads = 0;
    for (auto* name : {"scalar", "count", "array"})
    {
        auto* branch = tree->GetBranch(name);
        auto* entries = branch->GetBasketEntry();
        const int baskets = branch->GetWriteBasket() + 1;
        for (int i = 0; i < baskets; ++i)
        {
            if (branch->GetBasketSeek(i) <= 0)
            {
                continue;
            }
            const uint64_t first = static_cast<uint64_t>(entries[i]);
            const uint64_t last = i + 1 < baskets ? static_cast<uint64_t>(entries[i + 1])
                                                  : static_cast<uint64_t>(branch->GetEntries());
            if (first >= last)
            {
                continue;
            }
            duckdb::rootlake::RootPhysicalBasket physical;
            std::string reason;
            const auto bytes_before = file.GetBytesRead();
            const auto calls_before = file.GetReadCalls();
            if (!physical.Load(branch, i, first, last, reason))
            {
                std::cerr << name << " basket=" << i << " " << reason << '\n';
                return 4;
            }
            const auto record_bytes = branch->GetBasketBytes()[i];
            if (record_bytes <= 0 || file.GetReadCalls() - calls_before != 1 ||
                file.GetBytesRead() - bytes_before != record_bytes)
            {
                std::cerr << name << " basket=" << i << " expected one exact physical read\n";
                return 10;
            }
            ++checked_reads;
            duckdb::rootlake::RootPhysicalBasket inspected;
            const auto inspect_bytes = file.GetBytesRead();
            if (!inspected.Inspect(branch, i, reason) || file.GetBytesRead() - inspect_bytes != 18 ||
                inspected.Info().compressed_size != physical.Info().compressed_size ||
                inspected.Info().key_length != physical.Info().key_length)
            {
                std::cerr << name << " basket=" << i << " metadata-only inspect failed\n";
                return 11;
            }
            if (checked_reads == 1)
            {
                auto* sizes = branch->GetBasketBytes();
                duckdb::rootlake::RootPhysicalBasket rejected;
                sizes[i] = 17;
                const auto before = file.GetBytesRead();
                const bool short_record = rejected.Load(branch, i, first, last, reason);
                sizes[i] = record_bytes;
                if (short_record || file.GetBytesRead() != before)
                {
                    return 12;
                }
                sizes[i] = record_bytes - 1;
                const bool wrong_size = rejected.Load(branch, i, first, last, reason);
                sizes[i] = record_bytes;
                if (wrong_size)
                {
                    return 13;
                }
                sizes[i] = 0;
                const auto fallback_bytes = file.GetBytesRead();
                const bool fallback = rejected.Load(branch, i, first, last, reason);
                sizes[i] = record_bytes;
                if (!fallback || file.GetBytesRead() - fallback_bytes != record_bytes + 18LL ||
                    rejected.Info().compressed_size != physical.Info().compressed_size)
                {
                    return 14;
                }
                const uint8_t* expected_slice = nullptr;
                const uint8_t* fallback_slice = nullptr;
                size_t expected_size = 0;
                size_t fallback_size = 0;
                if (!physical.EntrySlice(0, 65536, expected_slice, expected_size, reason) ||
                    !rejected.EntrySlice(0, 65536, fallback_slice, fallback_size, reason) ||
                    expected_size != fallback_size ||
                    !std::equal(expected_slice, expected_slice + expected_size, fallback_slice))
                {
                    return 15;
                }
            }
            auto* expected = branch->GetBasket(i);
            if (!expected || expected->IsZombie())
            {
                return 5;
            }
            expected->PrepareBasket(static_cast<Long64_t>(first));
            auto* offsets = expected->GetEntryOffset();
            auto* expected_bytes = reinterpret_cast<const uint8_t*>(expected->GetBufferRef()->Buffer());
            for (uint64_t j = 0; j < last - first; ++j)
            {
                const uint8_t* bytes = nullptr;
                size_t size = 0;
                if (!physical.EntrySlice(j, 65536, bytes, size, reason))
                {
                    std::cerr << name << " entry=" << first + j << " " << reason << '\n';
                    return 6;
                }
                if (offsets)
                {
                    const int offset = offsets[j];
                    const int end = j + 1 < last - first ? offsets[j + 1] : expected->GetLast();
                    if (end < offset || size != static_cast<size_t>(end - offset) ||
                        !std::equal(bytes, bytes + size, expected_bytes + offset))
                    {
                        std::cerr << name << " entry=" << first + j << " mismatch\n";
                        return 7;
                    }
                }
                else if (size == 4 && name[0] != 'a')
                {
                    const uint32_t number = (static_cast<uint32_t>(bytes[0]) << 24U) |
                                            (static_cast<uint32_t>(bytes[1]) << 16U) |
                                            (static_cast<uint32_t>(bytes[2]) << 8U) | bytes[3];
                    const uint32_t expected_number = name[0] == 's'
                                                         ? static_cast<uint32_t>((first + j) * 13)
                                                         : static_cast<uint32_t>((first + j) % 32);
                    if (number != expected_number)
                    {
                        return 9;
                    }
                }
                ++checked;
            }
        }
    }
    std::cout << "physical basket exact=" << checked << '\n';
    std::cout << "single physical basket reads=" << checked_reads << '\n';
    return checked == 36000 && checked_reads > 0 ? 0 : 8;
}
