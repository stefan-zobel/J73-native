#include "sema/layout.h"

#include <algorithm>

#include "sema/analyzer.h"

namespace j73 {

Layout::Layout(Analyzer& analyzer) : a(analyzer), m(analyzer.machine), types(analyzer.types) {}

// ================================================================== tables

void Layout::table(TableShape* shape, const Span& span) {
    if (shape->describedBy != nullptr) {
        TableShape* t = shape->describedBy;
        shape->wordsPerEntry = t->wordsPerEntry;
        shape->entryBits = t->entryBits;
        shape->laidOut = t->laidOut;
        if (t->tight() && !shape->tight()) {
            shape->structure = t->structure;
            shape->bitsPerEntry = t->bitsPerEntry;
        }
        totalSize(shape, span);
        return;
    }
    bool ok = shape->specified ? specified(shape, span) : ordinary(shape, span);
    if (!ok) {
        return;
    }
    if (shape->tight()) {
        if (!shape->explicitBitsPerEntry) {
            shape->bitsPerEntry = shape->entryBits;
        } else if (shape->bitsPerEntry < shape->entryBits) {
            a.error(span, "the bits-per-entry (" + std::to_string(shape->bitsPerEntry) + ") is less than the minimum"
                    " number of bits needed to store the entry (" + std::to_string(shape->entryBits) + ") (2.1.2.2)");
        }
        if (shape->bitsPerEntry > m.bitsInWord) {
            a.error(span, "the bits-per-entry (" + std::to_string(shape->bitsPerEntry) + ") must not exceed BITSINWORD ("
                    + std::to_string(m.bitsInWord) + ") (2.1.2.2)");
        }
        shape->wordsPerEntry = 1;
    }
    if (shape->wordsPerEntry > m.maxBits / m.bitsInWord) {
        a.error(span, "an entry occupies " + std::to_string(shape->wordsPerEntry) + " words, more than"
                " MAXBITS/BITSINWORD (" + std::to_string(m.maxBits / m.bitsInWord) + ") (2.1.2.3)");
    }
    shape->laidOut = true;
    totalSize(shape, span);
}

void Layout::totalSize(TableShape* shape, const Span& span) {
    long long n = shape->entries();
    if (n < 0 || !shape->laidOut) {
        return;
    }
    long long words = tableWords(shape);
    if (words > m.maxTableSize) {
        a.error(span, "the table occupies " + std::to_string(words) + " words, more than MAXTABLESIZE ("
                + std::to_string(m.maxTableSize) + ") (2.1.2.1)");
    }
}

namespace {
bool packed(const TableShape* shape, char packing) {
    return packing == 'D' || packing == 'M' || (packing == ' ' && shape->tight());
}
}  // namespace

/// The occupied words of an entry.
struct Layout::Words {
    int bitsInWord;
    const std::vector<long long>& bytePos;
    std::vector<std::vector<bool>> used;
    int cursorWord = 0;
    int cursorBit = 0;

    int count() const { return static_cast<int>(used.size()); }

    int usedBits() const {
        int last = 0;
        for (int w = 0; w < count(); w++) {
            for (int b = 0; b < bitsInWord; b++) {
                if (used[w][b]) {
                    last = w * bitsInWord + b + 1;
                }
            }
        }
        return last;
    }

    void ensure(int words) {
        while (count() < words) {
            used.emplace_back(bitsInWord, false);
        }
    }

    void occupy(int word, int bit, int bits) {
        if (word < 0) {
            return;
        }
        int start = word * bitsInWord + bit;
        ensure((start + bits + bitsInWord - 1) / bitsInWord);
        for (int i = start; i < start + bits; i++) {
            used[i / bitsInWord][i % bitsInWord] = true;
        }
        int end = start + bits;
        if (end > cursorWord * bitsInWord + cursorBit) {
            cursorWord = end / bitsInWord;
            cursorBit = end % bitsInWord;
        }
    }

    int newWords(int n, bool order) {
        int w = !order ? count() : cursorBit > 0 ? cursorWord + 1 : cursorWord;
        ensure(w + n);
        return w;
    }

    bool isBytePos(int b) const { return std::find(bytePos.begin(), bytePos.end(), b) != bytePos.end(); }

    // The place {word, bit} of a packed item of `bits` bits (2.1.2.3, D packing).
    std::pair<int, int> place(int bits, bool isChar, bool order) {
        if (bits >= bitsInWord && !isChar) {
            return {newWords(1, order), 0};
        }
        int startWord = order ? cursorWord : 0;
        for (int w = startWord;; w++) {
            ensure(w + 1);
            int from = order && w == cursorWord ? cursorBit : 0;
            for (int b = from; b < bitsInWord; b++) {
                if (isChar && !isBytePos(b)) {
                    continue;
                }
                if (!isChar && b + bits > bitsInWord) {
                    break;
                }
                if (free(w, b, bits)) {
                    return {w, b};
                }
            }
        }
    }

    bool free(int w, int b, int bits) {
        int start = w * bitsInWord + b;
        ensure((start + bits + bitsInWord - 1) / bitsInWord);
        for (int i = start; i < start + bits; i++) {
            if (used[i / bitsInWord][i % bitsInWord]) {
                return false;
            }
        }
        return true;
    }
};

// The entry of an ordinary table (2.1.2.3).
bool Layout::ordinary(TableShape* shape, const Span& span) {
    if (shape->hasEntryType) {
        if (shape->entryType.isError()) {
            return false;
        }
        long long bits = packed(shape, shape->packing) ? types.bitSize(shape->entryType)
                                                       : types.storageBits(shape->entryType);
        shape->entryBits = static_cast<int>(bits);
        shape->wordsPerEntry = static_cast<int>(std::max(1LL, types.words(bits)));
        return true;
    }
    for (const TableItemSymbol* i : shape->items) {
        if (i->type.isError()) {
            return false;
        }
    }
    if (shape->tight()) {
        long long declared = 0;
        bool anyN = false;
        for (const TableItemSymbol* i : shape->items) {
            if (i->owner == shape) {
                declared++;
                anyN = anyN || Types::packing(shape, i) == 'N';
            }
        }
        if (anyN && declared + (shape->like == nullptr ? 0 : static_cast<long long>(shape->like->entryItems().size())) > 1) {
            a.error(span, "a packing specifier of N is permitted in a tightly structured table only if the entry"
                          " contains only one item (2.1.2.3)");
        }
    }
    Words words{m.bitsInWord, m.bytePos, {}};
    if (shape->like != nullptr) {
        for (const TableItemSymbol* i : shape->like->entryItems()) {
            int bits = static_cast<int>(types.itemWidth(i));
            bool alone = !i->owner->tight() && Types::packing(i->owner, i) == 'N';
            words.occupy(i->word, i->bit, alone ? wholeWords(bits) : bits);
        }
    }
    for (TableItemSymbol* item : shape->items) {
        if (item->owner != shape) {
            continue;
        }
        char p = Types::packing(shape, item);
        bool pack = p != 'N';
        int bits = static_cast<int>(pack ? types.bitSize(item->type) : types.storageBits(item->type));
        item->bits = static_cast<int>(types.bitSize(item->type));
        if (!pack) {
            item->word = words.newWords(static_cast<int>(std::max(1LL, types.words(bits))), shape->order);
            item->bit = 0;
        } else {
            std::pair<int, int> place = words.place(bits, item->type.isChar(), shape->order);
            item->word = place.first;
            item->bit = place.second;
        }
        words.occupy(item->word, item->bit, pack || shape->tight() ? bits : wholeWords(bits));
        if (shape->parallel() && item->bit + bits > m.bitsInWord) {
            a.error(item->declaration->span, "items in a parallel table must not cross word boundaries (2.1.2.2)");
        }
    }
    shape->wordsPerEntry = std::max(1, words.count());
    shape->entryBits = shape->tight() ? words.usedBits() : shape->wordsPerEntry * m.bitsInWord;
    if (shape->tight() && words.count() > 1) {
        shape->entryBits = words.count() * m.bitsInWord;
    }
    return true;
}

// The bits of all words of an unpacked item of `bits` bits: no item shares them (2.1.2.3).
int Layout::wholeWords(int bits) const { return static_cast<int>(std::max(1LL, types.words(bits))) * m.bitsInWord; }

// The entry of a specified table (2.1.2.4).
bool Layout::specified(TableShape* shape, const Span& span) {
    int entrySize = shape->variable ? -1 : shape->entrySize;
    bool tight = shape->tight();
    int maxEnd = 0;
    if (shape->hasEntryType) {
        if (shape->entryType.isError()) {
            return false;
        }
        maxEnd = position(shape->entryType, shape->entryWord, shape->entryBit, shape->entryStarBit, "the entry", span,
                entrySize, tight, shape->bitsPerEntry, shape->explicitBitsPerEntry);
    } else {
        for (TableItemSymbol* item : shape->items) {
            if (item->type.isError()) {
                return false;
            }
            if (item->owner != shape) {
                maxEnd = std::max(maxEnd, item->word * m.bitsInWord + item->bit + item->bits);
                continue;
            }
            int end = position(item->type, item->word, item->bit, item->starBit, item->name, item->declaration->span,
                    entrySize, tight, shape->bitsPerEntry, shape->explicitBitsPerEntry);
            item->bits = static_cast<int>(item->starBit ? types.storageBits(item->type) : types.bitSize(item->type));
            if (item->starBit) {
                item->bit = 0;
            }
            maxEnd = std::max(maxEnd, end);
        }
    }
    if (tight) {
        shape->entryBits = maxEnd;
        shape->wordsPerEntry = 1;
    } else {
        shape->wordsPerEntry = shape->variable ? 1
                : entrySize > 0 ? entrySize : static_cast<int>(std::max(1LL, types.words(maxEnd)));
        shape->entryBits = shape->wordsPerEntry * m.bitsInWord;
    }
    return true;
}

// Checks the position of a specified item; returns the bit after its end, counted from the entry start.
int Layout::position(const Type& type, int word, int bit, bool star, const std::string& name, const Span& span,
        int entrySize, bool tight, int bitsPerEntry, bool explicitBits) {
    long long bits = star ? types.storageBits(type) : types.bitSize(type);
    int b = star ? 0 : bit;
    if (word < 0) {
        a.error(span, "the starting-word of " + name + " must be non-negative (2.1.2.4)");
    }
    if (b < 0) {
        a.error(span, "the starting-bit of " + name + " must be non-negative (2.1.2.4)");
        return 0;
    }
    if (tight) {
        if (word != 0) {
            a.error(span, "in a tightly structured table the starting-word must be zero (2.1.2.4)");
        }
        if (explicitBits && b + bits > bitsPerEntry) {
            a.error(span, "the starting-bit plus the bits of " + name + " (" + std::to_string(b + bits)
                    + ") exceed the bits-per-entry (" + std::to_string(bitsPerEntry) + ") (2.1.2.4)");
        }
        return static_cast<int>(b + bits);
    }
    if (b >= m.bitsInWord) {
        a.error(span, "the starting-bit of " + name + " must be less than BITSINWORD (" + std::to_string(m.bitsInWord)
                + ") (2.1.2.4)");
        return 0;
    }
    long long wordsOccupied = (b + bits + m.bitsInWord - 1) / m.bitsInWord;
    if (entrySize > 0 && word + wordsOccupied > entrySize) {
        a.error(span, "the starting-word of " + name + " plus the words it occupies ("
                + std::to_string(word + wordsOccupied) + ") exceed the entry-size (" + std::to_string(entrySize)
                + ") (2.1.2.4)");
    }
    bool crosses = b + bits > m.bitsInWord;
    if (type.isChar()) {
        if (crosses && std::find(m.bytePos.begin(), m.bytePos.end(), b) == m.bytePos.end()) {
            a.error(span, "a character item that crosses a word boundary must start on a byte boundary (BYTEPOS)"
                          " (2.1.2.4)");
        }
    } else if (bits <= m.bitsInWord && crosses) {
        a.error(span, "the item " + name + " of " + std::to_string(bits) + " bits starts at bit " + std::to_string(b)
                + " and crosses a word boundary (2.1.2.4)");
    } else if (bits > m.bitsInWord && b != 0) {
        a.error(span, "the item " + name + " is longer than a word and must start on a word boundary (2.1.2.4)");
    }
    return static_cast<int>(word * m.bitsInWord + b + bits);
}

bool Layout::overlap(const TableItemSymbol* x, const TableItemSymbol* y) const {
    long long xs = static_cast<long long>(x->word) * m.bitsInWord + x->bit;
    long long ys = static_cast<long long>(y->word) * m.bitsInWord + y->bit;
    return xs < ys + y->bits && ys < xs + x->bits;
}

// ================================================================== blocks

void Layout::block(BlockShape* shape) {
    BlockShape* c = shape->contents();
    if (c != shape) {
        shape->words = c->words;
        shape->laidOut = c->laidOut;
        return;
    }
    long long total = 0;
    for (Symbol* sym : shape->components) {
        if (shape->overlaid.count(sym) > 0) {
            continue;
        }
        long long w = words(sym);
        if (w < 0) {
            return;
        }
        total += w;
    }
    for (long long w : shape->overlayWords) {
        if (w < 0) {
            return;
        }
        total += w;
    }
    shape->words = static_cast<int>(total);
    shape->laidOut = true;
}

long long Layout::words(Symbol* sym) const {
    if (auto* i = sym->as<ItemSymbol>()) {
        return i->type.isError() ? -1 : types.words(types.storageBits(i->type));
    }
    if (auto* t = sym->as<TableSymbol>()) {
        return tableWords(t->shape);
    }
    if (auto* b = sym->as<BlockSymbol>()) {
        return b->shape->contents()->laidOut ? b->shape->contents()->words : -1;
    }
    return -1;
}

long long Layout::tableWords(const TableShape* t) const {
    long long n = t->entries();
    if (n < 0 || !t->laidOut) {
        return -1;
    }
    if (t->tight()) {
        long long perWord = std::max(1, m.bitsInWord / std::max(1, t->bitsPerEntry));
        return (n + perWord - 1) / perWord;
    }
    return n * t->wordsPerEntry;
}

long long Layout::occupiedBits(const BFormula* x) const {
    using K = BFormula::K;
    switch (x->k) {
        case K::ItemRef:
            return types.storageBits(x->item()->type);
        case K::TableItemRef: {
            const TableItemSymbol* item = x->tableItem();
            const TableShape* owner = item->owner;
            bool pack = owner->specified || owner->tight() || Types::packing(owner, item) != 'N';
            return pack ? item->bits : types.storageBits(item->type);
        }
        case K::TableRef: {
            TableShape* shape = x->table()->shape;
            if (!x->subscript.present) {
                return types.tableBits(shape);
            }
            return shape->tight() ? shape->bitsPerEntry : static_cast<long long>(shape->wordsPerEntry) * m.bitsInWord;
        }
        case K::BlockRef:
            return static_cast<long long>(x->block()->shape->contents()->words) * m.bitsInWord;
        default:
            return std::max(types.bitSize(x->type), 0LL);
    }
}

}  // namespace j73
