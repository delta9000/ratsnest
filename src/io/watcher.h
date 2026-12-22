#pragma once
#include <chrono>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace ms::io {

// Watches files through their folders. A folder that is moved away, deleted or
// replaced (a git checkout) is picked up again when its path comes back; ok()
// is false meanwhile, and poll_changed() still waits out its timeout.
class PatchWatcher {
 public:
  explicit PatchWatcher(const std::string& patch_path);
  explicit PatchWatcher(const std::vector<std::string>& paths);
  ~PatchWatcher();
  PatchWatcher(const PatchWatcher&) = delete;
  PatchWatcher& operator=(const PatchWatcher&) = delete;

  bool ok() const;
  bool poll_changed(int timeout_ms);

 private:
  struct DirWatch {
    int wd = -1;
    std::string dir;
    std::unordered_set<std::string> bases;
  };
  void rearm();
  void drain();
  bool settled();

  int fd_ = -1;
  std::vector<DirWatch> watches_;
  bool pending_ = false;
  std::chrono::steady_clock::time_point deadline_{};
};

// What a live session watches: the patch plus the files its last load named.
class WatchList {
 public:
  explicit WatchList(std::string patch);
  // `keep` holds on to the files already watched: until an edit takes, the
  // graph playing still comes from them, and the mistake may be in the new ones.
  void set(std::vector<std::string> files, bool keep = false);
  bool ok() const { return watcher_->ok(); }
  bool poll_changed(int timeout_ms) { return watcher_->poll_changed(timeout_ms); }

 private:
  std::vector<std::string> paths_;  // sorted
  std::string patch_;
  std::unique_ptr<PatchWatcher> watcher_;
};

}  // namespace ms::io
