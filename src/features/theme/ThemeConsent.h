#pragma once
#include <cstring>
#include <string>
namespace smalltv {
// The theme IDs the user has allowed to send the device location (a data source with
// `"location": true`), kept in RAM for the fetch to ask. The index of the installed themes
// (ThemeCatalog.h) is its memory across a reboot. IDs are kept apart by a space, which no theme ID
// holds (validId). An empty set, the usual one, holds no heap.
class LocationConsent {
 public:
  bool allowed(const char* id) const { return find(id) != std::string::npos; }
  // An ID that is empty or has a space is never stored (it cannot be an installed ID).
  void set(const char* id, bool on) {
    const size_t n = id ? strlen(id) : 0;
    if (!n || strchr(id, ' ')) return;
    const size_t at = find(id);
    if (on && at == std::string::npos) {
      if (!ids_.empty()) ids_ += ' ';
      ids_ += id;
    } else if (!on && at != std::string::npos) {
      // The ID and one space: the one before it, else the one after it (none, for the only ID).
      size_t from = at, to = at + n;
      if (at) --from;
      else if (to < ids_.size()) ++to;
      memmove(&ids_[from], &ids_[0] + to, ids_.size() - to + 1);   // with the end 0, so &ids_[size] is fine
      ids_.resize(ids_.size() - (to - from));
    }
  }
  void reset() { std::string().swap(ids_); }
  const std::string& ids() const { return ids_; }
 private:
  // Where the ID is in the set, npos if it is not (an empty ID never is).
  size_t find(const char* id) const {
    const size_t n = id ? strlen(id) : 0;
    if (!n) return std::string::npos;
    for (size_t at = 0; (at = ids_.find(id, at)) != std::string::npos; at += n) {
      if ((at == 0 || ids_[at - 1] == ' ') && (at + n == ids_.size() || ids_[at + n] == ' ')) return at;
    }
    return std::string::npos;
  }
  std::string ids_;
};
}
