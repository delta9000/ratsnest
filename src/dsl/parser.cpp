#include "dsl/parser.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>
#include "dsl/lexer.h"

namespace ms::dsl {
namespace {

// Array values recurse; a bound keeps hostile input (`[[[[...`) from
// overflowing the stack (rule 6: a bad patch reports, never crashes).
constexpr int kMaxArrayDepth = 64;

class Parser {
 public:
  Parser(std::vector<Token> toks, Diags lex_errors)
      : toks_(std::move(toks)) { r_.errors = std::move(lex_errors); }

  ParseResult run() {
    std::unordered_set<std::string> names;
    while (!at(Tok::End)) {
      if (at(Tok::Newline)) { next(); continue; }
      if (at(Tok::Number)) { cable(); continue; }
      if (at(Tok::Ident)) {
        if (starts_decl()) {
          auto m = decl();
          if (m && !names.insert(m->name).second)
            err(m->line, m->col, "duplicate module name '" + m->name + "'");
          continue;
        }
        cable();
        continue;
      }
      err(cur().line, cur().col, "expected a module declaration or cable (a cable has one '->', and a line of its own)");
      sync();
    }
    std::stable_sort(r_.errors.begin(), r_.errors.end(),
                     [](const Diag& a, const Diag& b) { return a.line < b.line; });
    return std::move(r_);
  }

 private:
  const Token& cur() const { return toks_[i_]; }
  const Token& peek(size_t n) const {
    return toks_[std::min(i_ + n, toks_.size() - 1)];
  }
  bool at(Tok k) const { return cur().kind == k; }
  const Token& next() { const Token& t = cur(); if (!at(Tok::End)) ++i_; return t; }
  // One report a line: what follows a bad character or name is its echo.
  void err(int l, int c, std::string msg) {
    if (std::none_of(r_.errors.begin(), r_.errors.end(), [&](const Diag& d) { return d.line == l; }))
      r_.errors.push_back({l, c, std::move(msg), {}});
  }
  // `440 hz`: the unit is part of the number.
  void split_unit(int line) {
    constexpr std::string_view kUnits[] = {"hz", "khz", "ms", "s", "bpm"};
    if (std::ranges::count(kUnits, cur().text) == 0 || cur().line != line || peek(1).kind == Tok::Equals) return;
    err(line, cur().col, "a unit is written against its number, with no space: 440hz");
    next();
  }
  void sync() { while (!at(Tok::End) && !at(Tok::Newline)) next(); }
  bool expect(Tok k, const char* what) {
    if (at(k)) { next(); return true; }
    err(cur().line, cur().col, std::string("expected ") + what);
    sync();
    return false;
  }

  // Lookahead past a dotted `ident (. ident)*` chain to see whether it's
  // followed by '=', i.e. whether the current position starts a decl rather
  // than a cable.
  bool starts_decl() const {
    size_t j = i_ + 1;
    while (toks_[j].kind == Tok::Dot && toks_[j + 1].kind == Tok::Ident) j += 2;
    return toks_[j].kind == Tok::Equals;
  }

  ModuleDecl* decl() {
    ModuleDecl m;
    const Token& name = next();
    m.name = name.text; m.line = name.line; m.col = name.col;
    if (!dotted(m.name)) return nullptr;
    const Token& eq = next();  // '='
    if (!at(Tok::Ident)) {
      err(eq.line, eq.col, "expected module type after '='");
      sync();
      return nullptr;
    }
    m.type = next().text;
    if (at(Tok::Ident) && peek(1).kind == Tok::Colon) {
      err(cur().line, cur().col, "expected '{' before the settings of '" + m.name + "'");
      sync();
      return nullptr;
    }
    if (at(Tok::LBrace)) {
      const Token& open = next();
      const std::string where = std::to_string(open.line) + ":" + std::to_string(open.col);
      while (!at(Tok::RBrace) && !at(Tok::End)) {
        ParamDecl p;
        const Token& pn = cur();
        if (!at(Tok::Ident)) {
          err(pn.line, pn.col, "expected parameter name (no quotes; a decimal is written 0.5, not 0,5)");
          sync();
          return nullptr;
        }
        p.name = next().text; p.line = pn.line; p.col = pn.col;
        if (!expect(Tok::Colon, "':' after parameter name")) return nullptr;
        if (!value(p.value)) return nullptr;
        if (std::any_of(m.params.begin(), m.params.end(),
                        [&](const ParamDecl& q) { return q.name == p.name; }))
          err(p.line, p.col, "duplicate parameter '" + p.name + "'");
        m.params.push_back(std::move(p));
        if (at(Tok::Comma)) next();
        else break;
      }
      const std::string want = "',' between parameters, or '}' to close the block opened at " + where;
      if (!expect(Tok::RBrace, want.c_str())) return nullptr;
    }
    r_.ast.modules.push_back(std::move(m));
    return &r_.ast.modules.back();
  }

  bool value(Value& v, int depth = 0) {
    if (at(Tok::Number)) {
      v.kind = Value::Kind::Num;
      v.unit = cur().unit;
      v.num = cur().num;
      split_unit(next().line);
      return true;
    }
    if (at(Tok::Ident)) {
      v.kind = Value::Kind::Ident;
      v.str = next().text;
      while (at(Tok::Dot) && peek(1).kind == Tok::Ident) {
        next();
        v.str += '.';
        v.str += next().text;
      }
      return true;
    }
    if (at(Tok::Str))    { v.kind = Value::Kind::Str; v.str = next().text; return true; }
    if (at(Tok::LBracket)) {
      if (depth >= kMaxArrayDepth) {
        err(cur().line, cur().col, "arrays nested deeper than " + std::to_string(kMaxArrayDepth));
        sync();
        return false;
      }
      next();
      v.kind = Value::Kind::Array;
      while (!at(Tok::RBracket) && !at(Tok::End)) {
        Value item;
        if (!value(item, depth + 1)) return false;
        v.items.push_back(std::move(item));
        if (at(Tok::Comma)) next(); else break;
      }
      return expect(Tok::RBracket, "']' to close array");
    }
    err(cur().line, cur().col, "expected a value (number, name, string, or array)");
    sync();
    return false;
  }

  void cable() {
    CableDecl cbl;
    // Each side's port endings: those listed in `[l, r]`, else one empty.
    std::vector<std::string> from{""}, to{""};
    const Token& first = cur();
    cbl.line = first.line; cbl.col = first.col;
    if (at(Tok::Number)) {
      cbl.src.is_literal = true;
      cbl.src.unit = cur().unit;
      cbl.src.literal = next().num;
      cbl.src.line = first.line; cbl.src.col = first.col;
      split_unit(first.line);
    } else if (!endpoint(cbl.src, from)) { return; }
    const Token& arrow = cur();
    if (!expect(Tok::Arrow, "'->' for a cable (or '=' to declare a module)")) return;
    if (!at(Tok::Ident)) {
      err(arrow.line, arrow.col, "expected destination module after '->'");
      sync();
      return;
    }
    if (!endpoint(cbl.dst, to)) return;
    if (at(Tok::Colon)) {
      next();
      if (at(Tok::Number)) {
        cbl.depth_unit = cur().unit;
        cbl.depth = cur().num;
        split_unit(next().line);
      } else if (at(Tok::Ident)) {
        cbl.depth_ident = next().text;
      } else {
        err(cur().line, cur().col, "expected a number or name for cable depth after ':'");
        sync();
        return;
      }
    }
    // `a.out_[l, r] -> b.[l, r]` is a cable per pair; a side with no list
    // takes part in every one. `a.in[4, 5]` is in4 and in5.
    if (from.size() > 1 && to.size() > 1 && from.size() != to.size())
      return err(cbl.line, cbl.col, "a cable's two port lists differ in length");
    for (size_t i = 0; i < std::max(from.size(), to.size()); ++i) {
      CableDecl c = cbl;
      c.src.module += from[std::min(i, from.size() - 1)];
      c.dst.module += to[std::min(i, to.size() - 1)];
      r_.ast.cables.push_back(std::move(c));
    }
  }

  bool endpoint(Endpoint& e, std::vector<std::string>& ports) {
    const Token& m = next();
    e.module = m.text; e.line = m.line; e.col = m.col;
    if (!dotted(e.module, true)) return false;  // e.port stays empty; graph resolves module vs port
    if (!at(Tok::LBracket)) return true;
    ports.clear();
    do {
      next();
      const double n = cur().num;
      const bool index = at(Tok::Number) && cur().unit == Unit::None && n == std::clamp(std::floor(n), 0.0, 999.0);
      if (!index && !at(Tok::Ident)) return expect(Tok::Ident, "a port name or number in '[l, r]'");
      ports.push_back(index ? std::to_string(static_cast<int>(n)) : cur().text);
      next();
    } while (at(Tok::Comma));
    if (!expect(Tok::RBracket, "']' to close the port list")) return false;
    std::string tail;  // `wall.[l, r].in`
    if (!dotted(tail)) return false;
    for (auto& p : ports) p += tail;
    return true;
  }

  // Appends any `.ident` segments to `name`; false (reported) on a bare '.'.
  // With `list`, a port list may follow the last one.
  bool dotted(std::string& name, bool list = false) {
    while (at(Tok::Dot)) {
      next();
      if (list && at(Tok::LBracket)) return name += '.', true;
      if (!at(Tok::Ident)) {
        err(cur().line, cur().col, "expected name after '.'");
        sync();
        return false;
      }
      name += '.';
      name += next().text;
    }
    return true;
  }

  std::vector<Token> toks_;
  size_t i_ = 0;
  ParseResult r_;
};

}  // namespace

ParseResult parse(std::string_view src) {
  auto lx = lex(src);
  return Parser(std::move(lx.tokens), std::move(lx.errors)).run();
}
}  // namespace ms::dsl
