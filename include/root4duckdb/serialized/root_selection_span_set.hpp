#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SELECTION_SPAN_SET_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SELECTION_SPAN_SET_HPP

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

namespace duckdb::rootlake
{

class SelectionSpanSet final
{
  public:
    struct Span
    {
        std::vector<int32_t> parent;
        uint64_t begin = 0;
        uint64_t end = 0;
    };

    struct IndexRange
    {
        uint64_t begin = 0;
        uint64_t end = 0;
    };

    class IndexPredicate
    {
      public:
        virtual ~IndexPredicate() = default;
        virtual bool Accept(uint64_t index) const = 0;
        virtual uint64_t Next(uint64_t start, uint64_t limit) const = 0;
    };

    class CoordinatePredicate
    {
      public:
        virtual ~CoordinatePredicate() = default;
        virtual size_t RequiredDepth() const noexcept = 0;
        virtual bool Accept(const int32_t* indices, size_t count) const = 0;
    };

    SelectionSpanSet RestrictAxis(size_t axis, std::vector<IndexRange> ranges) const;
    SelectionSpanSet RestrictCoordinates(std::shared_ptr<const CoordinatePredicate> predicate) const;
    SelectionSpanSet RestrictAxis(size_t axis, std::shared_ptr<const IndexPredicate> predicate) const;
    uint64_t NextSelectedIndex(uint64_t start, uint64_t limit) const;
    static SelectionSpanSet All() noexcept;
    static SelectionSpanSet None() noexcept;
    static SelectionSpanSet FromCoordinates(std::vector<std::vector<int32_t>> coordinates);
    bool Accept(const int32_t* indices, size_t count) const;
    bool Accept(const std::vector<int32_t>& indices) const;
    bool MayContain(const int32_t* indices, size_t count) const;
    bool MayContain(const std::vector<int32_t>& indices) const;
    SelectionSpanSet Union(const SelectionSpanSet& other) const;
    SelectionSpanSet Intersect(const SelectionSpanSet& other) const;
    SelectionSpanSet ProjectParents() const;
    SelectionSpanSet ProjectToDepth(size_t target_depth) const;
    bool Empty() const noexcept;
    bool IsAll() const noexcept;
    size_t Depth() const noexcept;
    size_t CountSpans() const noexcept;
    const std::vector<Span>& Spans() const noexcept;

  private:
    enum class Kind : uint8_t { NONE, ALL, SPANS };
    explicit SelectionSpanSet(Kind kind) noexcept;
    static int ComparePrefix(const std::vector<int32_t>& parent, const int32_t* prefix, size_t count) noexcept;
    static bool SpanLess(const Span& lhs, const Span& rhs) noexcept;
    static bool SpanEndsBefore(const Span& lhs, const Span& rhs) noexcept;
    bool AxisAllowsAny(size_t axis, uint64_t begin, uint64_t end) const;
    void RequireSameDepth(const SelectionSpanSet& other) const;

    Kind kind_ = Kind::NONE;
    size_t depth_ = 0;
    struct AxisRestriction
    {
        size_t axis;
        std::vector<IndexRange> ranges;
        std::shared_ptr<const IndexPredicate> predicate;
    };

    std::vector<Span> spans_;
    std::shared_ptr<const std::vector<AxisRestriction>> axis_restrictions_;
    std::shared_ptr<const std::vector<std::shared_ptr<const CoordinatePredicate>>> coordinate_predicates_;
    bool SpansAccept(const int32_t* indices, size_t count) const noexcept;
    bool AxesAccept(const int32_t* indices, size_t count, bool allow_partial) const;
    bool CoordinatesAccept(const int32_t* indices, size_t count, bool allow_partial) const;
};

} // namespace duckdb::rootlake

#endif
