// Allocates the items of table entries and the components of blocks.
#pragma once

#include <string>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;
class Machine;
class Types;

/// Allocates the items of table entries and the components of blocks (2.1.2.2-2.1.2.4, 2.1.4,
/// 9.11) and checks the positioning constraints.
///
/// Where the standard leaves the layout to the implementation, items are allocated in declaration
/// order (the items of a like-option keep their positions); a packed item takes the first free
/// place in the entry that satisfies the packing rules, or with !ORDER the first such place after
/// the previous item; an unpacked item starts at bit 0 of a word of its own; M packing is D
/// packing; character items of packed entries start on a byte boundary.
class Layout {
public:
    explicit Layout(Analyzer& analyzer);

    void table(TableShape* shape, const Span& span);
    /// Whether two items of a specified table share a bit.
    bool overlap(const TableItemSymbol* x, const TableItemSymbol* y) const;
    /// The size of a block: its components one after the other (2.1.4).
    void block(BlockShape* shape);
    /// The number of words a data object occupies, or -1 if unknown.
    long long words(Symbol* sym) const;
    /// The number of bits a variable actually occupies, for REP (7.0).
    long long occupiedBits(const BFormula* x) const;

private:
    struct Words;
    void totalSize(TableShape* shape, const Span& span);
    bool ordinary(TableShape* shape, const Span& span);
    int wholeWords(int bits) const;
    bool specified(TableShape* shape, const Span& span);
    int position(const Type& type, int word, int bit, bool star, const std::string& name, const Span& span,
            int entrySize, bool tight, int bitsPerEntry, bool explicitBits);
    long long tableWords(const TableShape* t) const;

    Analyzer& a;
    const Machine& m;
    const Types& types;
};

}  // namespace j73
