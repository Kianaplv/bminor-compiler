// ll1check - computes NULLABLE / FIRST / FOLLOW for a BNF grammar and reports LL(1)
// conflicts.   Usage: ll1check grammar/bminor.bnf [--sets]
//
// Grammar file syntax: see the header comment of grammar/bminor.bnf.
#include <cctype>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using Symbol = std::string;                 // terminals: 'x' or UPPER; non-terminals: lower
using Production = std::vector<Symbol>;     // empty vector = epsilon
using SymSet = std::set<Symbol>;

static bool isTerminal(const Symbol& s) {
    return s[0] == '\'' || std::isupper(static_cast<unsigned char>(s[0]));
}

static std::map<Symbol, std::vector<Production>> rules;
static std::vector<Symbol> order;
static std::map<Symbol, bool> nullable;
static std::map<Symbol, SymSet> first, follow;

// FIRST of a symbol sequence; sets `allNullable` if the whole sequence can vanish.
static SymSet firstOfSeq(const Production& seq, std::size_t from, bool& allNullable) {
    SymSet out;
    allNullable = true;
    for (std::size_t i = from; i < seq.size(); ++i) {
        const Symbol& s = seq[i];
        if (isTerminal(s)) { out.insert(s); allNullable = false; return out; }
        out.insert(first[s].begin(), first[s].end());
        if (!nullable[s]) { allNullable = false; return out; }
    }
    return out;
}

static std::string join(const SymSet& s) {
    std::string r;
    for (const auto& x : s) r += (r.empty() ? "" : "  ") + x;
    return r;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: ll1check <grammar.bnf> [--sets]\n"; return 2; }
    bool showSets = argc > 2 && std::string(argv[2]) == "--sets";
    std::ifstream in(argv[1]);
    if (!in) { std::cerr << "cannot open " << argv[1] << "\n"; return 2; }

    // 1. Collect rule bodies (continuation lines extend the previous rule).
    std::vector<std::pair<Symbol, std::string>> raw;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::size_t p = line.find("::=");
        if (p != std::string::npos && !std::isspace(static_cast<unsigned char>(line[0]))) {
            std::istringstream ls(line.substr(0, p));
            Symbol lhs;
            ls >> lhs;
            raw.push_back({lhs, line.substr(p + 3)});
        } else if (!raw.empty() && line.find_first_not_of(" \t") != std::string::npos) {
            raw.back().second += " " + line;
        }
    }
    // 2. Split into alternatives.
    for (auto& [lhs, body] : raw) {
        if (!rules.count(lhs)) order.push_back(lhs);
        std::istringstream bs(body);
        Production cur;
        std::vector<Production>& alts = rules[lhs];
        for (std::string w; bs >> w;) {
            if (w == "|") { alts.push_back(cur); cur.clear(); }
            else if (w != "eps") cur.push_back(w);
        }
        alts.push_back(cur);
    }
    // Sanity: every non-terminal used must be defined.
    for (auto& [lhs, alts] : rules)
        for (auto& alt : alts)
            for (auto& s : alt)
                if (!isTerminal(s) && !rules.count(s)) {
                    std::cerr << "undefined non-terminal '" << s << "' used in " << lhs << "\n";
                    return 2;
                }

    // 3. NULLABLE and FIRST by fixed point.
    for (auto& nt : order) { nullable[nt] = false; first[nt]; follow[nt]; }
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& nt : order) {
            for (auto& alt : rules[nt]) {
                bool allNull;
                SymSet f = firstOfSeq(alt, 0, allNull);
                for (auto& t : f) changed |= first[nt].insert(t).second;
                if (allNull && !nullable[nt]) { nullable[nt] = true; changed = true; }
            }
        }
    }
    // 4. FOLLOW by fixed point; '$' marks the end of input after the start symbol.
    follow[order[0]].insert("$");
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& nt : order) {
            for (auto& alt : rules[nt]) {
                for (std::size_t i = 0; i < alt.size(); ++i) {
                    if (isTerminal(alt[i])) continue;
                    bool restNull;
                    SymSet f = firstOfSeq(alt, i + 1, restNull);
                    for (auto& t : f) changed |= follow[alt[i]].insert(t).second;
                    if (restNull)
                        for (auto& t : follow[nt]) changed |= follow[alt[i]].insert(t).second;
                }
            }
        }
    }

    if (showSets) {
        std::cout << "== NULLABLE / FIRST / FOLLOW ==\n";
        for (auto& nt : order) {
            std::cout << nt << (nullable[nt] ? "   [nullable]" : "") << "\n  FIRST : "
                      << join(first[nt]) << "\n  FOLLOW: " << join(follow[nt]) << "\n";
        }
        std::cout << "\n";
    }

    // 5. LL(1) test: the PREDICT sets of the alternatives of one non-terminal must be disjoint.
    int conflicts = 0;
    std::cout << "== LL(1) conflicts ==\n";
    for (auto& nt : order) {
        auto& alts = rules[nt];
        std::vector<SymSet> predict;
        for (auto& alt : alts) {
            bool allNull;
            SymSet f = firstOfSeq(alt, 0, allNull);
            if (allNull) f.insert(follow[nt].begin(), follow[nt].end());
            predict.push_back(f);
        }
        for (std::size_t a = 0; a < alts.size(); ++a) {
            for (std::size_t b = a + 1; b < alts.size(); ++b) {
                SymSet common;
                for (auto& t : predict[a]) if (predict[b].count(t)) common.insert(t);
                if (common.empty()) continue;
                ++conflicts;
                auto show = [&](const Production& p) {
                    std::string r;
                    for (auto& s : p) r += (r.empty() ? "" : " ") + s;
                    return r.empty() ? std::string("eps") : r;
                };
                std::cout << "conflict in '" << nt << "' on {" << join(common) << "}\n"
                          << "    alt " << a + 1 << ": " << show(alts[a]) << "\n"
                          << "    alt " << b + 1 << ": " << show(alts[b]) << "\n";
            }
        }
    }
    std::cout << (conflicts == 0 ? "The grammar is LL(1).\n"
                                 : "Number of LL(1) conflicts: " + std::to_string(conflicts) + "\n");
    std::cout << order.size() << " non-terminals checked.\n";
    return 0;
}
