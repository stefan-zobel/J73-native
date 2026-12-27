#include "emit_c/emit_c.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace j73 {

namespace {

using namespace ir;

const char* typeName(Ty t) {
    switch (t) {
        case Ty::Void: return "void";
        case Ty::I64: return "int64_t";
        case Ty::U64: return "uint64_t";
        case Ty::F32: return "float";
        case Ty::F64: return "double";
        case Ty::Bytes: return "uint8_t*";
        case Ty::Words: return "uint64_t*";
        default: return "const char* const*";
    }
}

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (char ch : s) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 0x20 || c >= 0x7F || c == '?') {
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "\\%03o", c);
            out += buffer;
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

/// The type of the elements of an array of values.
std::string elementType(const Var* v) {
    if (v->ty == Ty::F32 || v->ty == Ty::F64) {
        return typeName(v->ty);
    }
    return std::string(v->ty == Ty::U64 || !v->elementSigned ? "uint" : "int") + std::to_string(v->elementBits) + "_t";
}

struct Emitter {
    const Module& m;
    bool lines;
    std::string out;
    std::string tables;  // the lists of names, written before the functions
    std::map<std::vector<std::string>, std::string> nameTables;
    std::string path;

    std::string integer(int64_t v, Ty t) {
        char buffer[64];
        if (t == Ty::U64) {
            std::snprintf(buffer, sizeof buffer, "UINT64_C(%" PRIu64 ")", static_cast<uint64_t>(v));
        } else if (v == INT64_MIN) {
            return "INT64_MIN";
        } else {
            std::snprintf(buffer, sizeof buffer, "INT64_C(%" PRId64 ")", v);
        }
        return buffer;
    }

    std::string floating(double v, Ty t) {
        char buffer[64];
        std::snprintf(buffer, sizeof buffer, "%a", v);
        return std::string(buffer) + (t == Ty::F32 ? "f" : "");
    }

    std::string names(const std::vector<std::string>& list) {
        auto it = nameTables.find(list);
        if (it != nameTables.end()) {
            return it->second;
        }
        std::string name = "j73_names_" + std::to_string(nameTables.size());
        tables += "static const char* const " + name + "[] = {";
        for (size_t i = 0; i < list.size(); i++) {
            tables += (i > 0 ? ", " : "") + quoted(list[i]);
        }
        tables += "};\n";
        nameTables[list] = name;
        return name;
    }

    std::string binary(const Expr* e, const char* op) {
        return "(" + expr(e->args[0]) + " " + op + " " + expr(e->args[1]) + ")";
    }

    std::string wrapping(const Expr* e, const char* op) {
        if (e->ty == Ty::I64) {
            return "(int64_t)((uint64_t)" + expr(e->args[0]) + " " + op + " (uint64_t)" + expr(e->args[1]) + ")";
        }
        return binary(e, op);
    }

    std::string expr(const Expr* e) {
        switch (e->k) {
            case Expr::K::Int:
                return integer(e->i, e->ty);
            case Expr::K::Float:
                return floating(e->f, e->ty);
            case Expr::K::Chars:
                return "((uint8_t*)" + quoted(e->text) + ")";
            case Expr::K::Names:
                return e->names.empty() ? "((const char* const*)0)" : names(e->names);
            case Expr::K::Text:
                return quoted(e->text);
            case Expr::K::At:
                return "at";
            case Expr::K::Var:
                if (e->var->placed) {
                    return "(" + (e->var->base != nullptr ? e->var->base->name : std::string("j73_mem")) + " + "
                            + std::to_string(e->var->offset) + ")";
                }
                return e->var->pointer ? "(*" + e->var->name + ")" : e->var->name;
            case Expr::K::Elem: {
                std::string s = e->var->name + "[" + expr(e->args[0]) + "]";
                return elementType(e->var) == typeName(e->ty) ? s : std::string("(") + typeName(e->ty) + ")" + s;
            }
            case Expr::K::Addr:
                return e->var->pointer ? e->var->name : "(&" + e->var->name + ")";
            case Expr::K::Call: {
                size_t first = 0;
                std::string s = e->text;
                if (e->proto != nullptr) {
                    // through the address of the function
                    s = std::string("((") + typeName(e->proto->result) + " (*)(";
                    for (size_t i = 0; i < e->proto->params.size(); i++) {
                        s += (i > 0 ? ", " : "") + parameterType(e->proto->params[i]);
                    }
                    s += "))(uintptr_t)" + expr(e->args[0]) + ")";
                    first = 1;
                }
                s += "(";
                for (size_t i = first; i < e->args.size(); i++) {
                    s += (i > first ? ", " : "") + expr(e->args[i]);
                }
                return s + ")";
            }
            case Expr::K::Func:
                return "(uint64_t)(uintptr_t)&" + e->text;
            case Expr::K::As: {
                const Var* v = e->var;
                if (v->count > 0 || v->pointer || v->ty == Ty::Bytes || v->ty == Ty::Words) {
                    return "((" + parameterType(v) + ")(uintptr_t)" + expr(e->args[0]) + ")";
                }
                return "((" + parameterType(v) + ")" + expr(e->args[0]) + ")";
            }
            case Expr::K::Op:
                break;
        }
        switch (e->op) {
            case Op::Add: return wrapping(e, "+");
            case Op::Sub: return wrapping(e, "-");
            case Op::Mul: return wrapping(e, "*");
            case Op::Neg:
                // zero minus zero is zero, where the negation of zero would have a sign
                return (e->ty == Ty::I64 ? "(int64_t)(UINT64_C(0) - (uint64_t)"
                        : e->ty == Ty::F32 ? "(0.0f - " : "(0.0 - ") + expr(e->args[0]) + ")";
            case Op::Eq: return "(uint64_t)" + binary(e, "==");
            case Op::Ne: return "(uint64_t)" + binary(e, "!=");
            case Op::Lt: return "(uint64_t)" + binary(e, "<");
            case Op::Gt: return "(uint64_t)" + binary(e, ">");
            case Op::Le: return "(uint64_t)" + binary(e, "<=");
            case Op::Ge: return "(uint64_t)" + binary(e, ">=");
            case Op::And: return binary(e, "&");
            case Op::Or: return binary(e, "|");
            case Op::Xor: return binary(e, "^");
            case Op::Not: return "(~" + expr(e->args[0]) + ")";
            case Op::Shl: return binary(e, "<<");
            case Op::Shr: return binary(e, ">>");
            case Op::AndThen: return "(uint64_t)" + binary(e, "&&");
            case Op::OrElse: return "(uint64_t)" + binary(e, "||");
            case Op::Select:
                return "(" + expr(e->args[0]) + " ? " + expr(e->args[1]) + " : " + expr(e->args[2]) + ")";
            case Op::ToI64: return "(int64_t)" + expr(e->args[0]);
            case Op::ToU64: return "(uint64_t)" + expr(e->args[0]);
            case Op::ToF32: return "(float)" + expr(e->args[0]);
            case Op::ToF64: return "(double)" + expr(e->args[0]);
            case Op::Offset: return "(" + expr(e->args[0]) + " + " + expr(e->args[1]) + ")";
        }
        return "0";
    }

    int line = 0;  // the J73 line of the statement being written

    /// Begins a line of the C program: every line of a statement carries the J73 line of the
    /// statement, so that a debugger stops where the statement begins.
    void indent(int n) {
        if (lines && line > 0) {
            out += "#line " + std::to_string(line) + " " + quoted(path) + "\n";
        }
        out.append(static_cast<size_t>(4 * n), ' ');
    }

    void stmts(const std::vector<Stmt*>& list, int depth) {
        for (const Stmt* s : list) {
            stmt(s, depth);
        }
    }

    void stmt(const Stmt* s, int depth) {
        switch (s->k) {
            case Stmt::K::At:
                line = m.sites[static_cast<size_t>(s->site)].line;
                indent(depth);
                out += "at = " + std::to_string(s->site) + ";\n";
                break;
            case Stmt::K::Assign:
                indent(depth);
                if (s->index != nullptr) {
                    std::string type = elementType(s->var);
                    std::string value = expr(s->value);
                    out += s->var->name + "[" + expr(s->index) + "] = "
                            + (type == typeName(s->value->ty) ? value : "(" + type + ")(" + value + ")") + ";\n";
                    break;
                }
                out += (s->var->pointer ? "*" : "") + s->var->name + " = " + expr(s->value) + ";\n";
                break;
            case Stmt::K::Eval:
                indent(depth);
                out += expr(s->value) + ";\n";
                break;
            case Stmt::K::If:
                indent(depth);
                out += "if (" + expr(s->value) + ") {\n";
                stmts(s->body, depth + 1);
                if (!s->otherwise.empty()) {
                    indent(depth);
                    out += "} else {\n";
                    stmts(s->otherwise, depth + 1);
                }
                indent(depth);
                out += "}\n";
                break;
            case Stmt::K::Loop:
                indent(depth);
                out += "for (;;) {\n";
                stmts(s->body, depth + 1);
                indent(depth);
                out += "}\n";
                break;
            case Stmt::K::Goto:
                indent(depth);
                out += "goto L" + std::to_string(s->label) + ";\n";
                break;
            case Stmt::K::Label:
                out += "L" + std::to_string(s->label) + ":;\n";
                break;
            case Stmt::K::Return:
                indent(depth);
                out += s->value != nullptr ? "return " + expr(s->value) + ";\n" : "return;\n";
                break;
            case Stmt::K::Block:
                stmts(s->body, depth);
                break;
        }
    }

    /// The type of a parameter.
    std::string parameterType(const Var* v) {
        if (v->count > 0) {
            return v->ty == Ty::Bytes ? "uint8_t*" : "uint64_t*";
        }
        return std::string(typeName(v->ty)) + (v->pointer ? "*" : "");
    }

    std::string declaration(const Var* v, bool param) {
        std::string s;
        if (v->elementBits > 0) {
            return elementType(v) + " " + v->name + "[" + std::to_string(v->count) + "]";
        }
        if (v->count > 0) {
            if (param) {
                return std::string(v->ty == Ty::Bytes ? "uint8_t* " : "uint64_t* ") + v->name;
            }
            return std::string(v->ty == Ty::Bytes ? "uint8_t " : "uint64_t ") + v->name + "[" + std::to_string(v->count)
                    + "]";
        }
        return std::string(typeName(v->ty)) + (v->pointer ? "* " : " ") + v->name;
    }

    std::string prototype(const Function* f) {
        std::string s = std::string("static ") + typeName(f->result) + " " + f->name + "(";
        for (size_t i = 0; i < f->params.size(); i++) {
            s += (i > 0 ? ", " : "") + declaration(f->params[i], true);
        }
        return s + (f->params.empty() ? "void)" : ")");
    }

    /// The constant for an element of an array of values, from its bits.
    std::string element(const Var* v, uint64_t bits) {
        if (v->ty == Ty::F32) {
            uint32_t raw = static_cast<uint32_t>(bits);
            float f;
            std::memcpy(&f, &raw, sizeof f);
            return floating(f, v->ty);
        }
        if (v->ty == Ty::F64) {
            double d;
            std::memcpy(&d, &bits, sizeof d);
            return floating(d, v->ty);
        }
        return integer(static_cast<int64_t>(bits), v->ty);
    }

    void variable(const Var* v, int depth) {
        indent(depth);
        out += (v->isStatic ? "static " : "") + declaration(v, false);
        if (v->count > 0) {
            if (!v->words.empty() && v->elementBits > 0) {
                out += " = {";
                for (size_t i = 0; i < v->words.size(); i++) {
                    out += (i > 0 ? ", " : "") + element(v, v->words[i]);
                }
                out += "}";
            } else if (!v->words.empty()) {
                out += " = {";
                for (size_t i = 0; i < v->words.size(); i++) {
                    char buffer[40];
                    std::snprintf(buffer, sizeof buffer, "%sUINT64_C(0x%" PRIx64 ")", i > 0 ? ", " : "", v->words[i]);
                    out += buffer;
                }
                out += "}";
            } else if (!v->bytes.empty()) {
                out += " = {";
                for (size_t i = 0; i < v->bytes.size(); i++) {
                    out += (i > 0 ? "," : "") + std::to_string(static_cast<unsigned char>(v->bytes[i]));
                }
                out += "}";
            } else if (!v->isStatic) {
                out += " = {0}";
            }
        } else if (v->hasInitial) {
            out += " = " + (v->ty == Ty::F32 || v->ty == Ty::F64 ? floating(v->initialFloat, v->ty)
                                                                 : integer(v->initialInt, v->ty));
        } else if (!v->isStatic) {
            out += " = 0";
        }
        out += ";";
        if (!v->comment.empty()) {
            out += "  /* " + v->comment + " */";
        }
        out += "\n";
    }

    std::string run() {
        path = m.sourcePath;
        std::string head = "/* Written by J73-native. */\n#include \"j73rt.h\"\n";
        if (!m.devices.empty()) {
            head += "#include \"j73bus.h\"\n";
        }
        head += "\n";
        head += "static const j73_site j73_sites[] = {\n";
        for (const Site& s : m.sites) {
            head += "    {" + quoted(s.file) + ", " + std::to_string(s.line) + ", " + std::to_string(s.column) + "},\n";
        }
        head += "    {\"\", 0, 0}\n};\n\n";
        for (const Var* v : m.statics) {
            variable(v, 0);
        }
        out += "\n";
        for (const Function* f : m.functions) {
            out += prototype(f) + ";\n";
        }
        for (const Function* f : m.functions) {
            out += "\n";
            if (!f->comment.empty()) {
                out += "/* " + f->comment + " */\n";
            }
            line = 0;
            out += prototype(f) + " {\n";
            out += "    int at = -1;\n";
            for (const Var* v : f->locals) {
                variable(v, 1);
            }
            stmts(f->body, 1);
            out += "    (void)at;\n}\n";
        }
        std::string load;
        if (m.storage) {
            load = "j73_storage();\n    ";
            int n = 0;
            auto chunk = [&](const Chunk& c, bool reserve) {
                if (reserve) {
                    load += "j73_reserve(" + std::to_string(c.first) + ", " + std::to_string(c.words.size()) + ");\n    ";
                }
                bool any = false;
                for (uint64_t w : c.words) {
                    any = any || w != 0;
                }
                if (!any) {
                    return;
                }
                std::string name = "j73_image_" + std::to_string(n++);
                out += "\nstatic const uint64_t " + name + "[] = {";
                for (size_t i = 0; i < c.words.size(); i++) {
                    char buffer[40];
                    std::snprintf(buffer, sizeof buffer, "%sUINT64_C(0x%" PRIx64 ")", i > 0 ? ", " : "", c.words[i]);
                    out += buffer;
                }
                out += "};\n";
                load += "j73_load(" + std::to_string(c.first) + ", " + std::to_string(c.words.size()) + ", " + name
                        + ");\n    ";
            };
            for (const Chunk& c : m.reserved) {
                chunk(c, true);
            }
            for (const Chunk& c : m.image) {
                chunk(c, false);
            }
        }
        std::string devices;
        for (const std::string& d : m.devices) {
            out += "\nextern const j73bus_device j73bus_device_" + d + ";\n";
            devices += "j73bus_register(&j73bus_device_" + d + ");\n    ";
        }
        out += "\nint main(int argc, char** argv) {\n    j73_start(argc, argv, j73_sites);\n    " + devices + load
                + (m.main != nullptr ? m.main->name + "();\n    " : std::string()) + "j73_end();\n}\n";
        return head + tables + (tables.empty() ? "" : "\n") + out;
    }
};

}  // namespace

std::string emitC(const ir::Module& m, bool lines) {
    Emitter e{m, lines, {}, {}, {}, {}, 0};
    return e.run();
}

}  // namespace j73
