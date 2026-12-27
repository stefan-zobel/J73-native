#include "ast/ast.h"

namespace j73 {

namespace {
void print(const Printable& o, int indent, std::string& sb) {
    using Kind = Printable::Kind;
    switch (o.kind) {
        case Kind::Null:
            sb += "-";
            break;
        case Kind::Raw:
            sb += o.text;
            break;
        case Kind::Quoted:
            sb += '"' + replaceAll(o.text, "\"", "\\\"") + '"';
            break;
        case Kind::Char:
            sb += o.ch == ' ' ? std::string("-") : std::string(1, o.ch);
            break;
        case Kind::Bool:
            sb += o.flag ? "true" : "false";
            break;
        case Kind::List:
            if (o.list.empty()) {
                sb += "[]";
                return;
            }
            sb += '[';
            for (const Printable& e : o.list) {
                sb += '\n';
                sb.append(2 * (indent + 1), ' ');
                print(e, indent + 1, sb);
            }
            sb += ']';
            break;
        case Kind::Record: {
            sb += '(';
            sb += o.node->nodeName();
            FieldList fields;
            o.node->fields(fields);
            for (const auto& [name, v] : fields.fields) {
                if (v.kind == Kind::Null || (v.kind == Kind::List && v.list.empty())
                        || (v.kind == Kind::Bool && !v.flag) || (v.kind == Kind::Char && v.ch == ' ')) {
                    continue;
                }
                sb += ' ' + name + '=';
                print(v, indent + 1, sb);
            }
            sb += ')';
            break;
        }
    }
}
}  // namespace

std::string printTree(const Printable& value) {
    std::string sb;
    print(value, 0, sb);
    return sb;
}

}  // namespace j73
