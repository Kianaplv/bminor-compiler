// ast.h - abstract syntax tree for B-Minor.
//
// Every node stores the SourceLoc of its FIRST token, the byte offset just past its
// LAST token (`endOffset`, used for diagnostic lengths and for the scope ranges that
// code completion relies on) and a `type` slot that is null after parsing and is
// filled in by the semantic analyzer (phase 2) for every expression.
#pragma once

#include <iosfwd>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bminor/source.h"
#include "bminor/types.h"

namespace bminor {

struct Node;
using ChildList = std::vector<std::pair<std::string, const Node*>>;

struct Node {
    SourceLoc loc;                    // first token of this construct
    std::size_t endOffset = 0;        // byte offset just after the last token
    mutable TypePtr type;             // computed type; null until semantic analysis

    explicit Node(SourceLoc l) : loc(std::move(l)) {}
    virtual ~Node() = default;
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    virtual std::string label() const = 0;                 // one-line description
    virtual void children(ChildList&) const {}             // named children, in source order
};

struct Expr : Node { using Node::Node; };
struct Stmt : Node { using Node::Node; };
struct Decl : Stmt { using Stmt::Stmt; };   // declarations may appear as statements

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

// ---------------------------------------------------------------- expressions

struct Identifier : Expr {
    using Expr::Expr;
    std::string name;
    std::string label() const override;
};

struct IntLiteral : Expr {
    using Expr::Expr;
    long long value = 0;
    std::string label() const override;
};

struct CharLiteral : Expr {
    using Expr::Expr;
    char value = 0;
    std::string label() const override;
};

struct StringLiteral : Expr {
    using Expr::Expr;
    std::string value;   // escape sequences already decoded
    std::string label() const override;
};

struct BoolLiteral : Expr {
    using Expr::Expr;
    bool value = false;
    std::string label() const override;
};

struct BinaryExpr : Expr {
    using Expr::Expr;
    std::string op;
    SourceLoc opLoc;
    ExprPtr lhs, rhs;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct UnaryExpr : Expr {            // prefix: - !
    using Expr::Expr;
    std::string op;
    ExprPtr operand;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct PostfixExpr : Expr {          // postfix: ++ --
    using Expr::Expr;
    std::string op;
    ExprPtr operand;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct AssignExpr : Expr {
    using Expr::Expr;
    ExprPtr target, value;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct CallExpr : Expr {
    using Expr::Expr;
    ExprPtr callee;
    std::vector<ExprPtr> args;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct IndexExpr : Expr {
    using Expr::Expr;
    ExprPtr base, index;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct InitList : Expr {             // { 1, 2, 3 } array initializer (may nest)
    using Expr::Expr;
    std::vector<ExprPtr> elements;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct ErrorExpr : Expr {            // placeholder produced during error recovery
    using Expr::Expr;
    std::string label() const override;
};

// ---------------------------------------------------------------------- types

struct TypeNode : Node {
    enum class Kind { Integer, Boolean, Char, String, Void, Array };
    using Node::Node;
    Kind kind = Kind::Integer;
    ExprPtr size;                         // Array only; may be null for `array []`
    std::unique_ptr<TypeNode> element;    // Array only
    std::string label() const override;
    void children(ChildList& out) const override;
};

// ----------------------------------------------------------------- statements

struct Block : Stmt {
    using Stmt::Stmt;
    std::vector<StmtPtr> stmts;
    bool closed = true;               // false if the closing '}' was missing (block runs to EOF)
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct IfStmt : Stmt {
    using Stmt::Stmt;
    ExprPtr cond;
    StmtPtr thenBranch, elseBranch;   // elseBranch may be null
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct ForStmt : Stmt {
    using Stmt::Stmt;
    ExprPtr init, cond, step;         // each may be null
    StmtPtr body;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct WhileStmt : Stmt {
    using Stmt::Stmt;
    ExprPtr cond;
    StmtPtr body;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct PrintStmt : Stmt {
    using Stmt::Stmt;
    std::vector<ExprPtr> args;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct ReturnStmt : Stmt {
    using Stmt::Stmt;
    ExprPtr value;                    // may be null
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct ExprStmt : Stmt {
    using Stmt::Stmt;
    ExprPtr expr;
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct ErrorStmt : Stmt {            // placeholder produced during error recovery
    using Stmt::Stmt;
    std::string label() const override;
};

// --------------------------------------------------------------- declarations

struct Param : Node {
    using Node::Node;
    std::string name;
    SourceLoc nameLoc;
    std::unique_ptr<TypeNode> declType;   // null if the parameter was malformed
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct VarDecl : Decl {
    using Decl::Decl;
    std::string name;
    SourceLoc nameLoc;
    std::unique_ptr<TypeNode> declType;
    ExprPtr init;                         // expression or InitList; may be null
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct FuncDecl : Decl {
    using Decl::Decl;
    std::string name;
    SourceLoc nameLoc;
    std::unique_ptr<TypeNode> returnType;
    std::vector<std::unique_ptr<Param>> params;
    std::unique_ptr<Block> body;          // null for a prototype
    std::string label() const override;
    void children(ChildList& out) const override;
};

struct Program : Node {
    using Node::Node;
    std::vector<StmtPtr> decls;           // Decl or ErrorStmt
    std::string label() const override;
    void children(ChildList& out) const override;
};

// Pretty-prints a tree, one node per line, indented by depth.
void dumpAst(const Node& node, std::ostream& os);

}  // namespace bminor
