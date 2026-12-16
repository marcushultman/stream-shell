#include "operand_op.h"

#include "to_stream.h"

namespace operand_op {
namespace {

struct CyclingInput {
  explicit CyclingInput(Stream source) : stream(std::move(source)), cursor(ranges::begin(stream)) {}

  bool finished() { return cursor == ranges::end(stream); }

  void advance() {
    if (!finished()) {
      ++cursor;
    }
  }

  Result<Value> read(bool other_finished) {
    if (finished()) {
      auto value = prefix[replay];
      replay = (replay + 1) % prefix.size();
      return value;
    }

    auto value = *cursor;
    if (!other_finished) {
      prefix.push_back(value);
    } else if (!prefix.empty()) {
      // Only the shorter input needs to be replayed.
      std::vector<Result<Value>>().swap(prefix);
    }
    return value;
  }

  Stream stream;
  ranges::iterator_t<Stream> cursor;
  std::vector<Result<Value>> prefix;
  std::size_t replay = 0;
};

struct CyclingPairs {
  CyclingPairs(Stream lhs, Stream rhs) : left(std::move(lhs)), right(std::move(rhs)) {}

  CyclingInput left;
  CyclingInput right;
  bool started = false;

  std::optional<ValuePair> next() {
    if (started) {
      left.advance();
      right.advance();
    } else {
      started = true;
      if (left.finished() || right.finished()) {
        return std::nullopt;
      }
    }

    const bool left_finished = left.finished();
    const bool right_finished = right.finished();
    if (left_finished && right_finished) {
      return std::nullopt;
    }
    return ValuePair(left.read(right_finished), right.read(left_finished));
  }
};

}  // namespace

ranges::any_view<ValuePair> zipRepeating(Stream lhs, Stream rhs) {
  return ranges::yield(0) |
         ranges::views::for_each([lhs = std::move(lhs), rhs = std::move(rhs)](int) {
           auto pairs = std::make_shared<CyclingPairs>(lhs, rhs);
           return ranges::views::generate([pairs] { return pairs->next(); }) |
                  ranges::views::take_while([](const auto &pair) { return pair.has_value(); }) |
                  ranges::views::transform([](const auto &pair) { return *pair; });
         });
}

bool BinaryContext::sharesStream(const StreamRef &lhs, const StreamRef &rhs) const {
  return lhs == rhs && !lhs_scope.env_overrides.contains(lhs.name) &&
         !rhs_scope.env_overrides.contains(rhs.name);
}

Stream resolveStream(const Env &env, const Scope &scope, const StreamRef &ref) {
  return ranges::yield(ref) | ranges::views::for_each(ToStream(env, Scope(scope)));
}

}  // namespace operand_op
