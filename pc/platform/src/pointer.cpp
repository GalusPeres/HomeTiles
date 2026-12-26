#include "ht_output.h"

void HtPointer::set(int x, int y, bool down) {
  std::lock_guard<std::mutex> lock(mutex_);
  const State next{x, y, down};
  // The last two waiting states decide: a move replaces a move, but never the
  // press or release before it.
  if (waiting_.size() >= 2 && waiting_.back().down == down && waiting_[waiting_.size() - 2].down == down) {
    waiting_.back() = next;
  } else if (waiting_.size() == 1 && waiting_.back().down == down && shown_.down == down) {
    waiting_.back() = next;
  } else {
    waiting_.push_back(next);
  }
  // A UI that does not poll (asleep) keeps only the newest events.
  while (waiting_.size() > 32) waiting_.pop_front();
}

bool HtPointer::read(int& x, int& y) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!waiting_.empty()) { shown_ = waiting_.front(); waiting_.pop_front(); }
  x = shown_.x;
  y = shown_.y;
  return shown_.down;
}
