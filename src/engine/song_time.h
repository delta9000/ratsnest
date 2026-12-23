#pragma once
// How long a song lasts. A .trk has no tempo: its patch clocks it, so the
// clock's part of the patch is run offline and the trackers are timed. Never RT.
#include <functional>
#include <string>
#include <vector>
#include "engine/engine.h"
#include "graph/graph.h"

namespace ms::engine {

// One `tracker` node. Every time is in seconds from the start of the patch and
// falls on a sample: time * rate, rounded, is that sample. -1 is "never".
struct SongTime {
  std::string name;  // the node, `song` or `drums.song`
  std::string file;  // its `file`, as the patch spells it; empty for inline text
  int rows = 0;      // of the flattened song
  bool loops = false;
  double loop_start = -1.0;       // when the song first enters its loop, if it has one
  std::vector<double> ends;       // `end` rises: the song is over, or a wrap (`wraps` or more)
  std::vector<double> row_start;  // each song row's clock edge on the first pass
  std::string problem;            // why the run gave up, if it did
};

// Hands the engine what is due at frame `at` and returns how many of the next
// `n` frames can run before more is (render --midi).
using Feed = std::function<size_t(Engine&, size_t at, size_t n)>;

// Times every tracker in `g`, in schedule order, on fresh instances of the
// nodes upstream of the trackers, until each has ended or wrapped `wraps`
// times. One that sees no row for two minutes, or is still going after half an
// hour per wrap, gets a `problem` instead.
std::vector<SongTime> measure_songs(const graph::Graph& g, size_t wraps = 1,
                                    const Feed& feed = [](Engine&, size_t, size_t n) { return n; });

// The line `check` prints: `song: 3:42.500, 512 rows`.
std::string song_line(const SongTime& s);

// What `render -d song` writes (from zero until every song has ended or first
// wrapped) or `-d loop` (the second pass of the longest loop, so `songs` must
// be measured for two wraps). Empty, start == end, when no song has one.
struct Span {
  double start = 0.0, end = 0.0;
  std::vector<std::string> warnings;
};
Span render_span(const std::vector<SongTime>& songs, bool loop, double rate);

}  // namespace ms::engine
