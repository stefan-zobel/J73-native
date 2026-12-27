#include "support/source.h"

#include <algorithm>
#include <deque>
#include <stdexcept>

namespace j73 {

std::string Position::str() const { return std::to_string(line) + ":" + std::to_string(column); }

SourceText::SourceText(std::string name, std::string text, const Origin* origin)
    : name_(std::move(name)), text_(std::move(text)), origin_(origin) {
    lineStarts_.push_back(0);
    for (int i = 0; i < static_cast<int>(text_.size()); i++) {
        if (text_[i] == '\n') {
            lineStarts_.push_back(i + 1);
        }
    }
}

const SourceText* SourceText::make(std::string name, std::string text, const Origin* origin) {
    return new SourceText(std::move(name), std::move(text), origin);
}

Position SourceText::position(int offset) const {
    auto it = std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset);
    int line = static_cast<int>(it - lineStarts_.begin()) - 1;
    int start = lineStarts_[line];
    int column = utf16Length(std::string_view(text_).substr(start, offset - start)) + 1;
    return {line + 1, column};
}

Span::Span(const SourceText* s, int b, int e) : source(s), start(b), end(e) {
    if (b < 0 || e < b || e > s->length()) {
        throw std::logic_error("bad span " + std::to_string(b) + ".." + std::to_string(e) + " in " + s->name());
    }
}

Span Span::to(const Span& other) const {
    if (other.source != source) {
        return *this;
    }
    return Span(source, std::min(start, other.start), std::max(end, other.end));
}

Span Span::root() const {
    Span s = *this;
    while (s.source->origin() != nullptr) {
        s = *s.source->origin()->site;
    }
    return s;
}

std::string Diagnostic::fullMessage() const {
    std::string sb = message;
    if (whole) {
        return sb;
    }
    const SourceText* s = span.source;
    while (s->origin() != nullptr) {
        const Origin* o = s->origin();
        Position p = o->site->position();
        sb += o->kind == Origin::Kind::Define ? " (in the expansion of " : " (in the copy of ";
        sb += o->name + " at " + o->site->source->name() + ":" + p.str() + ")";
        s = o->site->source;
    }
    return sb;
}

static const char* severityName(Severity s) {
    switch (s) {
        case Severity::Error: return "error";
        case Severity::Warning: return "warning";
        default: return "note";
    }
}

std::string Diagnostic::str() const {
    if (whole) {
        return std::string(severityName(severity)) + ": " + message;
    }
    Span root = span.root();
    Position p = root.position();
    return root.source->name() + ":" + p.str() + ": " + severityName(severity) + ": " + fullMessage();
}

int Diagnostic::line() const { return whole ? 0 : span.root().position().line; }

bool Diagnostics::hasErrors() const {
    return std::any_of(list_.begin(), list_.end(), [](const Diagnostic& d) { return d.severity == Severity::Error; });
}

std::string upper(std::string_view s) {
    std::string r(s);
    for (char& c : r) {
        c = upperChar(c);
    }
    return r;
}

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + 32);
        }
    }
    return r;
}

std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    size_t i = 0;
    while ((i = s.find(from, i)) != std::string::npos) {
        s.replace(i, from.size(), to);
        i += to.size();
    }
    return s;
}

/// Decodes one code point at `i`, advancing it; malformed bytes stand for themselves.
static unsigned decode(std::string_view s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    if (n <= 0 || i + n >= s.size()) {
        i++;
        return c;
    }
    unsigned v = c & (0xFF >> (n + 2));
    for (int k = 1; k <= n; k++) {
        unsigned char d = static_cast<unsigned char>(s[i + k]);
        if ((d & 0xC0) != 0x80) {
            i++;
            return c;
        }
        v = (v << 6) | (d & 0x3F);
    }
    i += n + 1;
    return v;
}

int utf16Length(std::string_view utf8) {
    int n = 0;
    for (size_t i = 0; i < utf8.size();) {
        n += decode(utf8, i) > 0xFFFF ? 2 : 1;
    }
    return n;
}

std::string toLatin1(std::string_view utf8) {
    std::string r;
    for (size_t i = 0; i < utf8.size();) {
        unsigned v = decode(utf8, i);
        if (v > 0xFFFF) {
            r += "??";
        } else {
            r += v > 0xFF ? '?' : static_cast<char>(v);
        }
    }
    return r;
}

std::string latin1ToUtf8(std::string_view latin1) {
    std::string r;
    for (char ch : latin1) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x80) {
            r += ch;
        } else {
            r += static_cast<char>(0xC0 | (c >> 6));
            r += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return r;
}

}  // namespace j73
