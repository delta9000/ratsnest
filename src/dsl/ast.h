#pragma once
#include <string>
#include <vector>
#include "dsl/unit.h"

namespace ms::dsl {

struct Value {
  enum class Kind { Num, Ident, Str, Array };
  Kind kind = Kind::Num;
  double num = 0.0;
  std::string str;
  std::vector<Value> items;
  Unit unit = Unit::None;  // a Num's suffix
  std::string dir{};  // of the file a param's value was typed in: paths start there
};

struct ParamDecl { std::string name; Value value; int line = 0, col = 0; };

struct ModuleDecl {
  std::string name, type;
  std::vector<ParamDecl> params;
  int line = 0, col = 0;
  std::string file;
};

struct Endpoint {
  bool is_literal = false;
  double literal = 0.0;
  Unit unit = Unit::None;  // the literal's suffix
  std::string module, port;  // port empty = default port
  std::string file;  // where line:col is, when not the cable's own file
  int line = 0, col = 0;
};

struct CableDecl {
  Endpoint src, dst;
  double depth = 1.0;
  Unit depth_unit = Unit::None;  // its suffix, checked against the input
  std::string depth_ident;
  std::string file;
  int line = 0, col = 0;
  const std::string& src_file() const { return src.file.empty() ? file : src.file; }
};

struct PatchAst {
  std::vector<ModuleDecl> modules;
  std::vector<CableDecl> cables;
};
}  // namespace ms::dsl
