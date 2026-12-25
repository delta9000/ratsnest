#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "dsl/parser.h"
#include "graph/graph.h"
#include "dsp/util.h"
#include "graph/subs.h"

using namespace ms;

namespace {

graph::FileReader mem(std::map<std::string, std::string> files) {
  return [files = std::move(files)](const std::string& p, std::string& out) {
    auto it = files.find(p);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  };
}

struct Expanded {
  dsl::PatchAst ast;
  Diags errors;
  std::vector<std::string> files;
};

Expanded expand(const char* src, std::map<std::string, std::string> files = {},
                const std::string& dir = "patches") {
  auto p = dsl::parse(src);
  REQUIRE(p.ok());
  Expanded e;
  e.ast = std::move(p.ast);
  auto r = graph::expand_subs(e.ast, dir, mem(std::move(files)), e.errors);
  e.files = std::move(r.files);
  return e;
}

const dsl::ModuleDecl* find_mod(const dsl::PatchAst& a, const std::string& name) {
  for (const auto& m : a.modules)
    if (m.name == name) return &m;
  return nullptr;
}

const dsl::ParamDecl* find_cfg(const dsl::ModuleDecl& m, const std::string& name) {
  for (const auto& p : m.params)
    if (p.name == name) return &p;
  return nullptr;
}

bool has_cable(const dsl::PatchAst& a, const std::string& s, const std::string& d) {
  for (const auto& c : a.cables)
    if (!c.src.is_literal && c.src.module == s && c.dst.module == d) return true;
  return false;
}

const dsl::CableDecl* find_cable_to(const dsl::PatchAst& a, const std::string& d) {
  for (const auto& c : a.cables)
    if (c.dst.module == d) return &c;
  return nullptr;
}

}  // namespace

static const char* kToneSub = R"(
tune = param { default: 220 }
lvl  = param { default: 0.5 }
osc  = vco { wave: sine, freq: tune }
amp  = vca { gain: 0 }
osc -> amp.in : lvl
tune -> amp.cv
)";

TEST_CASE("sub: stamps namespaced modules, substitutes params everywhere") {
  auto e = expand("t = sub { file: \"lib/tone.sub\", tune: 440 }\n",
                  {{"patches/lib/tone.sub", kToneSub}});
  REQUIRE(e.errors.empty());
  const auto* osc = find_mod(e.ast, "t.osc");
  REQUIRE(osc);
  CHECK(osc->type == "vco");
  const auto* freq = find_cfg(*osc, "freq");
  REQUIRE(freq);
  CHECK(freq->value.kind == dsl::Value::Kind::Num);
  CHECK(freq->value.num == doctest::Approx(440.0));
  const auto* into_amp = find_cable_to(e.ast, "t.amp.in");
  REQUIRE(into_amp);
  CHECK(into_amp->depth == doctest::Approx(0.5));
  CHECK(into_amp->depth_ident.empty());
  const auto* cv = find_cable_to(e.ast, "t.amp.cv");
  REQUIRE(cv);
  CHECK(cv->src.is_literal);
  CHECK(cv->src.literal == doctest::Approx(440.0));
  CHECK_FALSE(find_mod(e.ast, "t"));
  CHECK_FALSE(find_mod(e.ast, "t.tune"));
  CHECK(e.files == std::vector<std::string>{"patches/lib/tone.sub"});
}

TEST_CASE("sub: two instances of one file, different params, one parse") {
  int reads = 0;
  auto p = dsl::parse(
      "a = sub { file: \"lib/tone.sub\", tune: 100 }\n"
      "b = sub { file: \"lib/tone.sub\", tune: 200 }\n");
  REQUIRE(p.ok());
  Diags d;
  auto counting = [&](const std::string& path, std::string& out) {
    ++reads;
    if (path != "patches/lib/tone.sub") return false;
    out = kToneSub;
    return true;
  };
  auto r = graph::expand_subs(p.ast, "patches", counting, d);
  REQUIRE(d.empty());
  CHECK(reads == 1);
  CHECK(find_cfg(*find_mod(p.ast, "a.osc"), "freq")->value.num == doctest::Approx(100.0));
  CHECK(find_cfg(*find_mod(p.ast, "b.osc"), "freq")->value.num == doctest::Approx(200.0));
  CHECK(r.files.size() == 1);
}

TEST_CASE("sub errors leave the AST unmodified and carry the file") {
  SUBCASE("missing file") {
    auto e = expand("t = sub { file: \"lib/nope.sub\" }\n");
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("nope.sub") != std::string::npos);
    CHECK(find_mod(e.ast, "t"));
  }
  SUBCASE("unknown override key") {
    auto e = expand("t = sub { file: \"lib/tone.sub\", wat: 1 }\n",
                    {{"patches/lib/tone.sub", kToneSub}});
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("wat") != std::string::npos);
  }
  SUBCASE("both file: and def:") {
    auto e = expand("t = sub { file: \"x\", def: y }\n");
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("parse error inside the sub file is attributed to it") {
    auto e = expand("t = sub { file: \"lib/bad.sub\" }\n",
                    {{"patches/lib/bad.sub", "osc = = vco\n"}});
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].file == "patches/lib/bad.sub");
  }
  SUBCASE("param without default") {
    auto e = expand("t = sub { file: \"lib/p.sub\" }\n",
                    {{"patches/lib/p.sub", "x = param {}\no = vco\n"}});
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("default") != std::string::npos);
  }
}

TEST_CASE("patch without subs is untouched, zero file reads") {
  int reads = 0;
  auto p = dsl::parse("osc = vco\nosc -> out.in\n");
  REQUIRE(p.ok());
  Diags d;
  auto r = graph::expand_subs(
      p.ast, "patches",
      [&](const std::string&, std::string&) { ++reads; return false; }, d);
  CHECK(d.empty());
  CHECK(reads == 0);
  CHECK(r.files.empty());
  CHECK(p.ast.modules.size() == 1);
}

static const char* kVoiceSub = R"(
gain = param { default: 0.5 }
trig = input {}
lvl  = input { default: 0.25 }
main = output {}
aux  = output {}
env  = func { rise: 0.001s, fall: 0.1s }
trig -> env.trig : 2.0
osc  = vco { wave: sine, freq: 110 }
amp  = vca { gain: 0 }
osc -> amp.in
env -> amp.cv
lvl -> amp.cv : 0.5
amp -> main.in : 0.9
osc -> aux.in
)";

TEST_CASE("ports: outside feeds fan out, reads fan in, depths multiply") {
  auto e = expand(
      "clk = clock\n"
      "v = sub { file: \"lib/v.sub\" }\n"
      "clk -> v.trig : 3.0\n"
      "v.main -> out.in : 2.0\n"
      "v.aux -> out.in\n",
      {{"patches/lib/v.sub", kVoiceSub}});
  REQUIRE(e.errors.empty());
  CHECK_FALSE(find_mod(e.ast, "v.trig"));
  CHECK_FALSE(find_mod(e.ast, "v.main"));
  const auto* feed = find_cable_to(e.ast, "v.env.trig");
  REQUIRE(feed);
  CHECK(feed->src.module == "clk");
  CHECK(feed->depth == doctest::Approx(6.0));
  bool found = false;
  for (const auto& c : e.ast.cables)
    if (!c.src.is_literal && c.src.module == "v.amp" && c.dst.module == "out.in") {
      CHECK(c.depth == doctest::Approx(1.8));
      found = true;
    }
  CHECK(found);
  CHECK(has_cable(e.ast, "v.osc", "out.in"));
}

TEST_CASE("ports: unpatched input contributes its default as a literal") {
  auto e = expand("v = sub { file: \"lib/v.sub\" }\nv.main -> out.in\n",
                  {{"patches/lib/v.sub", kVoiceSub}});
  REQUIRE(e.errors.empty());
  bool found = false;
  for (const auto& c : e.ast.cables)
    if (c.src.is_literal && c.dst.module == "v.amp.cv") {
      CHECK(c.src.literal == doctest::Approx(0.25));
      CHECK(c.depth == doctest::Approx(0.5));
      found = true;
    }
  CHECK(found);
  CHECK_FALSE(find_cable_to(e.ast, "v.env.trig"));
}

TEST_CASE("ports: bare instance reads the first declared output") {
  auto e = expand("v = sub { file: \"lib/v.sub\" }\nv -> out.in\n",
                  {{"patches/lib/v.sub", kVoiceSub}});
  REQUIRE(e.errors.empty());
  CHECK(has_cable(e.ast, "v.amp", "out.in"));
}

TEST_CASE("ports: misuse is diagnosed") {
  std::map<std::string, std::string> files{{"patches/lib/v.sub", kVoiceSub}};
  SUBCASE("output as destination") {
    auto e = expand("v = sub { file: \"lib/v.sub\" }\nclk = clock\nclk -> v.main\n", files);
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("main") != std::string::npos);
  }
  SUBCASE("input as source") {
    auto e = expand("v = sub { file: \"lib/v.sub\" }\nv.trig -> out.in\n", files);
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("port has no members") {
    auto e = expand("v = sub { file: \"lib/v.sub\" }\nclk = clock\nclk -> v.trig.x\n", files);
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("input wired straight to output inside the body") {
    auto e = expand("v = sub { file: \"lib/w.sub\" }\n",
                    {{"patches/lib/w.sub",
                      "i = input {}\no = output {}\ni -> o.in\n"}});
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("reading an output nothing drives is an error, not a silent drop") {
    auto e = expand("v = sub { file: \"lib/u.sub\" }\nv.main -> out.in\n",
                    {{"patches/lib/u.sub", "main = output {}\nosc = vco\n"}});
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("main") != std::string::npos);
    CHECK(e.errors[0].msg.find("never driven") != std::string::npos);
    // Attribute to the parent cable (the read), not the sub body.
    CHECK(e.errors[0].line == 2);
    CHECK(e.errors[0].file.empty());
  }
}

TEST_CASE("escape hatch: cables into stamped internals pass through") {
  auto e = expand(
      "v = sub { file: \"lib/v.sub\" }\n"
      "0.1 -> v.osc.v_oct\n"
      "v.main -> out.in\n",
      {{"patches/lib/v.sub", kVoiceSub}});
  REQUIRE(e.errors.empty());
  const auto* c = find_cable_to(e.ast, "v.osc.v_oct");
  REQUIRE(c);
  CHECK(c->src.is_literal);
}

TEST_CASE("subdef: inline template instantiates twice with different params") {
  auto e = expand(
      "td = subdef {}\n"
      "td.tune = param { default: 110 }\n"
      "td.trig = input {}\n"
      "td.main = output {}\n"
      "td.osc = vco { wave: sine, freq: td.tune }\n"
      "td.env = func { rise: 0.001s, fall: 0.2s }\n"
      "td.trig -> td.env.trig\n"
      "td.osc -> td.main.in\n"
      "t1 = sub { def: td, tune: 220 }\n"
      "t2 = sub { def: td }\n"
      "t1.main -> out.in\n"
      "t2.main -> out.in\n");
  REQUIRE(e.errors.empty());
  CHECK_FALSE(find_mod(e.ast, "td"));
  CHECK_FALSE(find_mod(e.ast, "td.osc"));
  CHECK(find_cfg(*find_mod(e.ast, "t1.osc"), "freq")->value.num == doctest::Approx(220.0));
  CHECK(find_cfg(*find_mod(e.ast, "t2.osc"), "freq")->value.num == doctest::Approx(110.0));
  CHECK(has_cable(e.ast, "t1.osc", "out.in"));
  CHECK(has_cable(e.ast, "t2.osc", "out.in"));
}

TEST_CASE("subdef: errors") {
  SUBCASE("unknown def name") {
    auto e = expand("t = sub { def: nope }\n");
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("nope") != std::string::npos);
  }
  SUBCASE("dotted subdef name") {
    auto e = expand("a.b = subdef {}\na.b.x = vco\n");
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("cable crossing the template boundary") {
    auto e = expand(
        "td = subdef {}\n"
        "td.osc = vco\n"
        "lfo1 = lfo\n"
        "lfo1 -> td.osc.fm\n"
        "t = sub { def: td }\n");
    REQUIRE_FALSE(e.errors.empty());
  }
  SUBCASE("subdef with no members") {
    auto e = expand("td = subdef {}\nt = sub { def: td }\n");
    REQUIRE_FALSE(e.errors.empty());
  }
}

TEST_CASE("nesting: sub files include subs, paths resolve per file") {
  auto e = expand(
      "k = sub { file: \"lib/kit.sub\", tune: 330 }\nk.main -> out.in\n",
      {{"patches/lib/kit.sub",
        "tune = param { default: 110 }\n"
        "main = output {}\n"
        "inner = sub { file: \"tone.sub\", tune: tune }\n"
        "inner.main -> main.in\n"},
       {"patches/lib/tone.sub",
        "tune = param { default: 55 }\n"
        "main = output {}\n"
        "osc = vco { wave: sine, freq: tune }\n"
        "osc -> main.in\n"}});
  REQUIRE(e.errors.empty());
  const auto* osc = find_mod(e.ast, "k.inner.osc");
  REQUIRE(osc);
  CHECK(find_cfg(*osc, "freq")->value.num == doctest::Approx(330.0));
  CHECK(has_cable(e.ast, "k.inner.osc", "out.in"));
  REQUIRE(e.files.size() == 2);
  CHECK(e.files[0] == "patches/lib/kit.sub");
  CHECK(e.files[1] == "patches/lib/tone.sub");
}

TEST_CASE("nesting: include cycle is a clean error with the chain") {
  auto e = expand("a = sub { file: \"lib/a.sub\" }\n",
                  {{"patches/lib/a.sub", "x = sub { file: \"b.sub\" }\n"},
                   {"patches/lib/b.sub", "y = sub { file: \"a.sub\" }\n"}});
  REQUIRE_FALSE(e.errors.empty());
  CHECK(e.errors[0].msg.find("cycle") != std::string::npos);
  CHECK(e.errors[0].msg.find("via") != std::string::npos);
}

TEST_CASE("nesting: self-include reports a cycle, depth cap holds") {
  auto e = expand("a = sub { file: \"lib/loop.sub\" }\n",
                  {{"patches/lib/loop.sub", "x = sub { file: \"loop.sub\" }\n"}});
  REQUIRE_FALSE(e.errors.empty());
  CHECK(e.errors[0].msg.find("cycle") != std::string::npos);
}

static const char* kDemoSub = R"(
tune = param { default: 110 }
trig = input {}
main = output {}
env = func { rise: 0.001s, fall: 0.1s }
trig -> env.trig
osc = vco { wave: sine, freq: tune }
osc -> main.in
demo.clk = clock { bpm: 120 }
demo.clk -> trig
main -> demo.out.in : 0.8
)";

TEST_CASE("demo: dropped on instantiation") {
  auto e = expand("v = sub { file: \"lib/d.sub\" }\nv.main -> out.in\n",
                  {{"patches/lib/d.sub", kDemoSub}});
  REQUIRE(e.errors.empty());
  CHECK_FALSE(find_mod(e.ast, "v.demo.clk"));
  for (const auto& c : e.ast.cables) {
    CHECK(c.dst.module.find("demo") == std::string::npos);
    if (!c.src.is_literal) CHECK(c.src.module.find("demo") == std::string::npos);
  }
}

TEST_CASE("demo: top-level compile is an implicit instantiation with defaults") {
  auto e = expand(kDemoSub);
  REQUIRE(e.errors.empty());
  CHECK(find_cfg(*find_mod(e.ast, "osc"), "freq")->value.num == doctest::Approx(110.0));
  CHECK_FALSE(find_mod(e.ast, "trig"));
  CHECK_FALSE(find_mod(e.ast, "main"));
  CHECK(find_mod(e.ast, "demo.clk"));
  CHECK(has_cable(e.ast, "demo.clk", "env.trig"));
  bool to_out = false;
  for (const auto& c : e.ast.cables)
    if (!c.src.is_literal && c.src.module == "osc" && c.dst.module == "out.in") {
      CHECK(c.depth == doctest::Approx(0.8));
      to_out = true;
    }
  CHECK(to_out);
}

TEST_CASE("demo: out misuse in a subpatch file") {
  SUBCASE("non-demo out reference") {
    auto e = expand("i = input {}\nosc = vco\nosc -> out.in\n");
    REQUIRE_FALSE(e.errors.empty());
    CHECK(e.errors[0].msg.find("out") != std::string::npos);
  }
  SUBCASE("interface pseudo-module under demo prefix") {
    auto e = expand("main = output {}\ndemo.x = input {}\nosc = vco\nosc -> main.in\n");
    REQUIRE_FALSE(e.errors.empty());
  }
}

TEST_CASE("compile errors inside a sub file are attributed to it") {
  auto e = expand("v = sub { file: \"lib/bad2.sub\" }\n",
                  {{"patches/lib/bad2.sub",
                    "main = output {}\n"
                    "osc = vco { wat: 1 }\n"
                    "osc -> main.in\n"}});
  REQUIRE(e.errors.empty());
  auto c = graph::compile(e.ast, 48000.0);
  REQUIRE_FALSE(c.ok());
  CHECK(c.errors[0].file == "patches/lib/bad2.sub");
  CHECK(c.errors[0].line == 2);
}

TEST_CASE("composition: sub instance inside a voice group") {
  auto e = expand(
      "poly = alloc { n: 2 }\n"
      "harp = voice { notes: poly }\n"
      "harp.t = sub { file: \"lib/tone.sub\" }\n"
      "poly.gate -> harp.t.trig\n"
      "harp.t.main -> out.in\n",
      {{"patches/lib/tone.sub",
        "trig = input {}\nmain = output {}\n"
        "env = func { rise: 0.001s, fall: 0.1s }\ntrig -> env.trig\n"
        "osc = vco { wave: sine, freq: 220 }\nosc -> main.in\n"}});
  REQUIRE(e.errors.empty());
  REQUIRE(find_mod(e.ast, "harp.t.osc"));
  auto c = graph::compile(e.ast, 48000.0);
  REQUIRE(c.ok());
  bool i0 = false, i1 = false;
  for (const auto& n : c.graph->nodes) {
    if (n.name == "harp.t.osc#0") i0 = true;
    if (n.name == "harp.t.osc#1") i1 = true;
  }
  CHECK(i0);
  CHECK(i1);
}

TEST_CASE("composition: voice group inside a sub file") {
  auto e = expand(
      "s = sub { file: \"lib/poly.sub\" }\ns.main -> out.in\n",
      {{"patches/lib/poly.sub",
        "main = output {}\n"
        "poly = alloc { n: 2 }\n"
        "v = voice { notes: poly }\n"
        "v.osc = vco { wave: sine, freq: 220 }\n"
        "poly.voct -> v.osc.v_oct\n"
        "v.osc -> main.in\n"}});
  REQUIRE(e.errors.empty());
  auto c = graph::compile(e.ast, 48000.0);
  REQUIRE(c.ok());
  bool found = false;
  for (const auto& n : c.graph->nodes)
    if (n.name == "s.v.osc#0") found = true;
  CHECK(found);
}

TEST_CASE("composition: a chord bank stamps a sub per chord tone") {
  // `chord` inherits n = 4 by default; the sub's input fans out per voice.
  auto e = expand(
      "ch = chord {}\n"
      "pad = voice { notes: ch }\n"
      "pad.v = sub { file: \"lib/tone.sub\" }\n"
      "ch.voct -> pad.v.voct\n"
      "pad.v -> out.in\n",
      {{"patches/lib/tone.sub",
        "voct = input {}\nmain = output {}\n"
        "osc = vco { wave: sine }\nvoct -> osc.v_oct\nosc -> main.in\n"}});
  REQUIRE(e.errors.empty());
  auto c = graph::compile(e.ast, 48000.0);
  REQUIRE(c.ok());
  int stamped = 0;
  for (const auto& n : c.graph->nodes)
    if (n.name.rfind("pad.v.osc#", 0) == 0) ++stamped;
  CHECK(stamped == 4);
}

TEST_CASE("a failed expansion still names its files, so a fix to one reloads") {
  const char* patch = "v = sub { file: \"a.sub\" }\nv.x -> out.in\n";
  auto bad = expand(patch, {{"patches/a.sub", "x = output {}\n1 -> \n"}});
  CHECK(!bad.errors.empty());
  CHECK(bad.files == std::vector<std::string>{"patches/a.sub"});
  auto missing = expand(patch);
  CHECK(!missing.errors.empty());
  CHECK(missing.files == std::vector<std::string>{"patches/a.sub"});

  auto p = dsl::parse("t = tracker { file: \"song.trk\" }\nt.voct1 -> out.in\n");
  Diags errors;
  std::vector<std::string> files;
  graph::embed_tracker_files(p.ast, "patches", mem({}), files, errors, errors);
  CHECK(!errors.empty());
  CHECK(files == std::vector<std::string>{"patches/song.trk"});
}

TEST_CASE("an enum value spelled like a module in the sub stays an enum value") {
  auto e = expand("v = sub { file: \"a.sub\" }\nv.x -> out.in\n",
                  {{"patches/a.sub", "saw = vco { wave: saw }\nx = output {}\nsaw -> x.in\n"}});
  REQUIRE(e.errors.empty());
  const auto* m = find_mod(e.ast, "v.saw");
  REQUIRE(m != nullptr);
  CHECK(find_cfg(*m, "wave")->value.str == "saw");
  CHECK(graph::compile(e.ast, 48000.0).ok());
}

TEST_CASE("a voice error inside a sub names the sub's file") {
  for (const char* body : {
           "k = voice { notes: nosuch }\nk.o = vco {}\nx = output {}\nk.o -> x.in\n",
           "m = midi { voices: 2 }\nk = voice { notes: m }\nx = output {}\n1 -> x.in\n"}) {
    CAPTURE(body);
    auto e = expand("v = sub { file: \"a.sub\" }\nv.x -> out.in\n", {{"patches/a.sub", body}});
    REQUIRE(e.errors.empty());
    const auto c = graph::compile(e.ast, 48000.0);
    REQUIRE(!c.ok());
    CHECK(c.errors[0].file == "patches/a.sub");
  }
}

TEST_CASE("sub: file: and def: may be params of the enclosing sub") {
  const std::map<std::string, std::string> files = {
      {"patches/lib/chan.sub",
       "voice = param { default: \"own.sub\" }\nmain = output {}\nv = sub { file: voice }\nv -> main\n"},
      {"patches/lib/own.sub", "main = output {}\no = vco { wave: sine }\no -> main\n"},
      {"patches/mine/saw.sub", "main = output {}\no = vco { wave: saw }\no -> main\n"}};
  auto e = expand("a = sub { file: \"lib/chan.sub\" }\n"
                  "b = sub { file: \"lib/chan.sub\", voice: \"mine/saw.sub\" }\n", files);
  REQUIRE(e.errors.empty());
  CHECK(find_cfg(*find_mod(e.ast, "a.v.o"), "wave")->value.str == "sine");
  CHECK(find_cfg(*find_mod(e.ast, "b.v.o"), "wave")->value.str == "saw");
  CHECK(e.files == std::vector<std::string>{"patches/lib/chan.sub", "patches/lib/own.sub", "patches/mine/saw.sub"});

  auto d = expand("a = sub { file: \"k.sub\", kind: t2 }\n",
                  {{"patches/k.sub", "kind = param { default: t1 }\nt1 = subdef {}\nt1.o = vco { wave: sine }\n"
                                     "t2 = subdef {}\nt2.o = vco { wave: saw }\nv = sub { def: kind }\n"}});
  REQUIRE(d.errors.empty());
  CHECK(find_cfg(*find_mod(d.ast, "a.v.o"), "wave")->value.str == "saw");
}

TEST_CASE("sub: a file: param that is missing, a cycle or not a path is reported where it is used") {
  const std::string chan = "voice = param { default: 1 }\nmain = output {}\nv = sub { file: voice }\nv -> main\n";
  const std::pair<const char*, const char*> cases[] = {{"\"nope.sub\"", "cannot read subpatch 'patches/nope.sub'"},
                                                       {"\"lib/chan.sub\"", "cycle at 'patches/lib/chan.sub'"},
                                                       {"2", "expects a quoted path"}};
  for (const auto& [arg, want] : cases) {
    CAPTURE(arg);
    auto e = expand(("a = sub { file: \"lib/chan.sub\", voice: " + std::string(arg) + " }\n").c_str(),
                    {{"patches/lib/chan.sub", chan}});
    REQUIRE(e.errors.size() == 1);
    CHECK(e.errors[0].msg.find(want) != std::string::npos);
    CHECK(e.errors[0].file == "patches/lib/chan.sub");
    CHECK(e.errors[0].line == 3);
  }
  auto missing = expand("a = sub { file: \"lib/chan.sub\", voice: \"nope.sub\" }\n", {{"patches/lib/chan.sub", chan}});
  CHECK(missing.files.back() == "patches/nope.sub");  // watched, so creating it reloads
}

TEST_CASE("sub: a param named file or def is refused where it is declared") {
  for (const char* name : {"file", "def"}) {
    auto e = expand((std::string("main = output {}\n  ") + name + " = param { default: 1 }\n").c_str());
    REQUIRE(e.errors.size() == 1);
    CHECK(e.errors[0].line == 2);
    CHECK(e.errors[0].col == 3);
    CHECK(e.errors[0].msg.find("can never be set") != std::string::npos);
  }
}

TEST_CASE("sub: an input set in braces gets the cable to write instead") {
  const std::map<std::string, std::string> files = {{"patches/a.sub", "makeup = input {}\nx = output {}\nmakeup -> x\n"}};
  const std::pair<const char*, const char*> cases[] = {
      {"5", "5 -> bus.makeup"}, {"400ms", "0.4 -> bus.makeup"}, {"lfo", "lfo -> bus.makeup"}};
  for (const auto& [arg, want] : cases) {
    auto e = expand(("bus = sub { file: \"a.sub\", makeup: " + std::string(arg) + " }\n").c_str(), files);
    REQUIRE(e.errors.size() == 1);
    CHECK(e.errors[0].msg.find("is an input of sub 'bus'") != std::string::npos);
    CHECK(e.errors[0].msg.find(want) != std::string::npos);
  }
}

namespace {
// A patch in song/, a sub in lib/ and a sub in lib/deep/, each with its own files.
struct Tree {
  std::filesystem::path root = std::filesystem::temp_directory_path() / "ms_subs_paths_test";
  Tree() {
    std::filesystem::remove_all(root);
    write("lib/mid.sub", "s = param { default: \"mid.trk\" }\nmain = output {}\n"
                         "v = sub { file: \"deep/leaf.sub\", s: s }\nv -> main\n");
    write("lib/deep/leaf.sub", "s = param { default: \"leaf.trk\" }\nmain = output {}\n"
                               "t = tracker { file: s }\nw = sampler { file: s }\nt.cva1 -> main\nw -> main\n");
  }
  ~Tree() { std::filesystem::remove_all(root); }
  std::string path(const std::string& name) const { return (root / name).string(); }
  void write(const std::string& name, const std::string& text) const {
    std::filesystem::create_directories((root / name).parent_path());
    std::ofstream(root / name) << text;
  }
  void song(const std::string& name) const { write(name, "track a cva\npattern p 1\n| 1\norder p\n"); }
  // The tracker file the patch `src` loads; the sampler must agree.
  std::string loaded(const std::string& src) const {
    auto b = graph::build_patch(src, path("song/p.patch"), 48000.0);
    REQUIRE(b.compiled.ok());
    for (const auto& m : b.ast.modules)
      if (m.type == "sampler") CHECK(find_cfg(m, "file")->value.str == b.files.back());
    return b.files.back();
  }
};
}  // namespace

TEST_CASE("a path starts at the file it was typed in, through nested subs") {
  Tree t;
  for (const char* f : {"song/a.trk", "lib/a.trk", "lib/deep/a.trk", "lib/mid.trk", "lib/deep/leaf.trk", "lib/deep/old.trk"})
    t.song(f);
  CHECK(t.loaded("v = sub { file: \"../lib/mid.sub\", s: \"a.trk\" }\nv -> out.in\n") == t.path("song/a.trk"));
  CHECK(t.loaded("v = sub { file: \"../lib/mid.sub\" }\nv -> out.in\n") == t.path("lib/mid.trk"));
  CHECK(t.loaded("v = sub { file: \"../lib/deep/leaf.sub\" }\nv -> out.in\n") == t.path("lib/deep/leaf.trk"));
  CHECK(t.loaded("v = sub { file: \"../lib/mid.sub\", s: \"" + t.path("lib/a.trk") + "\" }\nv -> out.in\n") ==
        t.path("lib/a.trk"));
  // Not beside the caller: the place these paths used to start.
  CHECK(t.loaded("v = sub { file: \"../lib/mid.sub\", s: \"old.trk\" }\nv -> out.in\n") == t.path("lib/deep/old.trk"));
}

TEST_CASE("a plugin's path starts beside the patch; a name or a path from elsewhere is left alone") {
  Tree t;
  t.write("song/synths/x.clap", "not a library");
  for (const auto& [typed, want] : {std::pair<std::string, std::string>{"synths/x.clap", t.path("song/synths/x.clap")},
                                    {"No Such Synth", "No Such Synth"},
                                    {"~/no/such.clap", "~/no/such.clap"}}) {
    auto b = graph::build_patch("p = plugin { file: \"" + typed + "\" }\np -> out.in\n", t.path("song/p.patch"), 48000.0);
    REQUIRE(b.compiled.ok());
    CHECK(find_cfg(*find_mod(b.ast, "p"), "file")->value.str == want);
  }
}

TEST_CASE("a build says whether the patch is itself a sub") {
  CHECK(graph::build_patch("o = vco {}\nx = output {}\no -> x\n", "a.sub", 48000.0).is_sub);
  CHECK_FALSE(graph::build_patch("o = vco {}\n", "a.patch", 48000.0).is_sub);
}

TEST_CASE("build_patch warns when a cable only adds to an input resting at its maximum") {
  const auto warnings = [](const std::string& cables, const std::string& vel = "") {
    const auto b = graph::build_patch(
        "s = stepseq { steps: [1] }\nl = lfo {}\nf = fm { " + vel + " }\n" + cables +
            "f -> out.in\n", "", 48000.0, false);
    REQUIRE(b.compiled.ok());
    return b.warnings;
  };
  const Diags w = warnings("s.vel -> f.vel\n");
  REQUIRE(w.size() == 1);
  CHECK(w[0].line == 4);
  CHECK(w[0].msg == "cable into 'f.vel' adds to its default of 1 and is clamped; "
                    "write vel: 0 in f to let it play");
  CHECK(warnings("s.vel -> f.vel\n", "vel: 0").empty());
  CHECK(warnings("-1 -> f.vel\ns.vel -> f.vel\n").empty());   // a literal moves the base
  CHECK(warnings("s.vel -> f.vel : -0.5\n").empty());         // an attenuator
  CHECK(warnings("s.vel -> f.vel\ns -> f.vel : -1\n").empty());
  CHECK(warnings("l -> f.vel : 0.3\n").empty());              // swings below 0
  CHECK(warnings("s -> f.v_oct\n").empty());
  // Once for a voice group, under the name as written.
  const Diags v = warnings("bed = voice { n: 3 }\nbed.g = fm {}\ns.vel -> bed.g.vel\nbed.g -> out.in\n");
  REQUIRE(v.size() == 1);
  CHECK(v[0].msg.find("'bed.g.vel'") != std::string::npos);
}

TEST_CASE("build_patch warns of a vca that never closes and a delay time added to its default") {
  const auto warnings = [](const std::string& decls, const std::string& cables) {
    const auto b = graph::build_patch("e = func {}\nl = lfo {}\nt = tempo {}\n" + decls + cables + "x -> out.in\n", "", 48000.0, false);
    REQUIRE(b.compiled.ok());
    std::string all;
    for (const auto& w : b.warnings)
      if (w.msg.find("adds to") != std::string::npos) all += w.msg + "\n";
    return all;
  };
  CHECK(warnings("x = vca {}\n", "e -> x.cv\n") ==
        "cable into 'x.cv' adds to a gain of 1, so it never closes; write gain: 0 in x to let it play\n");
  CHECK(warnings("x = vca { gain: 0 }\n", "e -> x.cv\n").empty());
  CHECK(warnings("x = vca { gain: 1 }\n", "e -> x.cv\n").empty());     // said on purpose
  CHECK(warnings("x = vca {}\n", "l -> x.cv : 0.3\n").empty());        // tremolo
  CHECK(warnings("x = vca {}\n", "e -> x.cv : -0.5\n").empty());       // ducking
  CHECK(warnings("x = vca {}\n", "e -> x.cv\n-1 -> x.gain\n").empty());
  CHECK(warnings("x = vca {}\n", "e -> x.gain\n").empty());
  CHECK(warnings("x = delay {}\n", "t.seconds -> x.time\n") ==
        "cable into 'x.time' adds to its default of 0.4 s; write time: 0 in x to let it play\n");
  CHECK(warnings("x = delay { time: 0 }\n", "t.seconds -> x.time\n").empty());
  CHECK(warnings("x = delay {}\n", "e -> x.time : 0.01\n").empty());   // modulation round the default
}

TEST_CASE("no shipped patch cables into an input that clamps it away") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path() / "patches";
  for (const auto& e : std::filesystem::recursive_directory_iterator(root)) {
    if (e.path().extension() != ".patch" && e.path().extension() != ".sub") continue;
    std::string src;
    REQUIRE(graph::read_text_file(e.path().string(), src));
    for (const auto& w : graph::build_patch(src, e.path().string(), 48000.0, false).warnings)
      CHECK_MESSAGE(w.msg.find("adds to") == std::string::npos,
                    (e.path().string() + ": " + w.msg));
  }
}

TEST_CASE("build_patch: a take moves every seed that draws, together, and 0 leaves them") {
  const char* src =
      "a = noise {}\nb = noise { seed: 1 }\nc = noise { seed: 2 }\np = piano { seed: 3 }\n"
      "poly = alloc { n: 3 }\ng = voice { notes: poly }\ng.r = random { seed: 4 }\n"
      "a -> out.in\nb -> out.in\nc -> out.in\np -> out.in\ng.r -> out.in\n";
  const auto seeds = [&](int take) {
    const auto b = graph::build_patch(src, "p.patch", 48000.0, /*instances=*/false, take);
    REQUIRE(b.compiled.ok());
    std::map<std::string, double> out;
    for (const auto& n : b.compiled.graph->nodes) out[n.name] = ms::dsp::cfg_num(n.config, "seed", -1.0);
    return out;
  };
  auto written = seeds(0), one = seeds(1), two = seeds(2);
  CHECK(written["a"] == -1.0);  // not written, so still not there
  CHECK(written["c"] == 2.0);
  CHECK(one["a"] == one["b"]);  // both seed 1, written or default
  CHECK(one["b"] != one["c"]);
  for (const char* n : {"a", "b", "c", "g.r#0", "g.r#1", "g.r#2"}) {
    CAPTURE(n);
    CHECK(one[n] != written[n]);
    CHECK(one[n] != two[n]);
  }
  CHECK(one["g.r#1"] != one["g.r#2"]);
  CHECK(one["p"] == 3.0);  // a piano's seed builds the instrument
  CHECK(one == seeds(1));
}
