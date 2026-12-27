// Checks that presets give no bit two initial values (1589C 2.1.6).
#pragma once

#include <functional>
#include <map>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;

/// "An item must not be initialized more than once by initializing another item that overlaps it"
/// (2.1.6). Data overlaps through overlay-declarations (2.6), within blocks too, and as items of a
/// specified table entry (2.1.2.4).
class PresetOverlaps {
public:
    explicit PresetOverlaps(Analyzer& analyzer) : a(analyzer) {}

    /// Notes an overlay-declaration outside blocks.
    void overlay(const decl::Overlay* d, Scope* s) { overlays_.push_back({d, s}); }
    /// Notes a table with a preset of its entries, or an outermost block.
    void data(DataSymbol* d) { data_.push_back(d); }
    void check();

private:
    using Option = BPreset::Option;
    using Places = std::vector<std::pair<Symbol*, long long>>;  // in the order of the declaration

    struct Overlay {
        const decl::Overlay* decl;
        Scope* scope;
    };
    /// Bits that presets initialize, from `start` to before `end`, and the object they belong to.
    struct Range {
        long long start;
        long long end;
        size_t owner;
    };
    struct Ranges {
        std::vector<Range> list;
        void add(long long start, long long bits, size_t owner);
        /// The pairs of owners that share an initialized bit, the lower one first.
        std::vector<std::pair<size_t, size_t>> conflicts(size_t owners);
    };
    /// A field of a table that a preset initializes: the item of the entry, its first bit, its bits.
    using Field = std::function<void(size_t, long long, long long)>;

    void group(const std::vector<Overlay>& overlays);
    long long place(const decl::OverlayExpression& expr, long long start, Scope* s, Places& places) const;
    std::map<Symbol*, long long> components(BlockShape* c) const;
    static const Option* part(const BlockSymbol* b, const Option* given, size_t i);
    void collect(DataSymbol* d, const Option* given, long long word, size_t owner, Ranges& out) const;
    void table(TableSymbol* t, const Option* given, long long word, const Field& field) const;
    void field(TableShape* s, long long word, long long entry, size_t slot, const Field& field) const;
    void within(DataSymbol* d, const Option* given, const DataSymbol* declared);

    Analyzer& a;
    std::vector<Overlay> overlays_;
    std::vector<DataSymbol*> data_;
};

}  // namespace j73
