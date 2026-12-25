#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "dsp/modules.h"
#include "graph/subs.h"

using namespace ms::dsp;

namespace {
const auto kRoot = std::filesystem::path(__FILE__).parent_path().parent_path();

std::string read_repo_file(const std::filesystem::path& relative) {
  std::ifstream file(kRoot / relative);
  INFO("reading " << (kRoot / relative));
  REQUIRE(file.good());
  return std::string(std::istreambuf_iterator<char>(file),
                     std::istreambuf_iterator<char>());
}

void check_contains(const std::string& text, const std::string& needle) {
  CAPTURE(needle);
  CHECK(text.find(needle) != std::string::npos);
}
}  // namespace

TEST_CASE("module reference covers every registered module") {
  const std::string text = read_repo_file("docs/reference/modules.md");
  for (const ModuleInfo* info : all_modules()) {
    CAPTURE(info->type);
    CHECK(text.find("## `" + std::string(info->type) + "`") !=
          std::string::npos);
  }
  // The quick palette is where a reader looks first: it names every module.
  const auto palette_at = text.find("## Quick palette");
  REQUIRE(palette_at != std::string::npos);
  const std::string palette = text.substr(palette_at, text.find("\n## ", palette_at + 1) - palette_at);
  for (const ModuleInfo* info : all_modules()) {
    CAPTURE(info->type);
    CHECK(palette.find("`" + std::string(info->type) + "`") != std::string::npos);
  }
}

TEST_CASE("patch syntax reference covers the conventions and compile-time constructs") {
  const std::string text = read_repo_file("docs/reference/patch-syntax.md");
  for (const char* section : {"## Signal conventions", "## Statements", "## Units",
                              "## Note names", "## Voice groups", "## Subpatches"}) {
    CAPTURE(section);
    CHECK(text.find(section) != std::string::npos);
  }
  for (const char* pseudo : {"sub", "subdef", "param", "input", "output"}) {
    CAPTURE(pseudo);
    CHECK(text.find("### `" + std::string(pseudo) + "`") != std::string::npos);
  }
}

TEST_CASE("subpatch library reference covers every shipped .sub and its interface") {
  const std::string text = read_repo_file("docs/reference/subpatch-library.md");
  const auto lib = kRoot / "patches" / "lib";
  for (const auto& e : std::filesystem::recursive_directory_iterator(lib)) {
    if (e.path().extension() != ".sub") continue;
    const std::string rel = "lib/" + e.path().lexically_relative(lib).generic_string();
    CAPTURE(rel);
    const auto at = text.find("## `" + rel + "`");
    REQUIRE(at != std::string::npos);
    const std::string section = text.substr(at, text.find("\n## ", at + 1) - at);
    // Every `name = param|input|output {` declaration is named in its section.
    std::ifstream file(e.path());
    for (std::string line; std::getline(file, line);) {
      const auto eq = line.find('=');
      if (eq == std::string::npos || line.find('#') < eq) continue;
      const auto kind_at = line.find_first_not_of(' ', eq + 1);
      if (kind_at == std::string::npos) continue;
      const std::string rest = line.substr(kind_at);
      if (rest.rfind("param", 0) != 0 && rest.rfind("input", 0) != 0 &&
          rest.rfind("output", 0) != 0)
        continue;
      const auto b = line.find_first_not_of(' ');
      const std::string name = line.substr(b, line.find_first_of(" =", b) - b);
      if (name.find('.') != std::string::npos) continue;  // demo.* and the like
      CAPTURE(name);
      CHECK(section.find("`" + name + "`") != std::string::npos);
    }
  }
}

TEST_CASE("every relative link in the docs resolves") {
  // Walks README.md and docs/ (not the dated design records, which keep the
  // paths they were written with) for markdown links to local files.
  std::vector<std::filesystem::path> pages = {kRoot / "README.md"};
  for (const auto& e : std::filesystem::recursive_directory_iterator(kRoot / "docs")) {
    const auto rel = e.path().lexically_relative(kRoot / "docs").string();
    if (e.path().extension() != ".md" || rel.rfind("superpowers", 0) == 0 ||
        rel.rfind("plans", 0) == 0 || rel.rfind("research", 0) == 0)
      continue;
    pages.push_back(e.path());
  }
  for (const auto& page : pages) {
    const std::string text = read_repo_file(page.lexically_relative(kRoot));
    for (size_t at = text.find("]("); at != std::string::npos; at = text.find("](", at + 2)) {
      const size_t end = text.find(')', at);
      if (end == std::string::npos) break;
      std::string target = text.substr(at + 2, end - at - 2);
      if (target.empty() || target[0] == '#' || target.find("://") != std::string::npos)
        continue;
      target = target.substr(0, target.find('#'));
      CAPTURE(page.lexically_relative(kRoot).string());
      CAPTURE(target);
      CHECK(std::filesystem::exists(page.parent_path() / target));
    }
  }
}

TEST_CASE("license and attribution records cover implementation provenance") {
  const std::string license = read_repo_file("LICENSE");
  check_contains(license, "Copyright (c) 2026 Ben Sandbrook");
  check_contains(license, "Permission is hereby granted");

  const std::string notices = read_repo_file("THIRD_PARTY_NOTICES.md");
  for (const char* required : {
           "Copyright 2015 Emilie Gillet",
           "Copyright 2012 Emilie Gillet",
           "BSD-2-Clause",
           "Copyright (c) 2013-2021, Cameron Desrochers",
           "Copyright © 2018 Wim Taymans",
           "Copyright (c) 2016-2023 Viktor Kirilov",
           "Copyright 2012 Google Inc.",
       }) {
    check_contains(notices, required);
  }

  const std::string attribution = read_repo_file("docs/attribution.md");
  for (const char* required : {
           "Mutable Instruments Rings", "Karplus", "Dattorro",
           "Giannoulis", "Bristow-Johnson", "Parker", "Vicanek",
           "Fourier series", "Zavalishin", "Simper", "Toussaint",
           "Marsaglia", "readerwriterqueue", "PipeWire", "doctest",
           "Music Synthesizer for Android",
       }) {
    check_contains(attribution, required);
  }

  for (const char* source : {
           "src/dsp/resonate.h",
           "src/dsp/modules/modal.cpp",
           "src/dsp/modules/string.cpp",
           "src/rt/spsc.h",
       }) {
    const std::string text = read_repo_file(source);
    check_contains(text, "docs/attribution.md");
    check_contains(text, "THIRD_PARTY_NOTICES.md");
  }

  const std::string guidance = read_repo_file("CLAUDE.md");
  check_contains(guidance, "## Attribution and licensing");
  check_contains(guidance, "docs/attribution.md");
  check_contains(guidance, "THIRD_PARTY_NOTICES.md");
  check_contains(guidance, "absent, unclear, or incompatible");
}

TEST_CASE("every module declared in a docs or skills example has settings that exist") {
  // Each `x = type { ... }` in a fenced block, compiled on its own: a renamed
  // module, input, config or option fails here instead of in a reader's patch.
  std::vector<std::filesystem::path> pages{kRoot / "README.md"};
  for (const char* dir : {"docs/tutorials", "docs/how-to", "docs/reference", "docs/explanation", ".claude/skills"})
    for (const auto& e : std::filesystem::recursive_directory_iterator(kRoot / dir))
      if (e.path().extension() == ".md") pages.push_back(e.path());
  int tried = 0;
  for (const auto& page : pages) {
    CAPTURE(page);
    std::istringstream in(read_repo_file(std::filesystem::relative(page, kRoot)));
    bool fenced = false;
    for (std::string line; std::getline(in, line);) {
      if (line.find("```") != std::string::npos) fenced = !fenced;
      const auto eq = line.find(" = "), open = line.find('{');
      if (!fenced || line.find('#') < open || eq == std::string::npos || open == std::string::npos || eq > open) continue;
      const auto type_at = line.find_first_not_of(' ', eq + 2);
      const ModuleInfo* info = find_module(line.substr(type_at, line.find_first_of(" {", type_at) - type_at));
      if (!info || line.find("...") != std::string::npos) continue;
      while (line.find('}', open) == std::string::npos) {
        std::string more;
        if (!std::getline(in, more)) break;
        line += "\n" + more;
      }
      const std::string src = "x = " + line.substr(type_at, line.find('}', open) + 1 - type_at) + "\n";
      CAPTURE(src);
      ++tried;
      for (const auto& e : ms::graph::build_patch(src, "page.patch", 48000.0).compiled.errors) {
        CAPTURE(e.msg);
        // A name standing for a sub's param, or a song the page only describes.
        const bool elsewhere = e.msg.find("param") != std::string::npos || e.msg.find("cannot read tracker file") != std::string::npos;
        CHECK(elsewhere);
      }
    }
  }
  CHECK(tried > 300);
}
