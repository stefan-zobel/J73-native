#include "sema/preset_overlaps.h"

#include <algorithm>
#include <set>
#include <tuple>

#include "sema/analyzer.h"

namespace j73 {

namespace {

const char* const RULE = "; an item must not be initialized more than once by initializing another item"
                         " that overlaps it (2.1.6)";

/// Visits the positions of a table preset that have a value (2.1.6).
struct Walk {
    const TableShape* s;
    long long slots;
    std::function<void(long long)> value;
    long long position = 0;

    void options(const std::vector<BPreset::Option>& list) {
        for (const BPreset::Option& o : list) {
            option(o);
        }
    }

    void option(const BPreset::Option& o) {
        using K = BPreset::Option::K;
        switch (o.k) {
            case K::Omitted:
                position++;
                break;
            case K::Item:
                value(position++);
                break;
            case K::Repetition:
                for (long long i = 0; i < o.count; i++) {
                    options(o.options);
                }
                break;
            case K::Positioned: {
                long long k = 0;
                for (size_t i = 0; i < o.indexes.size() && i < s->dims.size(); i++) {
                    const Dim& d = s->dims[i];
                    k = k * std::max(d.count(), 1LL) + Dim::ordinal(o.indexes[i]) - Dim::ordinal(d.lower);
                }
                position = k * slots;
                options(o.options);
                break;
            }
            case K::Nested:
                break;
        }
    }
};

}  // namespace

void PresetOverlaps::Ranges::add(long long start, long long bits, size_t owner) {
    if (!list.empty() && list.back().owner == owner && list.back().end == start) {
        list.back().end += bits;
        return;
    }
    list.push_back({start, start + bits, owner});
}

std::vector<std::pair<size_t, size_t>> PresetOverlaps::Ranges::conflicts(size_t owners) {
    std::stable_sort(list.begin(), list.end(),
            [](const Range& x, const Range& y) { return std::tie(x.start, x.owner) < std::tie(y.start, y.owner); });
    std::vector<long long> ends(owners, 0);
    std::set<std::pair<size_t, size_t>> pairs;
    for (const Range& r : list) {
        for (size_t o = 0; o < owners; o++) {
            if (o != r.owner && ends[o] > r.start) {
                pairs.insert({std::min(o, r.owner), std::max(o, r.owner)});
            }
        }
        ends[r.owner] = std::max(ends[r.owner], r.end);
    }
    return {pairs.begin(), pairs.end()};
}

void PresetOverlaps::check() {
    // overlays with an absolute address can overlap one another (9.5)
    std::vector<Overlay> absolute;
    for (const Overlay& o : overlays_) {
        if (o.scope->overlayAddresses.count(o.decl) > 0) {
            absolute.push_back(o);
        } else if (o.decl->address == nullptr) {
            group({o});
        }
    }
    if (!absolute.empty()) {
        group(absolute);
    }
    for (DataSymbol* d : data_) {
        within(d, nullptr, d);
    }
    overlays_.clear();
    data_.clear();
}

void PresetOverlaps::group(const std::vector<Overlay>& overlays) {
    std::vector<DataSymbol*> members;
    std::vector<const decl::Overlay*> from;
    Ranges ranges;
    for (const Overlay& o : overlays) {
        auto address = o.scope->overlayAddresses.find(o.decl);
        long long first = address == o.scope->overlayAddresses.end() ? 0 : address->second / a.machine.locsInWord;
        Places places;
        if (place(o.decl->expression, first, o.scope, places) < 0) {
            return;
        }
        for (const auto& [sym, word] : places) {
            if (auto* d = sym->as<DataSymbol>()) {
                collect(d, nullptr, word, members.size(), ranges);
                members.push_back(d);
                from.push_back(o.decl);
            }
        }
    }
    for (const auto& [x, y] : ranges.conflicts(members.size())) {
        a.error(from[y]->span, members[x]->name + " and " + members[y]->name
                + " overlap, and both have a preset for the same bits" + RULE);
    }
}

// Gives the names of an overlay-expression their words from word `start` (2.6); returns its size,
// or -1 if a size is unknown.
long long PresetOverlaps::place(const decl::OverlayExpression& expr, long long start, Scope* s, Places& places) const {
    long long size = 0;
    for (const auto& string : expr) {
        long long at = start;
        for (const decl::OverlayElement* e : string) {
            long long words = -1;
            if (auto* n = e->as<decl::OverlayName>()) {
                Symbol* sym = s->local(n->name->key());
                if (sym != nullptr) {
                    auto known = std::find_if(places.begin(), places.end(), [&](const auto& p) { return p.first == sym; });
                    if (known != places.end()) {
                        known->second = at;
                    } else {
                        places.push_back({sym, at});
                    }
                    words = a.layout.words(sym);
                }
            } else if (auto* sp = e->as<decl::Spacer>()) {
                auto known = s->spacers.find(sp);
                words = known != s->spacers.end() ? known->second : -1;
            } else {
                words = place(e->as<decl::OverlayGroup>()->expression, at, s, places);
            }
            if (words < 0) {
                return -1;
            }
            at += words;
        }
        size = std::max(size, at - start);
    }
    return size;
}

// The words of the components of a block from its start; none if a size is unknown (2.1.4, 2.6).
std::map<Symbol*, long long> PresetOverlaps::components(BlockShape* c) const {
    Places places;
    long long at = 0;
    for (Symbol* comp : c->components) {
        if (c->overlaid.count(comp) > 0) {
            continue;
        }
        places.push_back({comp, at});
        long long words = a.layout.words(comp);
        if (words < 0) {
            return {};
        }
        at += words;
    }
    for (const decl::Overlay* d : c->overlayDecls) {
        long long words = place(d->expression, at, c->scope, places);
        if (words < 0) {
            return {};
        }
        at += words;
    }
    return {places.begin(), places.end()};
}

// The part of a block preset for component i, or null.
const BPreset::Option* PresetOverlaps::part(const BlockSymbol* b, const Option* given, size_t i) {
    const std::vector<Option>* options = given != nullptr && given->k == Option::K::Nested ? &given->options
            : b->presetValue != nullptr ? &b->presetValue->options : nullptr;
    return options != nullptr && i < options->size() && (*options)[i].k != Option::K::Omitted ? &(*options)[i] : nullptr;
}

// Notes the bits that presets of an object initialize; `given` is the preset that the preset of an
// enclosing block gives the object, or null.
void PresetOverlaps::collect(DataSymbol* d, const Option* given, long long word, size_t owner, Ranges& out) const {
    if (auto* i = d->as<ItemSymbol>()) {
        if (i->presetValue != nullptr || given != nullptr) {
            out.add(word * a.machine.bitsInWord, a.types.storageBits(i->type), owner);
        }
    } else if (auto* t = d->as<TableSymbol>()) {
        table(t, given, word, [&](size_t, long long bit, long long bits) { out.add(bit, bits, owner); });
    } else if (auto* b = d->as<BlockSymbol>()) {
        BlockShape* c = b->shape->contents();
        std::map<Symbol*, long long> places = components(c);
        for (size_t i = 0; i < c->components.size(); i++) {
            auto* x = c->components[i]->as<DataSymbol>();
            auto at = places.find(c->components[i]);
            if (x != nullptr && at != places.end()) {
                collect(x, part(b, given, i), word + at->second, owner, out);
            }
        }
    }
}

// Visits the fields of a table that presets initialize.
void PresetOverlaps::table(TableSymbol* t, const Option* given, long long word, const Field& visit) const {
    TableShape* s = t->shape;
    if (a.layout.words(t) < 0) {
        return;
    }
    static const std::vector<TableItemSymbol*> none;
    const std::vector<TableItemSymbol*>& items = s->unnamedEntry() ? none : s->entryItems();
    const std::vector<Option>* options = given != nullptr && given->k == Option::K::Nested ? &given->options
            : t->presetValue != nullptr ? &t->presetValue->options : nullptr;
    if (options != nullptr) {
        long long slots = std::max<long long>(1, static_cast<long long>(items.size()));
        Walk{s, slots, [&](long long p) { field(s, word, p / slots, static_cast<size_t>(p % slots), visit); }}
                .options(*options);
    }
    for (size_t slot = 0; slot < items.size(); slot++) {
        if (items[slot]->presetValue != nullptr && items[slot]->table == t) {
            Walk{s, 1, [&](long long p) { field(s, word, p, slot, visit); }}.options(items[slot]->presetValue->options);
        }
    }
}

void PresetOverlaps::field(TableShape* s, long long word, long long entry, size_t slot, const Field& visit) const {
    const long long w = a.machine.bitsInWord;
    TableShape* e = s->entryShape();
    const TableItemSymbol* item = e->hasEntryType || slot >= e->items.size() ? nullptr : e->items[slot];
    long long itemWord = item != nullptr ? item->word : e->specified ? e->entryWord : 0;
    long long itemBit = item != nullptr ? item->bit : e->specified && !e->entryStarBit ? e->entryBit : 0;
    long long bits = item != nullptr ? a.types.itemWidth(item) : a.types.entryWidth(s);
    long long bit;
    if (s->parallel()) {
        bit = (word + itemWord * std::max(s->entries(), 1LL) + entry) * w + itemBit;
    } else if (s->tight()) {
        long long perWord = std::max(1LL, w / std::max(1, s->bitsPerEntry));
        bit = (word + entry / perWord + itemWord) * w + entry % perWord * s->bitsPerEntry + itemBit;
    } else {
        bit = (word + entry * std::max(1, s->wordsPerEntry) + itemWord) * w + itemBit;
    }
    visit(slot, bit, bits);
}

// Checks the components of a block, or the items of the entries of a table, against one another.
void PresetOverlaps::within(DataSymbol* d, const Option* given, const DataSymbol* declared) {
    Ranges ranges;
    std::vector<std::string> parts;
    if (auto* t = d->as<TableSymbol>()) {
        TableShape* e = t->shape->entryShape();
        if (!e->specified || e->hasEntryType || (given == nullptr && t->presetValue == nullptr)) {
            return;
        }
        for (const TableItemSymbol* i : e->items) {
            parts.push_back(i->name);
        }
        table(t, given, 0, [&](size_t slot, long long bit, long long bits) { ranges.add(bit, bits, slot); });
    } else if (auto* b = d->as<BlockSymbol>()) {
        BlockShape* c = b->shape->contents();
        std::map<Symbol*, long long> places = components(c);
        for (size_t i = 0; i < c->components.size(); i++) {
            parts.push_back(c->components[i]->name);
            auto* x = c->components[i]->as<DataSymbol>();
            auto at = places.find(c->components[i]);
            if (x != nullptr && at != places.end()) {
                collect(x, part(b, given, i), at->second, i, ranges);
                within(x, part(b, given, i), declared);
            }
        }
    } else {
        return;
    }
    for (const auto& [x, y] : ranges.conflicts(parts.size())) {
        a.error(declared->declaration->span, parts[x] + " and " + parts[y] + " of " + d->name
                + " overlap, and both have a preset for the same bits" + RULE);
    }
}

}  // namespace j73
