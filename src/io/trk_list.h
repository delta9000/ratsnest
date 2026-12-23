#pragma once
// A flattened song as text to proofread: `ratsnest check song.trk [--notes]`.
#include <string>
#include <vector>
#include "io/trk.h"

namespace ms::io {

// One line per track: how many notes, their range, the longest.
std::string list_tracks(const TrkParse& p);

// One line per note, in song order, in the song's own notation, and one per
// value change or ramp that no note shows. `row_times`: when each song row
// starts, in seconds (-1: never); if given, each line begins with its time.
std::string list_notes(const TrkParse& p, const std::vector<double>& row_times = {});

}  // namespace ms::io
