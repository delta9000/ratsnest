#include "io/watcher.h"

#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <filesystem>

namespace ms::io {

namespace {
constexpr auto kDebounce = std::chrono::milliseconds(50);
constexpr uint32_t kDirMask = IN_CLOSE_WRITE | IN_MOVED_TO;
}  // namespace

PatchWatcher::PatchWatcher(const std::string& patch_path)
    : PatchWatcher(std::vector<std::string>{patch_path}) {}

PatchWatcher::PatchWatcher(const std::vector<std::string>& paths) {
  fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  for (const auto& path : paths) {
    std::filesystem::path p(path);
    const std::string dir = p.has_parent_path() ? p.parent_path().string() : ".";
    const std::string base = p.filename().string();
    DirWatch* w = nullptr;
    for (auto& existing : watches_)
      if (existing.dir == dir) w = &existing;
    if (!w) {
      watches_.push_back({-1, dir, {}});
      w = &watches_.back();
    }
    w->bases.insert(base);
  }
  if (fd_ >= 0)
    for (auto& w : watches_) w.wd = inotify_add_watch(fd_, w.dir.c_str(), kDirMask);
}

PatchWatcher::~PatchWatcher() {
  if (fd_ >= 0) close(fd_);
}

bool PatchWatcher::ok() const {
  return fd_ >= 0 && !watches_.empty() &&
         std::all_of(watches_.begin(), watches_.end(),
                     [](const DirWatch& w) { return w.wd >= 0; });
}

// Re-adding a watched folder returns the same id, so a new id means the path
// now names another folder: follow it, and treat its files as saved.
void PatchWatcher::rearm() {
  for (auto& w : watches_) {
    const int wd = inotify_add_watch(fd_, w.dir.c_str(), kDirMask);
    if (wd == w.wd) continue;
    if (w.wd >= 0) inotify_rm_watch(fd_, w.wd);
    w.wd = wd;
    std::error_code ec;
    if (wd < 0 || std::none_of(w.bases.begin(), w.bases.end(), [&](const std::string& b) {
          return std::filesystem::exists(std::filesystem::path(w.dir) / b, ec);
        }))
      continue;
    pending_ = true;
    deadline_ = std::chrono::steady_clock::now() + kDebounce;
  }
}

void PatchWatcher::drain() {
  alignas(inotify_event) char buf[sizeof(inotify_event) + NAME_MAX + 1];
  ssize_t n = 0;
  while ((n = read(fd_, buf, sizeof(buf))) > 0) {
    for (char* ptr = buf; ptr < buf + n;) {
      const auto* ev = reinterpret_cast<const inotify_event*>(ptr);
      // Two spellings of one folder (`./p`, `p`) share a watch id: check all.
      for (const auto& w : watches_) {
        if (ev->wd != w.wd || !(ev->mask & kDirMask) || ev->len == 0 ||
            !w.bases.count(ev->name))
          continue;
        pending_ = true;
        deadline_ = std::chrono::steady_clock::now() + kDebounce;
      }
      ptr += sizeof(inotify_event) + ev->len;
    }
  }
}

// Reports a pending change once its debounce window has passed.
bool PatchWatcher::settled() {
  if (!pending_ || std::chrono::steady_clock::now() < deadline_) return false;
  pending_ = false;
  return true;
}

bool PatchWatcher::poll_changed(int timeout_ms) {
  if (fd_ < 0) {
    poll(nullptr, 0, timeout_ms);  // no inotify: keep the caller's cadence
    return false;
  }

  rearm();
  drain();
  if (settled()) return true;

  int wait_ms = timeout_ms;
  if (pending_) {
    const auto until = std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline_ - std::chrono::steady_clock::now()).count();
    wait_ms = static_cast<int>(std::min(static_cast<long>(wait_ms), std::max(0L, until)));
  }

  pollfd pfd{fd_, POLLIN, 0};
  if (poll(&pfd, 1, wait_ms) > 0 && (pfd.revents & POLLIN)) {
    drain();
  }
  return settled();
}

WatchList::WatchList(std::string patch) : patch_(std::move(patch)) { set({}); }

void WatchList::set(std::vector<std::string> files, bool keep) {
  files.push_back(patch_);
  if (keep) files.insert(files.end(), paths_.begin(), paths_.end());
  std::sort(files.begin(), files.end());
  files.erase(std::unique(files.begin(), files.end()), files.end());
  if (files == paths_) return;
  paths_ = std::move(files);
  watcher_ = std::make_unique<PatchWatcher>(paths_);
}

}  // namespace ms::io
