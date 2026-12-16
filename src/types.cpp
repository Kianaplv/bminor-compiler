#include "bminor/types.h"

namespace bminor {

namespace {
TypePtr makeSimple(Type::Kind k) {
    auto t = std::make_shared<Type>();
    t->kind = k;
    return t;
}
}  // namespace

TypePtr Type::integer() { static TypePtr t = makeSimple(Kind::Integer); return t; }
TypePtr Type::boolean() { static TypePtr t = makeSimple(Kind::Boolean); return t; }
TypePtr Type::character() { static TypePtr t = makeSimple(Kind::Char); return t; }
TypePtr Type::string() { static TypePtr t = makeSimple(Kind::String); return t; }
TypePtr Type::voidType() { static TypePtr t = makeSimple(Kind::Void); return t; }
TypePtr Type::error() { static TypePtr t = makeSimple(Kind::Error); return t; }

TypePtr Type::array(TypePtr element, long long size) {
    auto t = std::make_shared<Type>();
    t->kind = Kind::Array;
    t->element = element ? std::move(element) : error();
    t->size = size;
    return t;
}

TypePtr Type::function(TypePtr ret, std::vector<TypePtr> params) {
    auto t = std::make_shared<Type>();
    t->kind = Kind::Function;
    t->ret = ret ? std::move(ret) : error();
    t->params = std::move(params);
    return t;
}

bool Type::containsError() const {
    switch (kind) {
        case Kind::Error: return true;
        case Kind::Array: return element->containsError();
        case Kind::Function:
            if (ret->containsError()) return true;
            for (const TypePtr& p : params)
                if (p->containsError()) return true;
            return false;
        default: return false;
    }
}

std::string Type::str() const {
    switch (kind) {
        case Kind::Integer: return "integer";
        case Kind::Boolean: return "boolean";
        case Kind::Char: return "char";
        case Kind::String: return "string";
        case Kind::Void: return "void";
        case Kind::Error: return "<error>";
        case Kind::Array:
            return "array [" + (size >= 0 ? std::to_string(size) : std::string()) + "] " +
                   element->str();
        case Kind::Function: {
            std::string s = "function " + ret->str() + " (";
            for (std::size_t i = 0; i < params.size(); ++i) s += (i ? ", " : "") + params[i]->str();
            return s + ")";
        }
    }
    return "?";
}

std::string Type::signature() const {
    if (kind != Kind::Function) return str();
    std::string s = "(";
    for (std::size_t i = 0; i < params.size(); ++i) s += (i ? ", " : "") + params[i]->str();
    return s + ") -> " + ret->str();
}

bool typeEquals(const Type& a, const Type& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case Type::Kind::Array:
            return a.size == b.size && typeEquals(*a.element, *b.element);
        case Type::Kind::Function:
            if (!typeEquals(*a.ret, *b.ret) || a.params.size() != b.params.size()) return false;
            for (std::size_t i = 0; i < a.params.size(); ++i)
                if (!typeEquals(*a.params[i], *b.params[i])) return false;
            return true;
        default:
            return true;
    }
}

bool argCompatible(const Type& param, const Type& arg) {
    if (param.kind == Type::Kind::Array && arg.kind == Type::Kind::Array) {
        if (param.size >= 0 && param.size != arg.size) return false;
        return typeEquals(*param.element, *arg.element);
    }
    return typeEquals(param, arg);
}

}  // namespace bminor
