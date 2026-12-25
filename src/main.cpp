#include <algorithm>
#include <array>
#include <sys/stat.h>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <deque>
#include <limits>
#include <unistd.h>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "dsl/lexer.h"
#include "dsl/suggest.h"
#include "dsp/clap_host.h"
#include "engine/controller.h"
#include "engine/engine.h"
#include "engine/runaway.h"
#ifdef RATSNEST_PIPEWIRE
#include "engine/audio_in.h"
#include "engine/midi_in.h"
#include "engine/pipewire_out.h"
#endif
#include "engine/rt_runner.h"
#include "engine/song_time.h"
#include "graph/graph.h"
#include "graph/subs.h"
#include "graph/tap.h"
#include "io/levels.h"
#include "io/loudness.h"
#include "io/smf.h"
#include "io/trk_list.h"
#include "io/wav.h"
#include "io/watcher.h"
#include "rt/denormal.h"

namespace ms { extern const char* const kModulesDoc; }  // src/modules_doc.cpp.in

namespace {

constexpr char kUsage[] =
      "usage:\n"
      "  ratsnest check  <patch> [--notes]   validate; errors print as file:line:col; with\n"
      "                                      trackers, print each song's length, or every\n"
      "                                      note and when it plays\n"
      "  ratsnest check  <song.trk> [--notes]  validate a tracker song on its own and\n"
      "                                      print its length and tracks, or every note\n"
      "  ratsnest render <patch> [options]   offline render to a WAV\n"
      "      -d <dur>          length (default 10s)\n"
      "      -d song           until every tracker song has ended, or first looped\n"
      "      -d loop           one pass of the tracker loop, to repeat seamlessly\n"
      "      --tail <dur>      this much more after -d, for releases and reverb\n"
      "      --start <dur>     begin the take this far in (the skipped part still runs)\n"
      "      -o <file.wav>     output path (default out.wav)\n"
      "      --rate <hz>       sample rate (default 48000)\n"
      "      --bits 16|24|32   16/24: dithered integer PCM; 32: float (default)\n"
      "      --stats [<dur>]   print peak, true peak, LUFS, LRA, RMS, DC, brightness and\n"
      "                        a timeline per window (default 10s)\n"
      "      --tap NAME[=node[.port]]  also write <out>.NAME.wav from that endpoint (stereo\n"
      "                        if it has l/r or out_l/out_r) and print its stats; repeatable\n"
      "      --tap 'NAME=node->node'   the same for the cables between two nodes, after their\n"
      "                        gains: what a part adds to a bus\n"
      "      --values NAME[=...]  a --tap printed as values, for a control signal (min, max,\n"
      "                        mean, start, end); the default for tracker, lfo, adsr...\n"
      "      --seed <N>|random  another take of a patch with chance in it (1..9999)\n"
      "      --midi <file.mid>  play a Standard MIDI File into the patch's midi modules\n"
#ifdef RATSNEST_PIPEWIRE
      "  ratsnest play   <patch> [options]   live PipeWire output; hot-reloads on save\n"
      "      --latency <N/RATE>  e.g. 256/48000\n"
      "      --rate <hz>         sample rate (default 48000)\n"
      "      --seed <N>|random  as in render; random prints the number it picked\n"
      "      --watch <mod[.port]>  show that signal's value in the status line\n"
#endif
      "  ratsnest describe [module_type]     module interfaces as JSON\n"
      "  ratsnest describe <module_type> --doc  its page of the manual: what every\n"
      "                                      port means, its range and default\n"
      "  ratsnest plugins [file [Name=v...]] installed CLAP plugins; with a file, its\n"
      "                                      plugin ids and params (for `plugin`),\n"
      "                                      after applying any `set:`-style values\n"
      "ratsnest <command> --help prints one command's part.  <patch>: a .patch or a .sub\n"
      "durations: 90, 90s, 500ms, 2m.  Docs: docs/README.md (CLI: docs/reference/cli.md)\n";

const std::vector<std::string> kCommands = {"check", "render", "play", "describe", "plugins"};

bool is_help(const char* arg) { return !std::strcmp(arg, "--help") || !std::strcmp(arg, "-h"); }

// The lines of kUsage about one command; empty for a command this build lacks.
std::string usage_of(const std::string& cmd) {
  std::istringstream lines(kUsage);
  std::string part;
  bool in = false;
  for (std::string line; std::getline(lines, line);) {
    if (!line.starts_with("   ")) in = line.starts_with("  ratsnest " + cmd + " ");
    if (in) part += line + "\n";
  }
  return part;
}

// After the line saying what is wrong with a command's arguments. Always 2, a usage error.
int see_help(const char* cmd) {
  std::fprintf(stderr, "'ratsnest %s --help' lists what it takes\n", cmd);
  return 2;
}

// Says what is wrong with an argument the command did not take: an option it
// lacks, one missing its value, or a stray word. Always false. The options are
// those kUsage names, so the help and the suggestions cannot disagree.
bool bad_option(const char* cmd, const std::string& arg) {
  std::vector<std::string> known;
  std::string word;
  for (const char c : usage_of(cmd)) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-') { word += c; continue; }
    if (word.starts_with("-") && word.size() > 1 && std::isalpha(static_cast<unsigned char>(word.back())) &&
        std::ranges::count(known, word) == 0)
      known.push_back(word);
    word.clear();
  }
  if (!arg.starts_with("-"))
    std::fprintf(stderr, "error: unexpected argument '%s'\n", arg.c_str());
  else if (std::ranges::count(known, arg) > 0)
    std::fprintf(stderr, "error: %s needs a value\n", arg.c_str());
  else
    std::fprintf(stderr, "error: unknown option '%s'%s\n", arg.c_str(),
                 ms::dsl::did_you_mean(arg, known, " (options: " + ms::dsl::join(known) + ")").c_str());
  return false;
}

// ---- describe ---------------------------------------------------------------

// Registry names and enum values are built-in identifiers, never user strings.
// Keep discovery beside validation's metadata so agents see the actual surface.
// The comma before every JSON array element but the first.
const char* sep(size_t i) { return i ? "," : ""; }

const char* config_kind(const ms::dsp::ConfigInfo& c) {
  using K = ms::dsp::ConfigKind;
  if (c.kind == K::Enums) return "enum_array";
  if (c.kind == K::Texts) return "text_array";
  if (c.enum_vals) return "enum";
  if (c.kind == K::Numbers) return "number_array";
  return c.kind == K::Text ? "text" : "number";
}

void describe_config(const ms::dsp::ConfigInfo& c) {
  std::printf("{\"name\":\"%s\",\"kind\":\"%s\"", c.name, config_kind(c));
  if (c.enum_vals) {
    std::printf(",\"values\":[");
    for (size_t j = 0; c.enum_vals[j]; ++j)
      std::printf("%s\"%s\"", sep(j), c.enum_vals[j]);
    std::printf("]");
  }
  std::printf("}");
}

void describe(const ms::dsp::ModuleInfo& m) {
  std::printf("{\"type\":\"%s\",\"inputs\":[", m.type);
  for (size_t i = 0; i < m.inputs.size(); ++i) {
    const auto& in = m.inputs[i];
    std::printf("%s{\"name\":\"%s\",\"base\":%.9g,\"glide\":%s}", sep(i), in.name,
                static_cast<double>(in.def), in.glide ? "true" : "false");
  }
  std::printf("],\"configs\":[");
  for (size_t i = 0; i < m.configs.size(); ++i) {
    std::printf("%s", sep(i));
    describe_config(m.configs[i]);
  }
  std::printf("],\"outputs\":[");
  for (size_t i = 0; i < m.outputs.size(); ++i)
    std::printf("%s\"%s\"", sep(i), m.outputs[i].name);
  std::printf("],\"default_output\":");
  if (m.outputs.empty()) std::printf("null");
  else std::printf("\"%s\"", m.outputs[0].name);
  std::printf("}");
}

// The module's section of docs/reference/modules.md: what each port means, and
// its range.
void print_doc(const char* type) {
  const std::string_view all(ms::kModulesDoc);
  const size_t at = all.find("\n## `" + std::string(type) + "`") + 1;
  const std::string_view part = all.substr(at, all.find("\n## ", at) - at);
  std::printf("%.*s", static_cast<int>(part.size()), part.data());
}

int cmd_describe(int argc, char** argv) {
  const bool doc = argc == 4 && !std::strcmp(argv[3], "--doc");
  if (argc > 3 && !doc) return bad_option("describe", argv[3]), see_help("describe");
  if (argc >= 3) {
    const auto* m = ms::dsp::find_module(argv[2]);
    if (!m) {
      std::fprintf(stderr, "error: unknown module type '%s'%s\n", argv[2],
                   ms::dsl::did_you_mean(argv[2], ms::graph::module_types()).c_str());
      return 1;
    }
    if (doc) print_doc(m->type);
    else describe(*m);
  } else {
    std::printf("[");
    const char* sep = "";
    for (const auto* m : ms::dsp::all_modules()) {
      std::printf("%s", sep);
      describe(*m);
      sep = ",\n";
    }
    std::printf("]");
  }
  std::printf("\n");
  return 0;
}

// ---- plugins ----------------------------------------------------------------

// One plugin's params, as a `plugin { params: [...] }` author needs them: the
// name to list and the default as a normalized p-input base.
// Any `Name=value` arguments are applied first, as `set:` would, so the
// listing shows the names and values they lead to. False if the plugin cannot
// be made or refuses one; the reason goes to stderr, out of a piped listing.
bool list_params(const clap_plugin_factory_t* f, const clap_plugin_descriptor_t* d,
                 const std::vector<std::string>& sets) {
  const clap_plugin_t* p = f->create_plugin(f, ms::dsp::clap::host(), d->id);
  if (!p || !p->init(p)) {
    std::fprintf(stderr, "error: %s: cannot create the plugin\n", d->id);
    if (p) p->destroy(p);
    return false;
  }
  const std::string err = ms::dsp::clap::apply(p, sets);
  if (!err.empty()) std::fprintf(stderr, "error: %s: %s\n", d->id, err.c_str());
  for (const auto& q : ms::dsp::clap::params(p)) {
    const double span = q.max - q.min;
    const std::string shown = ms::dsp::clap::text(p, q.id, q.value);
    std::printf("    %-8u \"%s\"  %g..%g  = %g%s%s%s (p base %.3f)%s\n", q.id, q.name.c_str(),
                q.min, q.max, q.value, shown.empty() ? "" : " [", shown.c_str(),
                shown.empty() ? "" : "]", span > 0 ? (q.value - q.min) / span : 0.0,
                q.stepped ? "  stepped" : "");
  }
  p->destroy(p);
  return err.empty();
}

int cmd_plugins(int argc, char** argv) {
  const bool one = argc >= 3;
  const std::vector<std::string> sets(argv + std::min(argc, 3), argv + argc);
  std::vector<std::string> files;
  if (one) files.push_back(ms::dsp::clap::resolve(argv[2]));
  else files = ms::dsp::clap::installed();
  if (one && files[0].empty()) {
    std::fprintf(stderr, "error: no plugin '%s' on the CLAP search path\n", argv[2]);
    return 1;
  }
  if (files.empty())
    std::fputs("no CLAP plugins in $CLAP_PATH, ~/.clap, /usr/lib/clap or /usr/local/lib/clap\n", stderr);
  bool listed = false;  // some plugin in the one file took every value
  for (const auto& file : files) {
    std::string err;
    const auto* f = ms::dsp::clap::factory(file, err);
    std::printf("%s%s%s\n", file.c_str(), err.empty() ? "" : "  error: ", err.c_str());
    for (uint32_t i = 0, n = f ? f->get_plugin_count(f) : 0; i < n; ++i) {
      const auto* d = f->get_plugin_descriptor(f, i);
      std::printf("  id: \"%s\"  (%s)\n", d->id, d->name);
      if (one) listed |= list_params(f, d, sets);
    }
  }
  return one && !listed;
}

// ---- loading ----------------------------------------------------------------

// Diagnostics without a file of their own belong to the patch itself.
void report(const std::string& patch, const ms::Diags& ds, const char* kind = "error") {
  for (const auto& d : ds)
    std::fprintf(stderr, "%s:%d:%d: %s: %s\n",
                 d.file.empty() ? patch.c_str() : d.file.c_str(),
                 d.line, d.col, kind, d.msg.c_str());
}

// Why read_text_file refused `path`; for a missing file, with the nearest name
// beside it.
std::string why_unreadable(const std::filesystem::path& path) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::file_status st = fs::status(path, ec);
  if (fs::is_directory(st)) return "it is a directory";
  if (fs::is_regular_file(st) || st.type() == fs::file_type::none) return "permission denied";
  if (fs::exists(st)) return "it is not a regular file";
  std::vector<std::string> names;
  const fs::path dir = path.has_parent_path() ? path.parent_path() : ".";
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (const auto ext = it->path().extension(); ext == ".patch" || ext == ".sub" || ext == ".trk")
      names.push_back(it->path().filename().string());
  std::ranges::sort(names);
  return "no such file" + ms::dsl::did_you_mean(path.filename().string(), names);
}

// Reads a patch or song named on the command line; false after printing why not.
bool read_source(const std::string& path, std::string& src) {
  std::string why;
  if (!ms::graph::read_text_file(path, src)) why = why_unreadable(path);
  else if (src.find('\0') != std::string::npos) why = "it is not a text file";
  if (!why.empty()) std::fprintf(stderr, "error: cannot read '%s': %s\n", path.c_str(), why.c_str());
  return why.empty();
}

// read_source for a command that needs a patch: a song has no sound of its own.
bool read_patch(const std::string& path, std::string& src) {
  if (!path.ends_with(".trk")) return read_source(path, src);
  std::fprintf(stderr, "error: '%s' is a tracker song, not a patch; 'ratsnest check' takes it alone,"
               " and a patch plays it with tracker { file: \"...\" }\n", path.c_str());
  return false;
}

// Reads and builds the patch; false after printing why it failed.
bool build(const std::string& path, double rate, int seed, std::string& src, ms::graph::PatchBuild& b) {
  if (!read_patch(path, src)) return false;
  b = ms::graph::build_patch(src, path, rate, /*instances=*/true, seed);
  if (!b.compiled.ok()) report(path, b.compiled.errors);
  report(path, b.warnings, "warning");
  return b.compiled.ok();
}

void warn_silent(const std::string& path, const ms::graph::Graph& g) {
  if (g.in_cables[static_cast<size_t>(g.out_node)].empty())
    std::fprintf(stderr, "%s: warning: nothing is cabled into 'out'; the patch is silent\n",
                 path.c_str());
}

// Takes the built graph, warning if nothing reaches `out`.
std::unique_ptr<ms::graph::Graph> take_graph(const std::string& path, ms::graph::PatchBuild& b) {
  warn_silent(path, *b.compiled.graph);
  return std::move(b.compiled.graph);
}

// A .trk on its own: its errors and warnings, then its shape or its notes.
int check_song(const std::string& path, bool list) {
  std::string text;
  if (!read_source(path, text)) return 1;
  const ms::io::TrkParse p = ms::io::parse_trk(text);
  report(path, p.errors);
  if (!p.ok()) return 1;
  report(path, p.warnings, "warning");
  std::printf("%d rows in %d steps, %s\n", p.song.length(), p.song.steps(),
              p.song.loop < 0 ? "then it ends" : ("looping from step " + std::to_string(p.song.loop)).c_str());
  std::fputs((list ? ms::io::list_notes(p) : ms::io::list_tracks(p)).c_str(), stdout);
  return 0;
}

int cmd_check(const std::string& path, int argc, char** argv) {
  const bool song = path.ends_with(".trk"), notes = argc > 3 && !std::strcmp(argv[3], "--notes");
  if (argc > 3 + notes) return bad_option("check", argv[3 + notes]), see_help("check");
  if (song) return check_song(path, notes);
  std::string src;
  ms::graph::PatchBuild b;
  if (!build(path, 48000.0, 0, src, b)) return 1;
  // A sub sounds through its outputs, not `out`.
  const auto graph = b.is_sub ? std::move(b.compiled.graph) : take_graph(path, b);
  std::printf("ok\n");
  ms::rt::flush_denormals_on_this_thread();
  for (const auto& s : ms::engine::measure_songs(*graph)) {
    std::printf("%s\n", ms::engine::song_line(s).c_str());
    if (notes) std::fputs(ms::io::list_notes(ms::io::parse_trk(s.text), s.row_start).c_str(), stdout);
  }
  return 0;
}

// ---- argument parsing -------------------------------------------------------

// Seconds from "90", "90s", "500ms" or "2m"; NaN for anything else, so a
// typo is an error rather than a silently different length.
double parse_duration(const std::string& s) {
  double v = 0.0;
  const size_t n = ms::dsl::scan_number(s, v);
  const std::string unit = s.substr(n);
  for (const auto& [u, k] : {std::pair{"", 1.0}, {"s", 1.0}, {"ms", 0.001}, {"m", 60.0}})
    if (n > 0 && unit == u) return v * k;
  return std::nan("");
}

// --rate: a whole number of Hz in 8000..384000. Anything else is an error
// rather than a patch compiled for a rate no device or WAV can carry.
bool rate_option(const char* s, double& rate) {
  char* end = nullptr;
  const long hz = std::strtol(s, &end, 10);  // "" parses as 0: out of range
  rate = static_cast<double>(hz);
  if (*end == '\0' && hz == std::clamp(hz, 8000L, 384000L)) return true;
  std::fprintf(stderr, "error: --rate needs a whole sample rate from 8000 to 384000 Hz, not '%s'\n", s);
  return false;
}

// --bits: 16, 24 or 32.
bool bits_option(const char* s, int& bits) {
  for (const int b : {16, 24, 32})
    if (std::to_string(b) == s) return bits = b, true;
  std::fprintf(stderr, "error: --bits takes 16, 24 or 32, not '%s'\n", s);
  return false;
}

// --seed: 1..9999, or `random` to pick one and print it, so that a take worth
// keeping can be had again.
bool seed_option(const char* s, int& seed) {
  constexpr int kMax = ms::graph::kMaxSeed;
  if (!std::strcmp(s, "random")) {
    std::random_device entropy;
    seed = std::uniform_int_distribution<int>(1, kMax)(entropy);
    std::fprintf(stderr, "seed %d  (--seed %d plays this again)\n", seed, seed);
    return true;
  }
  char* end = nullptr;
  const long n = std::strtol(s, &end, 10);
  seed = static_cast<int>(std::clamp(n, 0L, kMax + 1L));
  if (*end == '\0' && seed >= 1 && seed <= kMax) return true;
  std::fprintf(stderr, "error: --seed takes a whole number from 1 to %d, or random, not '%s'\n", kMax, s);
  return false;
}

// When argv[i] is `name` and a value follows, consumes both and returns the
// value; otherwise returns nullptr and leaves i alone. Another --option is no
// value: `-o --stats` is a missing name, not a file called --stats.
const char* option(int argc, char** argv, int& i, const char* name) {
  if (std::strcmp(argv[i], name) != 0 || i + 1 >= argc || !std::strncmp(argv[i + 1], "--", 2)) return nullptr;
  return argv[++i];
}

// --rate and --seed, which render and play share. False if argv[i] is neither;
// a bad value clears `ok`.
bool shared_option(int argc, char** argv, int& i, double& rate, int& seed, bool& ok) {
  if (const char* r = option(argc, argv, i, "--rate")) return ok = rate_option(r, rate), true;
  if (const char* s = option(argc, argv, i, "--seed")) return ok = seed_option(s, seed), true;
  return false;
}

// 20-cell text meter with `fill` cells lit.
std::string meter(int fill) {
  std::string b(20, '-');
  for (int i = 0; i < fill; ++i) b[static_cast<size_t>(i)] = '#';
  return b;
}

// ---- render -----------------------------------------------------------------

constexpr const char* kSpans[] = {"song", "loop", nullptr};  // what -d takes beside a duration
constexpr int kLoop = 1;

struct RenderOpts {
  double seconds = 10.0, rate = 48000.0, start_sec = 0.0;
  int span = -1;      // -d song or -d loop, in kSpans: the trackers give the length
  double tail = 0.0;  // --tail: this much longer than -d
  std::string out_path = "out.wav";
  double stats_window = 10.0;  // also the window of each --tap's table
  bool stats = false;
  int bits = 32, seed = 0;
  std::vector<ms::graph::Tap> taps;
  std::string midi_path;  // --midi: a Standard MIDI File to play into the patch
};

// --tap NAME, or --values NAME for a tap printed as values. False if argv[i]
// is neither.
bool tap_option(int argc, char** argv, int& i, std::vector<ms::graph::Tap>& taps) {
  for (const char* name : {"--tap", "--values"})
    if (const char* v = option(argc, argv, i, name)) {
      taps.push_back(ms::graph::parse_tap(v));
      taps.back().control = name[2] == 'v';
      return true;
    }
  return false;
}

bool parse_render(int argc, char** argv, RenderOpts& o) {
  bool ok = true;
  for (int i = 3; i < argc && ok; ++i) {
    if (shared_option(argc, argv, i, o.rate, o.seed, ok)) continue;
    else if (const char* v = option(argc, argv, i, "-d")) o.span = ms::dsp::enum_index(kSpans, v, -1), o.seconds = parse_duration(v);
    else if (const char* v = option(argc, argv, i, "--tail")) o.tail = parse_duration(v);
    else if (const char* v = option(argc, argv, i, "-o")) o.out_path = v;
    else if (const char* v = option(argc, argv, i, "--start")) o.start_sec = parse_duration(v);
    else if (const char* v = option(argc, argv, i, "--bits")) { if (!bits_option(v, o.bits)) return false; }
    else if (tap_option(argc, argv, i, o.taps)) continue;
    else if (const char* v = option(argc, argv, i, "--midi")) o.midi_path = v;
    else if (!std::strcmp(argv[i], "--stats")) {
      // The window length is optional: the next word, unless it is an option.
      o.stats = true;
      if (i + 1 < argc && argv[i + 1][0] != '-')
        o.stats_window = parse_duration(argv[++i]);
    }
    else return bad_option("render", argv[i]);
  }
  return ok;
}

struct Level {
  std::vector<ms::io::Window> ch;
  double lufs = 0.0;
  void add(const float* frame) {
    for (auto& w : ch) w.add(static_cast<double>(*frame++));
  }
  Level next() const {
    Level l;
    for (const auto& w : ch) l.ch.push_back(w.next());
    return l;
  }
  size_t frames() const { return ch[0].n; }
  double peak() const {
    double v = 0.0;
    for (const auto& w : ch) v = std::max({v, -w.min, w.max});
    return v;
  }
  template <class F> double sum(F&& of) const {
    double v = 0.0;
    for (const auto& w : ch) v += of(w);
    return v;
  }
  double energy() const { return sum([](const auto& w) { return w.energy; }); }
  double rms() const { return std::sqrt(energy() / static_cast<double>(ch.size() * frames())); }
  double dc() const { return sum([](const auto& w) { return w.mean(); }) / static_cast<double>(ch.size()); }
  double bright(double rate) const { return ms::io::brightness(energy(), sum([](const auto& w) { return w.diff; }), rate); }
};

double db(double v) { return 20.0 * std::log10(std::max(v, 1e-12)); }

// --midi: each event reaches the engine at its own frame, before that
// frame is processed (as RtRunner delivers live MIDI at a block start).
struct MidiFeed {
  std::vector<ms::io::TimedMidi> events;
  size_t next = 0;
  double rate = 48000.0;
  size_t frame(size_t i) const {
    return static_cast<size_t>(std::llround(std::max(0.0, events[i].seconds) * rate));
  }
  // Delivers every event due at or before frame `at`.
  void deliver(ms::engine::Engine& e, size_t at) {
    while (next < events.size() && frame(next) <= at) e.deliver_midi_event(events[next++].e);
  }
  // Frames from `at` that can run before the next event, at most n.
  size_t span(size_t at, size_t n) const {
    return next < events.size() ? std::min(n, frame(next) - at) : n;
  }
};

// A stateful graph has no seek: --start runs it from zero and discards the
// skipped samples. Block size cannot change the result (Engine::process is
// per-sample; tests/test_integration.cpp pins it), so chunk the discard
// instead of allocating a buffer for it.
void skip_frames(ms::engine::Engine& engine, size_t skip, MidiFeed& midi, ms::engine::Runaway& watch) {
  constexpr size_t kChunk = 4096;
  std::vector<float> sl(kChunk), sr(kChunk);  // the graph runs whole whatever is listened to
  for (size_t done = 0; done < skip;) {
    midi.deliver(engine, done);
    const size_t n = midi.span(done, std::min(kChunk, skip - done));
    watch.process(engine, sl.data(), sr.data(), n);
    done += n;
  }
}

constexpr size_t kRenderBlock = 4096;

// Stage beside the destination so a failed render leaves an existing mix
// intact. Each mix/stem holds one block of samples and one level per window.
class RenderFile {
 public:
  // `control` prints values in place of levels.
  RenderFile(std::string path, size_t channels, bool stats, bool control = false)
      : path_(std::move(path)), channels_(channels), stats_(stats), control_(control),
        samples_(kRenderBlock * channels) {
    total_.ch.resize(std::max<size_t>(channels, 2));  // a mono take plays from both sides
    window_ = total_;
  }
  RenderFile(const RenderFile&) = delete;
  ~RenderFile() {
    if (file_) std::fclose(file_);
    if (!temp_.empty()) std::remove(temp_.c_str());
  }

  bool open(size_t frames, int rate, int bits) {
    bits_ = bits;
    rate_ = rate;
    if (stats_) {
      programme_ = std::make_unique<ms::io::LoudnessMeter>(rate, total_.ch.size());
      segment_ = std::make_unique<ms::io::LoudnessMeter>(rate, total_.ch.size());
    }
    struct stat st{};
    const bool exists = lstat(path_.c_str(), &st) == 0;
    if (exists && (!S_ISREG(st.st_mode) || st.st_nlink > 1)) {
      // Preserve links and device outputs such as /dev/null.
      file_ = std::fopen(path_.c_str(), "wb");
    } else {
      if (exists && access(path_.c_str(), W_OK) != 0) return failed();
      std::string name = path_ + ".XXXXXX";
      const int fd = mkstemp(name.data());
      if (fd < 0) return failed();
      temp_ = std::move(name);
      const mode_t mask = umask(0);  // readable only by changing it
      umask(mask);
      fchmod(fd, exists ? st.st_mode & 0777 : 0666 & ~mask);
      file_ = fdopen(fd, "wb");
      if (!file_) close(fd);
    }
    if (!file_) return failed();
    return ms::io::write_wav_header(file_, frames, static_cast<int>(channels_), rate, bits_) || failed();
  }

  // `frame`: one sample a channel, and at least two.
  void sample(size_t i, const float* frame) {
    std::copy_n(frame, channels_, &samples_[i * channels_]);
    for (size_t c = 0; c < channels_; ++c) peak_ = std::max(peak_, std::abs(frame[c]));
    if (stats_) {
      programme_->add(frame);
      segment_->add(frame);
      total_.add(frame);
      window_.add(frame);
    }
  }

  bool flush(size_t n, bool window_end) {
    if (stats_ && window_end) {
      window_.lufs = segment_->finish().integrated;
      segment_ = std::make_unique<ms::io::LoudnessMeter>(rate_, total_.ch.size());
      windows_.push_back(window_);
      window_ = window_.next();
    }
    const size_t count = n * channels_;
    return ms::io::write_samples(file_, samples_.data(), count, bits_, seed_) || failed();
  }

  bool publish() {
    const int status = std::fclose(file_);
    file_ = nullptr;
    if (status != 0 || (!temp_.empty() && std::rename(temp_.c_str(), path_.c_str()) != 0)) return failed();
    temp_.clear();
    if (bits_ < 32 && peak_ > 1.0f)
      std::fprintf(stderr, "warning: '%s' is clipped: it peaks at %+.1f dBFS, and %d bits stop at 0; turn it down, or use --bits 32\n",
                   path_.c_str(), db(static_cast<double>(peak_)), bits_);
    return true;
  }

  const char* path() const { return path_.c_str(); }
  bool control() const { return control_; }
  double window_lufs(size_t i) const { return windows_[i].lufs; }
  void print_stats(const RenderOpts& o) const {
    if (!stats_) return;
    if (control_) return print_values(o);
    const auto lu = programme_->finish();
    std::printf("peak %6.1f dBFS   true peak %6.1f dBTP   rms %6.1f dBFS   dc %+.5f\n",
                db(total_.peak()), lu.true_peak, db(total_.rms()), total_.dc());
    std::printf("loudness %6.1f LUFS integrated   range %4.1f LU   brightness %5.0f Hz\n",
                lu.integrated, lu.range, total_.bright(o.rate));
    double at = o.start_sec;
    for (const Level& w : windows_) {
      const double rms = db(w.rms());
      const int fill = static_cast<int>(std::clamp((rms + 60.0) / 60.0, 0.0, 1.0) * 20.0);
      std::printf("%7.1fs  rms %6.1f  peak %6.1f  lufs %6.1f  bright %5.0f  |%s|\n",
                  at, rms, db(w.peak()), w.lufs,
                  w.bright(o.rate), meter(fill).c_str());
      at += static_cast<double>(w.frames()) / o.rate;
    }
  }

 private:
  // A control signal as numbers, a table per channel.
  void print_values(const RenderOpts& o) const {
    for (size_t c = 0; c < channels_; ++c) {
      const ms::io::Window& all = total_.ch[c];
      std::printf("min %9.4f   max %9.4f   mean %9.4f%s\n", all.min, all.max, all.mean(),
                  c ? "   (right)" : "");
      double at = o.start_sec;
      for (const Level& level : windows_) {
        const ms::io::Window& w = level.ch[c];
        std::printf("%7.1fs  start %9.4f  end %9.4f  min %9.4f  max %9.4f  mean %9.4f\n",
                    at, w.start, w.last, w.min, w.max, w.mean());
        at += static_cast<double>(w.n) / o.rate;
      }
    }
  }
  bool failed() const {
    std::fprintf(stderr, "error: cannot write '%s': %s\n", path_.c_str(), std::strerror(errno));
    return false;
  }

  std::string path_, temp_;
  size_t channels_;
  bool stats_, control_;
  std::vector<float> samples_;
  std::FILE* file_ = nullptr;
  int bits_ = 32, rate_ = 48000;
  float peak_ = 0.0f;
  uint32_t seed_ = 0x9E3779B9u;
  std::unique_ptr<ms::io::LoudnessMeter> programme_, segment_;
  Level total_, window_;
  std::vector<Level> windows_;
};

bool render_blocks(ms::engine::Engine& engine, const RenderOpts& o, size_t frames, size_t win,
                   std::deque<RenderFile>& files, MidiFeed& midi, size_t skip,
                   ms::engine::Runaway& watch) {
  std::array<float, ms::dsp::kMaxChannels> frame{};
  std::array<float*, ms::dsp::kMaxChannels> out{};
  for (size_t c = 0; c < out.size(); ++c) out[c] = &frame[c];
  for (size_t start = 0; start < frames;) {
    midi.deliver(engine, skip + start);
    const size_t n = midi.span(skip + start, std::min({kRenderBlock, frames - start, win - start % win}));
    for (size_t i = 0; i < n; ++i) {
      watch.process(engine, out.data(), engine.channels(), 1);
      files.front().sample(i, frame.data());
      for (size_t t = 0; t < o.taps.size(); ++t) {
        const auto& nodes = o.taps[t].nodes;
        files[t + 1].sample(i, std::array{engine.output_value(static_cast<size_t>(nodes.front()), 0),
                                          engine.output_value(static_cast<size_t>(nodes.back()), 0)}.data());
      }
    }
    start += n;
    for (auto& f : files)
      if (!f.flush(n, start == frames || start % win == 0)) return false;
  }
  return true;
}

// Every audio tap's loudness beside the mix's, a line per window.
void print_balance(const RenderOpts& o, const std::deque<RenderFile>& files, size_t frames, size_t win) {
  std::printf("\nLUFS per window\n%9s", "mix");
  for (const auto& t : o.taps) std::printf(t.control ? "" : " %9.9s", t.name.c_str());
  for (size_t i = 0; i * win < frames; ++i) {
    std::printf("\n");
    for (const RenderFile& f : files)
      if (!f.control()) std::printf("%9.1f ", f.window_lufs(i));
    std::printf(" %.1fs", o.start_sec + static_cast<double>(i * win) / o.rate);
  }
  std::printf("\n");
}

bool render_files(ms::engine::Engine& engine, const RenderOpts& o, size_t frames, size_t win,
                  MidiFeed& midi, size_t skip, ms::engine::Runaway& watch) {
  std::deque<RenderFile> files;
  const bool balance = std::count_if(o.taps.begin(), o.taps.end(), [](const auto& t) { return !t.control; }) > 1;
  files.emplace_back(o.out_path, engine.channels(), o.stats || balance);
  for (const auto& t : o.taps) {
    auto path = std::filesystem::path(o.out_path).replace_extension("." + t.name + ".wav");
    files.emplace_back(path.string(), t.nodes.size(), true, t.control);
  }
  for (auto& f : files)
    if (!f.open(frames, static_cast<int>(o.rate), o.bits)) return false;

  if (!render_blocks(engine, o, frames, win, files, midi, skip, watch)) return false;
  for (auto& f : files)
    if (!f.publish()) return false;
  std::printf("rendered %.1fs", o.seconds);
  if (o.start_sec > 0.0) std::printf(" from %.1fs", o.start_sec);
  if (engine.channels() > 2) std::printf(", %zu channels", engine.channels());
  std::printf(" -> %s\n", o.out_path.c_str());
  files.front().print_stats(o);
  for (size_t t = 0; t < o.taps.size(); ++t) {
    const auto& tap = o.taps[t];
    std::printf("\ntap %s = %s (%s%s) -> %s\n", tap.name.c_str(), tap.endpoint.c_str(),
                tap.stereo ? "stereo" : "mono", tap.control ? ", values" : "", files[t + 1].path());
    files[t + 1].print_stats(o);
  }
  if (balance) print_balance(o, files, frames, win);
  return true;
}

// What is wrong with -d, --start, --tail and --stats, or "".
std::string bad_length(const RenderOpts& o) {
  // Negated so a NaN (an unparsable duration) fails too.
  if (o.span < 0 && !(o.seconds > 0.0)) return "-d needs a positive duration (90, 90s, 500ms, 2m), song or loop";
  if (!(o.start_sec >= 0.0 && o.tail >= 0.0)) return "--start and --tail need a duration >= 0 (90, 90s, 500ms, 2m)";
  if (!(o.stats_window > 0.0)) return "--stats takes a positive window (90, 90s, 500ms, 2m), or none";
  if (o.span == kLoop && o.start_sec + o.tail > 0.0)
    return "-d loop writes exactly one pass; it takes no --start or --tail";
  return "";
}

// Refuses an output that would replace the patch, or any other patch source or
// the --midi file, with audio; "" if -o is fine.
std::string bad_output(const std::string& patch, const RenderOpts& o) {
  const std::string ext = std::filesystem::path(o.out_path).extension().string();
  std::error_code ec;
  if (ext == ".patch" || ext == ".sub" || ext == ".trk" || std::filesystem::equivalent(o.out_path, patch, ec) ||
      std::filesystem::equivalent(o.out_path, o.midi_path, ec))
    return "-o '" + o.out_path + "' would write audio over a source file; name a .wav";
  return "";
}

// Sets the start and length of -d song and -d loop from the patch's trackers.
// "" on success, else what is wrong.
std::string resolve_span(const std::string& patch, RenderOpts& o, const ms::graph::Graph& g, MidiFeed midi) {
  if (o.span < 0) return "";
  const bool loop = o.span == kLoop;
  const auto songs = ms::engine::measure_songs(g, loop ? 2 : 1, [&](ms::engine::Engine& e, size_t at, size_t n) {
    midi.deliver(e, at);
    return midi.span(at, n);
  });
  const ms::engine::Span span = ms::engine::render_span(songs, loop, o.rate);
  for (const auto& w : span.warnings) std::fprintf(stderr, "%s: warning: %s\n", patch.c_str(), w.c_str());
  if (span.end <= span.start)
    return loop ? "-d loop: no tracker in the patch loops (its order needs a '|:')"
                : "-d song: no tracker in the patch has a length";
  o.start_sec = std::max(span.start, std::round(o.start_sec * o.rate) / o.rate);  // a whole frame, so the end is one
  o.seconds = span.end - o.start_sec;
  return o.seconds > 0.0 ? "" : "--start is past the end of the song";
}

int cmd_render(const std::string& patch, int argc, char** argv) {
  RenderOpts o;
  if (!parse_render(argc, argv, o)) return see_help("render");
  for (const std::string& bad : {bad_length(o), ms::graph::check_taps(o.taps), bad_output(patch, o)})
    if (!bad.empty()) { std::fprintf(stderr, "error: %s\n", bad.c_str()); return 2; }

  std::string src;
  ms::graph::PatchBuild b;
  if (!build(patch, o.rate, o.seed, src, b)) return 1;
  const std::string tap_err = ms::graph::add_taps(b, src, patch, o.rate, o.taps);
  if (!tap_err.empty()) { std::fprintf(stderr, "error: %s\n", tap_err.c_str()); return 1; }
  ms::engine::Engine engine(take_graph(patch, b));
  MidiFeed midi;
  midi.rate = o.rate;
  if (!o.midi_path.empty()) {
    std::string err;
    midi.events = ms::io::read_smf(o.midi_path, err);
    if (!err.empty()) { std::fprintf(stderr, "error: --midi %s\n", err.c_str()); return 1; }
  }

  ms::rt::flush_denormals_on_this_thread();
  const std::string span_err = resolve_span(patch, o, engine.graph(), midi);
  if (!span_err.empty()) { std::fprintf(stderr, "error: %s\n", span_err.c_str()); return 1; }
  o.seconds += o.tail;
  const double count = std::round(o.seconds * o.rate);
  if (!(count >= 1 && count <= (UINT32_MAX - 60u) / (4.0 * static_cast<double>(engine.channels())))) {
    std::fputs("error: duration must fit at least one frame and a RIFF WAV (4 GB)\n", stderr);
    return 2;
  }
  if (!(o.start_sec * o.rate < static_cast<double>(std::numeric_limits<size_t>::max()) - count)) {
    std::fputs("error: --start exceeds the supported frame range\n", stderr);
    return 2;
  }
  const size_t frames = static_cast<size_t>(count);
  const size_t win = static_cast<size_t>(std::clamp(o.stats_window * o.rate, 1.0, count));
  const size_t skip = static_cast<size_t>(std::llround(o.start_sec * o.rate));
  ms::engine::Runaway watch;
  skip_frames(engine, skip, midi, watch);
  const bool rendered = render_files(engine, o, frames, win, midi, skip, watch);
  if (!watch.message().empty()) std::fprintf(stderr, "%s: warning: %s\n", patch.c_str(), watch.message().c_str());
  return !(engine.finish() && rendered);
}

// ---- play -------------------------------------------------------------------
#ifdef RATSNEST_PIPEWIRE

std::atomic<bool> g_stop{false};
void on_stop(int) { g_stop.store(true); }

void render_trampoline(void* user, float* const* out, size_t channels, size_t frames, uint64_t now_ns) {
  static_cast<ms::engine::RtRunner*>(user)->render(out, channels, frames, now_ns);
}

void print_status(ms::engine::RtRunner& run,
                  const ms::engine::PipewireOut& pw,
                  bool watching, bool available) {
  std::string line = "\r";
  if (pw.channels() == 2) {
    auto bar = [](float v) {
      return meter(static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 20.0f));
    };
    line += "  L |" + bar(run.peak(0)) + "|  R |" + bar(run.peak(1)) + "|";
  } else {  // no room for that many meters: dBFS
    for (size_t c = 0; c < pw.channels(); ++c)
      line += " " + std::to_string(std::max(-99L, std::lround(db(static_cast<double>(run.peak(c))))));
    line += " dB";
  }
  line += "  xruns " + std::to_string(pw.xruns());
  if (watching) {
    float v = 0.0f, last = 0.0f;
    bool got = false;
    while (run.try_watch_value(v)) { last = v; got = true; }
    if (!available) line += "  watch=unavailable";
    else if (got) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "  watch=% .3f", static_cast<double>(last));
      line += buf;
    }
  }
  if (isatty(fileno(stderr))) line += "\033[K";
  std::fputs(line.c_str(), stderr);
  std::fflush(stderr);
}

// Sleeps up to `ms` in short slices so Ctrl-C is honored promptly. Returns
// false when interrupted.
bool sleep_unless_stopped(int ms) {
  for (int waited_ms = 0; waited_ms < ms && !g_stop.load(); waited_ms += 100)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  return !g_stop.load();
}

// Hot-reload: watches the patch and every sub file it pulled in, reloading
// through the controller on save. The watched set follows the latest good
// load's file list.
class HotReload {
 public:
  HotReload(std::string patch, std::vector<std::string> files)
      : patch_(std::move(patch)), watch_(patch_) {
    watch_.set(std::move(files));
    if (!watch_.ok())
      std::fprintf(stderr, "warning: cannot watch '%s'; hot-reload disabled\n",
                   patch_.c_str());
  }

  // Waits ~100 ms for a save, then reloads if one arrived. With no new save,
  // applies an edit held back while an earlier reload was crossfading.
  void poll(ms::engine::Controller& ctl) {
    if (watch_.poll_changed(100)) reload(ctl);
    else if (auto res = ctl.apply_pending()) finish(*res);
  }

 private:
  void reload(ms::engine::Controller& ctl) {
    std::string src;
    if (!ms::graph::read_text_file(patch_, src)) {
      std::fprintf(stderr, "\nerror: cannot re-read '%s'\n", patch_.c_str());
      return;
    }
    finish(ctl.load(src, patch_));
  }

  void finish(const ms::engine::Controller::LoadResult& res) {
    watch_.set(res.files, /*keep=*/!res.ok || res.deferred);
    if (res.deferred) {
      std::fputs("\nqueued (previous reload still crossfading)\n", stderr);
      return;
    }
    if (!res.ok) {
      std::fputs("\n", stderr);
      report(patch_, res.errors);
      return;
    }
    std::fprintf(stderr, "\nreloaded (%s)\n", res.topology ? "topology" : "params");
    report(patch_, res.warnings, "warning");
  }

  std::string patch_;
  ms::io::WatchList watch_;
};

// Spec 7.5: PipeWire disconnects never kill the session. The output stream is
// recreated with a 2s backoff; the graph keeps its state and resumes.
class AudioOut {
 public:
  AudioOut(ms::engine::RtRunner& runner, const char* latency, double rate, size_t channels)
      : runner_(runner), latency_(latency), rate_(rate), channels_(channels) {
    open();
  }
  const ms::engine::PipewireOut& pw() const { return *pw_; }

  enum class Health { Ok, Reopened, Interrupted };  // Interrupted: by Ctrl-C
  Health supervise() {
    const std::string reason = failure();
    if (reason.empty()) return Health::Ok;
    std::fprintf(stderr, "\nwarning: PipeWire: %s -- reconnecting...\n", reason.c_str());
    pw_.reset();
    if (!sleep_unless_stopped(2000)) return Health::Interrupted;
    open();
    return Health::Reopened;
  }

  // A reload may play more or fewer channels: the stream is opened again.
  void set_channels(size_t channels) {
    if (channels == channels_) return;
    channels_ = channels;
    std::fprintf(stderr, "\nnow playing %zu channels\n", channels);
    pw_.reset();
    open();
  }

  void warn_rate_mismatch() {
    const uint32_t seen = pw_->observed_rate();
    if (warned_rate_ || seen == 0 || seen == static_cast<uint32_t>(rate_)) return;
    std::fprintf(stderr,
        "\nwarning: PipeWire runs at %u Hz but the patch was compiled for"
        " %g Hz; restart with --rate %u\n",
        seen, rate_, seen);
    warned_rate_ = true;
  }

 private:
  void open() {
    pw_ = std::make_unique<ms::engine::PipewireOut>(
        "ratsnest", &render_trampoline, &runner_, latency_,
        static_cast<uint32_t>(rate_), channels_);
    prev_ok_ = false;
    down_since_set_ = false;
  }

  // Deviation (owner-approved, see task-9 context): PW_STREAM_STATE_UNCONNECTED
  // does not surface through pw->error() -- it's a silent disconnect. Track
  // "was ok, now isn't" so a >2s silent outage also triggers the reconnect,
  // not just an explicit error() string. Returns "" while healthy.
  std::string failure() {
    if (pw_->ok()) {
      prev_ok_ = true;
      down_since_set_ = false;
    } else if (prev_ok_ && !down_since_set_) {
      down_since_ = std::chrono::steady_clock::now();
      down_since_set_ = true;
    }
    const std::string err = pw_->error();
    if (!err.empty()) return err;
    const bool silent_disconnect =
        down_since_set_ &&
        std::chrono::steady_clock::now() - down_since_ > std::chrono::seconds(2);
    return silent_disconnect ? "disconnected" : "";
  }

  ms::engine::RtRunner& runner_;
  const char* latency_;
  double rate_;
  size_t channels_;
  std::unique_ptr<ms::engine::PipewireOut> pw_;
  bool prev_ok_ = false;
  bool down_since_set_ = false;
  std::chrono::steady_clock::time_point down_since_{};
  bool warned_rate_ = false;
};

// A MIDI or capture input. It lives through every hot-reload, so its port and
// any patchbay link to it do too, and is opened again only after it dropped or
// PipeWire itself went away. A refused port is not fatal: play goes on without.
template <class In>
class Input {
 public:
  explicit Input(std::function<std::unique_ptr<In>()> open)
      : open_(std::move(open)), in_(open_()) {}
  std::string error() const { return in_->error(); }

  // `reopen_on_failure` arms one reopen; so does having been connected. One is
  // enough: it waits for `server_up`, and a success arms the next.
  void reopen_on_failure() { armed_ = true; }
  void tend(bool server_up) {
    if (in_->ok()) armed_ = true;
    else if (armed_ && server_up) {
      armed_ = false;
      in_.reset();
      in_ = open_();
    }
  }

 private:
  std::function<std::unique_ptr<In>()> open_;
  std::unique_ptr<In> in_;
  bool armed_ = false;
};

void warn_unavailable(const std::string& err, const char* what, const char* effect) {
  if (!err.empty())
    std::fprintf(stderr, "warning: %s unavailable (%s); %s\n", what, err.c_str(), effect);
}

struct PlayOpts {
  const char* latency = nullptr;
  const char* watch = nullptr;
  double rate = 48000.0;
  int seed = 0;
};

// --latency: frames/rate, as PipeWire reads it. PipeWire ignores anything else
// without a word.
bool latency_option(const char* s, const char*& latency) {
  unsigned frames = 0, rate = 0;
  int end = 0;
  latency = s;
  if (std::isdigit(static_cast<unsigned char>(*s)) && std::sscanf(s, "%u/%u%n", &frames, &rate, &end) == 2 &&
      s[end] == '\0' && frames > 0 && rate > 0)
    return true;
  std::fprintf(stderr, "error: --latency needs frames/rate, such as 256/48000, not '%s'\n", s);
  return false;
}

bool parse_play(int argc, char** argv, PlayOpts& o) {
  bool ok = true;
  for (int i = 3; i < argc && ok; ++i) {
    if (shared_option(argc, argv, i, o.rate, o.seed, ok)) continue;
    else if (const char* v = option(argc, argv, i, "--latency")) { if (!latency_option(v, o.latency)) return false; }
    else if (const char* v = option(argc, argv, i, "--watch")) o.watch = v;
    else return bad_option("play", argv[i]);
  }
  return ok;
}

int cmd_play(const std::string& patch, int argc, char** argv) {
  PlayOpts o;
  if (!parse_play(argc, argv, o)) return see_help("play");
  std::string src;
  if (!read_patch(patch, src)) return 1;

  ms::engine::RtRunner runner(o.rate);
  ms::engine::Controller ctl(runner, o.rate, o.seed);

  auto first = ctl.load(src, patch);
  if (!first.ok) {
    report(patch, first.errors);
    return 1;
  }
  report(patch, first.warnings, "warning");
  warn_silent(patch, *ctl.graph());
  if (o.watch != nullptr && !ctl.set_watch(o.watch)) {
    std::vector<std::string> names;
    for (const auto& n : ctl.graph()->nodes) names.push_back(n.name);
    std::fprintf(stderr, "error: cannot watch '%s': unknown module or port%s\n", o.watch,
                 ms::dsl::did_you_mean(o.watch, names).c_str());
    return 1;
  }

  AudioOut out(runner, o.latency, o.rate, ms::graph::channel_count(*ctl.graph()));

  // error() is only ever set by a definite failure (port/filter refused at
  // connect time, or a later ERROR state); unlike ok() it does not race the
  // async PipeWire connection handshake, so it is safe to check once, right
  // here, without waiting.
  Input<ms::engine::MidiIn> midi_in(
      [&] { return std::make_unique<ms::engine::MidiIn>("ratsnest-midi", runner); });
  warn_unavailable(midi_in.error(), "MIDI input", "continuing audio-only");

  Input<ms::engine::AudioIn> audio_in([&] {
    return std::make_unique<ms::engine::AudioIn>("ratsnest-capture", runner,
                                                 static_cast<uint32_t>(o.rate));
  });
  warn_unavailable(audio_in.error(), "audio capture", "extin will be silent");

  HotReload reload(patch, first.files);
  // kill and logout end the session as Ctrl-C does, so `rec` takes are written.
  for (const int sig : {SIGINT, SIGTERM, SIGHUP}) std::signal(sig, &on_stop);
  std::fprintf(stderr, "playing %s  (edit + save to hot-reload, Ctrl-C to quit)\n",
               patch.c_str());

  while (!g_stop.load()) {
    reload.poll(ctl);
    ctl.drain_retired();
    out.set_channels(ms::graph::channel_count(*ctl.graph()));
    print_status(runner, out.pw(), o.watch != nullptr, ctl.watch_available());
    const AudioOut::Health health = out.supervise();
    if (health == AudioOut::Health::Interrupted) break;
    if (health == AudioOut::Health::Reopened) {
      midi_in.reopen_on_failure();
      audio_in.reopen_on_failure();
    }
    midi_in.tend(out.pw().ok());
    audio_in.tend(out.pw().ok());
    out.warn_rate_mismatch();
  }
  std::fputs("\n", stderr);
  return 0;
}
#else
int cmd_play(const std::string&, int, char**) {
  std::fputs("error: this ratsnest was built without PipeWire (RATSNEST_PIPEWIRE=OFF);"
             " use render\n", stderr);
  return 2;
}
#endif

int run(const std::string& cmd, int argc, char** argv) {
  if (cmd == "describe") return cmd_describe(argc, argv);
  if (cmd == "plugins") return cmd_plugins(argc, argv);
  if (argc < 3 || argv[2][0] == '-') {
    if (argc < 3) std::fprintf(stderr, "error: %s needs a patch\n", cmd.c_str());
    else std::fprintf(stderr, "error: %s takes its patch first, before any option, not '%s'\n", cmd.c_str(), argv[2]);
    return see_help(cmd.c_str());
  }
  const std::string patch = argv[2];
  if (cmd == "check") return cmd_check(patch, argc, argv);
  if (cmd == "render") return cmd_render(patch, argc, argv);
  return cmd_play(patch, argc, argv);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return std::fputs(kUsage, stderr), 2;
  const std::string cmd = argv[1];
  if (is_help(argv[1]) || cmd == "help") return std::fputs(kUsage, stdout), 0;
  if (std::ranges::count(kCommands, cmd) == 0) {
    std::fprintf(stderr, "error: unknown command '%s'%s\n'ratsnest --help' lists them\n", argv[1],
                 ms::dsl::did_you_mean(cmd, kCommands, " (commands: " + ms::dsl::join(kCommands) + ")").c_str());
    return 2;
  }
  const std::string part = usage_of(cmd);
  if (!part.empty() && std::any_of(argv + 2, argv + argc, is_help)) return std::fputs(part.c_str(), stdout), 0;
  return run(cmd, argc, argv);
}
