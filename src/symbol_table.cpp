#include "bminor/symbol_table.h"

#include <algorithm>
#include <ostream>
#include <sstream>

#include "bminor/diagnostics.h"   // jsonString / jsonLoc

namespace bminor {

const char* symbolKindName(SymbolKind k) {
    switch (k) {
        case SymbolKind::Variable: return "variable";
        case SymbolKind::Parameter: return "parameter";
        case SymbolKind::Function: return "function";
    }
    return "?";
}

const char* refKindName(RefKind k) {
    switch (k) {
        case RefKind::Read: return "read";
        case RefKind::Write: return "write";
        case RefKind::ReadWrite: return "read-write";
        case RefKind::Call: return "call";
    }
    return "?";
}

// ------------------------------------------------------------------ Symbol

bool Symbol::isGlobal() const { return scope && scope->kind == Scope::Kind::Global; }

std::string Symbol::signature() const {
    return kind == SymbolKind::Function && type ? type->signature() : std::string();
}

std::string Symbol::describe() const {
    std::string t = type ? type->str() : "<error>";
    switch (kind) {
        case SymbolKind::Variable:
            return std::string(isGlobal() ? "(global variable) " : "(local variable) ") + name + ": " + t;
        case SymbolKind::Parameter:
            return "(parameter) " + name + ": " + t;
        case SymbolKind::Function: {
            if (!type || type->kind != Type::Kind::Function) return "(function) " + name;
            std::string s = "(function) " + name + "(";
            for (std::size_t i = 0; i < type->params.size(); ++i) {
                if (i) s += ", ";
                if (i < paramNames.size() && !paramNames[i].empty()) s += paramNames[i] + ": ";
                s += type->params[i]->str();
            }
            return s + ") -> " + type->ret->str();
        }
    }
    return name;
}

// ------------------------------------------------------------------- Scope

Symbol* Scope::lookupLocal(const std::string& name) const {
    auto it = byName.find(name);
    return it == byName.end() ? nullptr : it->second;
}

std::string Scope::title() const {
    switch (kind) {
        case Kind::Global: return "Global Scope";
        case Kind::Function: return "Function Scope [" + label + "]";
        case Kind::Block: return "Block Scope [" + label + "]";
    }
    return label;
}

// ------------------------------------------------------------- SymbolTable

SymbolTable::SymbolTable() : global_(std::make_unique<Scope>()) {
    global_->kind = Scope::Kind::Global;
    global_->label = "global";
    global_->begin = 0;
    global_->end = static_cast<std::size_t>(-1);
}

Scope* SymbolTable::openScope(Scope* parent, Scope::Kind kind, std::string label,
                              std::size_t begin, std::size_t end) {
    auto s = std::make_unique<Scope>();
    s->kind = kind;
    s->label = std::move(label);
    s->parent = parent;
    s->begin = begin;
    s->end = end;
    s->depth = parent ? parent->depth + 1 : 0;
    s->function = parent ? parent->function : nullptr;
    Scope* raw = s.get();
    parent->children.push_back(std::move(s));
    return raw;
}

Symbol* SymbolTable::declare(Scope* scope, std::unique_ptr<Symbol> sym) {
    sym->scope = scope;
    Symbol* raw = sym.get();
    scope->symbols.push_back(raw);
    scope->byName[raw->name] = raw;
    symbols_.push_back(std::move(sym));
    return raw;
}

Symbol* SymbolTable::lookup(const Scope* from, const std::string& name) const {
    for (const Scope* s = from; s; s = s->parent) {
        if (Symbol* sym = s->lookupLocal(name)) return sym;
    }
    return nullptr;
}

const Scope* SymbolTable::scopeAt(std::size_t offset) const {
    const Scope* cur = global_.get();
    for (;;) {
        const Scope* next = nullptr;
        for (const auto& child : cur->children) {
            if (offset >= child->begin && offset < child->end) next = child.get();   // last match wins
        }
        if (!next) return cur;
        cur = next;
    }
}

// -------------------------------------------------------------------- dump

namespace {

const char* tag(SymbolKind k) {
    switch (k) {
        case SymbolKind::Variable: return "[var]";
        case SymbolKind::Parameter: return "[param]";
        case SymbolKind::Function: return "[function]";
    }
    return "[?]";
}

std::string pad(std::string s, std::size_t w) {
    if (s.size() < w) s += std::string(w - s.size(), ' ');
    return s;
}

std::string typeColumn(const Symbol& s) {
    if (!s.type) return "<error>";
    return s.kind == SymbolKind::Function ? s.type->signature() : s.type->str();
}

std::string whereColumn(const Symbol& s) {
    if (s.kind != SymbolKind::Function) return "defined at " + s.definitionLoc.lineCol();
    std::string out;
    for (const SourceLoc& p : s.prototypeLocs) out += (out.empty() ? "prototype at " : ", prototype at ") + p.lineCol();
    if (s.hasBody) out += (out.empty() ? "defined at " : ", defined at ") + s.bodyLoc.lineCol();
    return out;
}

std::string refList(const Symbol& s) {
    if (s.references.empty()) return "(none)";
    std::string out;
    for (std::size_t i = 0; i < s.references.size(); ++i) out += (i ? ", " : "") + s.references[i].lineCol();
    return out;
}

void dumpScope(const Scope& sc, int indent, std::ostream& os) {
    std::string ind(static_cast<std::size_t>(indent) * 2, ' ');
    os << ind << sc.title() << '\n';
    if (sc.symbols.empty() && sc.children.empty()) {
        os << ind << "  (no new declarations)\n";
        return;
    }
    std::size_t wTag = 0, wName = 0, wType = 0;
    for (const Symbol* s : sc.symbols) {
        wTag = std::max(wTag, std::string(tag(s->kind)).size());
        wName = std::max(wName, s->name.size() + 2);
        wType = std::max(wType, typeColumn(*s).size());
    }
    for (const Symbol* s : sc.symbols) {
        os << ind << "  " << pad(tag(s->kind), wTag) << "  " << pad("'" + s->name + "'", wName) << " : "
           << pad(typeColumn(*s), wType) << "  " << whereColumn(*s) << '\n';
        os << ind << "  " << std::string(wTag, ' ') << "  refs: " << refList(*s);
        if (s->kind != SymbolKind::Function) os << " | initialized: " << (s->isInitialized ? "yes" : "no");
        os << " | used: " << (s->isUsed ? "yes" : "no") << '\n';
    }
    if (sc.symbols.empty()) os << ind << "  (no new declarations)\n";
    for (const auto& child : sc.children) dumpScope(*child, indent + 1, os);
}

void scopeJson(const Scope& sc, int indent, std::ostream& os) {
    std::string ind(static_cast<std::size_t>(indent) * 2, ' ');
    os << "{\"kind\": " << jsonString(sc.kind == Scope::Kind::Global     ? "global"
                                      : sc.kind == Scope::Kind::Function ? "function"
                                                                         : "block")
       << ", \"name\": " << jsonString(sc.title()) << ", \"depth\": " << sc.depth << ",\n"
       << ind << "  \"symbols\": [";
    for (std::size_t i = 0; i < sc.symbols.size(); ++i) {
        const Symbol& s = *sc.symbols[i];
        os << (i ? ",\n" : "\n") << ind << "    {\"name\": " << jsonString(s.name)
           << ", \"kind\": " << jsonString(symbolKindName(s.kind))
           << ", \"type\": " << jsonString(s.type ? s.type->str() : "<error>")
           << ", \"scope\": " << jsonString(sc.title())
           << ", \"definition_loc\": " << jsonLoc(s.definitionLoc) << ", \"references\": [";
        for (std::size_t r = 0; r < s.references.size(); ++r) os << (r ? ", " : "") << jsonLoc(s.references[r]);
        os << "], \"reference_kinds\": [";
        for (std::size_t r = 0; r < s.referenceKinds.size(); ++r)
            os << (r ? ", " : "") << jsonString(refKindName(s.referenceKinds[r]));
        os << "], \"signature\": ";
        if (s.kind == SymbolKind::Function && s.type && s.type->kind == Type::Kind::Function) {
            os << "{\"parameters\": [";
            for (std::size_t p = 0; p < s.type->params.size(); ++p)
                os << (p ? ", " : "") << jsonString(s.type->params[p]->str());
            os << "], \"return\": " << jsonString(s.type->ret->str())
               << ", \"text\": " << jsonString(s.signature()) << ", \"has_body\": " << (s.hasBody ? "true" : "false")
               << "}";
        } else {
            os << "null";
        }
        os << ", \"is_initialized\": " << (s.isInitialized ? "true" : "false")
           << ", \"is_used\": " << (s.isUsed ? "true" : "false") << "}";
    }
    os << (sc.symbols.empty() ? "]" : "\n" + ind + "  ]") << ",\n" << ind << "  \"children\": [";
    for (std::size_t i = 0; i < sc.children.size(); ++i) {
        os << (i ? ",\n" : "\n") << ind << "    ";
        scopeJson(*sc.children[i], indent + 2, os);
    }
    os << (sc.children.empty() ? "]" : "\n" + ind + "  ]") << "}";
}

}  // namespace

void SymbolTable::dump(std::ostream& os) const { dumpScope(*global_, 0, os); }

std::string SymbolTable::toJson() const {
    std::ostringstream os;
    scopeJson(*global_, 1, os);
    return os.str();
}

}  // namespace bminor
