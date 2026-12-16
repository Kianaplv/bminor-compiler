#include "bminor/ast.h"

#include <ostream>

namespace bminor {

namespace {

std::string at(const Node& n) { return "loc=" + n.loc.lineCol(); }

void add(ChildList& out, const char* name, const Node* n) {
    if (n) out.emplace_back(name, n);
}

template <class Vec>
void addAll(ChildList& out, const char* name, const Vec& v) {
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i]) out.emplace_back(std::string(name) + "[" + std::to_string(i) + "]", v[i].get());
    }
}

std::string quoteChar(char c) {
    switch (c) {
        case '\n': return "\\n";
        case '\t': return "\\t";
        case '\r': return "\\r";
        case '\0': return "\\0";
        default: return std::string(1, c);
    }
}

std::string escapeForDump(const std::string& s) {
    std::string r;
    for (char c : s) r += quoteChar(c);
    return r;
}

}  // namespace

// ---- expressions
std::string Identifier::label() const { return "Identifier(name='" + name + "', " + at(*this) + ")"; }
std::string IntLiteral::label() const { return "IntLiteral(value=" + std::to_string(value) + ", " + at(*this) + ")"; }
std::string CharLiteral::label() const { return "CharLiteral(value='" + quoteChar(value) + "', " + at(*this) + ")"; }
std::string StringLiteral::label() const { return "StringLiteral(value=\"" + escapeForDump(value) + "\", " + at(*this) + ")"; }
std::string BoolLiteral::label() const { return std::string("BoolLiteral(value=") + (value ? "true" : "false") + ", " + at(*this) + ")"; }

std::string BinaryExpr::label() const { return "BinaryExpr(op='" + op + "')"; }
void BinaryExpr::children(ChildList& o) const { add(o, "left", lhs.get()); add(o, "right", rhs.get()); }

std::string UnaryExpr::label() const { return "UnaryExpr(op='" + op + "', " + at(*this) + ")"; }
void UnaryExpr::children(ChildList& o) const { add(o, "operand", operand.get()); }

std::string PostfixExpr::label() const { return "PostfixExpr(op='" + op + "')"; }
void PostfixExpr::children(ChildList& o) const { add(o, "operand", operand.get()); }

std::string AssignExpr::label() const { return "AssignExpr"; }
void AssignExpr::children(ChildList& o) const { add(o, "target", target.get()); add(o, "value", value.get()); }

std::string CallExpr::label() const {
    if (auto* id = dynamic_cast<const Identifier*>(callee.get()))
        return "CallExpr(callee='" + id->name + "', " + at(*this) + ")";
    return "CallExpr(" + at(*this) + ")";
}
void CallExpr::children(ChildList& o) const {
    if (!dynamic_cast<const Identifier*>(callee.get())) add(o, "callee", callee.get());
    addAll(o, "args", args);
}

std::string IndexExpr::label() const { return "IndexExpr"; }
void IndexExpr::children(ChildList& o) const { add(o, "base", base.get()); add(o, "index", index.get()); }

std::string InitList::label() const { return "InitList(" + at(*this) + ")"; }
void InitList::children(ChildList& o) const { addAll(o, "elem", elements); }

std::string ErrorExpr::label() const { return "ErrorExpr(" + at(*this) + ")"; }

// ---- types
std::string TypeNode::label() const {
    switch (kind) {
        case Kind::Integer: return "Type(integer)";
        case Kind::Boolean: return "Type(boolean)";
        case Kind::Char: return "Type(char)";
        case Kind::String: return "Type(string)";
        case Kind::Void: return "Type(void)";
        case Kind::Array: return "ArrayType";
    }
    return "Type(?)";
}
void TypeNode::children(ChildList& o) const { add(o, "size", size.get()); add(o, "element", element.get()); }

// ---- statements
std::string Block::label() const { return "Block(" + at(*this) + ")"; }
void Block::children(ChildList& o) const { addAll(o, "stmt", stmts); }

std::string IfStmt::label() const { return "IfStmt(" + at(*this) + ")"; }
void IfStmt::children(ChildList& o) const {
    add(o, "cond", cond.get()); add(o, "then", thenBranch.get()); add(o, "else", elseBranch.get());
}

std::string ForStmt::label() const { return "ForStmt(" + at(*this) + ")"; }
void ForStmt::children(ChildList& o) const {
    add(o, "init", init.get()); add(o, "cond", cond.get()); add(o, "step", step.get()); add(o, "body", body.get());
}

std::string WhileStmt::label() const { return "WhileStmt(" + at(*this) + ")"; }
void WhileStmt::children(ChildList& o) const { add(o, "cond", cond.get()); add(o, "body", body.get()); }

std::string PrintStmt::label() const { return "PrintStmt(" + at(*this) + ")"; }
void PrintStmt::children(ChildList& o) const { addAll(o, "arg", args); }

std::string ReturnStmt::label() const { return "ReturnStmt"; }
void ReturnStmt::children(ChildList& o) const { add(o, "value", value.get()); }

std::string ExprStmt::label() const { return "ExprStmt"; }
void ExprStmt::children(ChildList& o) const { add(o, "expr", expr.get()); }

std::string ErrorStmt::label() const { return "ErrorStmt(" + at(*this) + ")"; }

// ---- declarations
std::string Param::label() const { return "Param(name='" + name + "', " + at(*this) + ")"; }
void Param::children(ChildList& o) const { add(o, "type", declType.get()); }

std::string VarDecl::label() const { return "VarDecl(name='" + name + "', " + at(*this) + ")"; }
void VarDecl::children(ChildList& o) const { add(o, "type", declType.get()); add(o, "init", init.get()); }

std::string FuncDecl::label() const {
    return std::string(body ? "FuncDecl" : "FuncProto") + "(name='" + name + "', " + at(*this) + ")";
}
void FuncDecl::children(ChildList& o) const {
    add(o, "returns", returnType.get());
    addAll(o, "param", params);
    add(o, "body", body.get());
}

std::string Program::label() const { return "Program"; }
void Program::children(ChildList& o) const { addAll(o, "decl", decls); }

// ---- dump
static void dumpRec(const Node& n, const std::string& name, int depth, std::ostream& os) {
    os << std::string(static_cast<std::size_t>(depth) * 2, ' ');
    if (!name.empty()) os << name << ": ";
    os << n.label();
    // After semantic analysis every expression carries its computed type.
    if (n.type && dynamic_cast<const Expr*>(&n)) os << " : " << n.type->str();
    os << '\n';
    ChildList kids;
    n.children(kids);
    for (auto& [childName, child] : kids) dumpRec(*child, childName, depth + 1, os);
}

void dumpAst(const Node& node, std::ostream& os) { dumpRec(node, "", 0, os); }

}  // namespace bminor
