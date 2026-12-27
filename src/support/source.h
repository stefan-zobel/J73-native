// Source texts, positions in them, and diagnostics.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace j73 {

struct Span;

/// How a substituted text came into being.
struct Origin {
    enum class Kind {
        Define,  ///< a define-call (1589C 2.4.1)
        Copy     ///< a copy-directive (1589C 9.2.1)
    };
    Kind kind;
    std::string name;  ///< the define-name, or the file name of a copy-directive
    const Span* site;  ///< the define-call or copy-directive in the enclosing text
};

/// A 1-based line and column. The column counts UTF-16 code units, so that positions are those
/// that an implementation working on 16-bit characters reports.
struct Position {
    int line;
    int column;
    std::string str() const;
};

/// The text of a source unit, or of a text produced during scanning: the expansion of a
/// define-call or the contents of a copied file. The text is UTF-8. Source texts live until the
/// program ends.
class SourceText {
public:
    /// A text substituted at `origin`, or a source unit if `origin` is null.
    static const SourceText* make(std::string name, std::string text, const Origin* origin = nullptr);

    const std::string& name() const { return name_; }
    const std::string& text() const { return text_; }
    const Origin* origin() const { return origin_; }
    int length() const { return static_cast<int>(text_.size()); }
    Position position(int offset) const;

private:
    SourceText(std::string name, std::string text, const Origin* origin);
    std::string name_;
    std::string text_;
    const Origin* origin_;
    std::vector<int> lineStarts_;
};

/// A range of characters in a source text.
struct Span {
    const SourceText* source = nullptr;
    int start = 0;
    int end = 0;

    Span() = default;
    Span(const SourceText* s, int b, int e);
    /// The smallest span that covers this span and `other`, if both are in the same text.
    Span to(const Span& other) const;
    /// The span in the source unit that this span stems from.
    Span root() const;
    Position position() const { return source->position(start); }
    std::string text() const { return source->text().substr(start, end - start); }
    std::string str() const { return source->name() + ":" + position().str(); }
};

enum class Severity { Error, Warning, Note };

/// A message about a place in the program.
struct Diagnostic {
    Severity severity;
    Span span;
    std::string message;
    bool whole = false;  ///< about the program as a whole: no place

    /// The message with the chain of define expansions and copies that led to its place.
    std::string fullMessage() const;
    /// `UNIT:LINE:COLUMN: severity: message`, the position being that in the source unit.
    std::string str() const;
    int line() const;
};

/// Collects diagnostics. Reporting can be muted (for text suppressed by !SKIP) and the collection
/// can be rolled back to an earlier size (when the token stream is rescanned).
class Diagnostics {
public:
    void error(const Span& span, std::string message) { add({Severity::Error, span, std::move(message)}); }
    void warning(const Span& span, std::string message) { add({Severity::Warning, span, std::move(message)}); }
    void add(Diagnostic d) {
        if (muted_ == 0) {
            list_.push_back(std::move(d));
        }
    }
    void mute() { muted_++; }
    void unmute() { muted_--; }
    int mark() const { return static_cast<int>(list_.size()); }
    void truncate(int mark) { list_.resize(mark); }
    bool hasErrors() const;
    const std::vector<Diagnostic>& all() const { return list_; }

private:
    std::vector<Diagnostic> list_;
    int muted_ = 0;
};

// ---- text helpers

/// The text with its ASCII letters in upper case.
std::string upper(std::string_view s);
std::string lower(std::string_view s);
inline char upperChar(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; }
/// The text with every occurrence of `from` replaced by `to`.
std::string replaceAll(std::string s, std::string_view from, std::string_view to);
/// The number of UTF-16 code units of a UTF-8 text.
int utf16Length(std::string_view utf8);
/// A UTF-8 text as one byte per UTF-16 code unit: the unit itself up to 255, '?' above.
std::string toLatin1(std::string_view utf8);
/// One byte per character (ISO 8859-1) as UTF-8.
std::string latin1ToUtf8(std::string_view latin1);

}  // namespace j73
