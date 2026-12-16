#pragma once

#include "operand.h"
#include "stream_parser.h"
#include "value_op.h"

inline bool isTruthy(const google::protobuf::BytesValue &bytes) {
  return ranges::any_of(bytes.value(), std::identity());
}
inline bool isTruthy(const google::protobuf::Value &value) {
  if (value.has_null_value()) {
    return false;
  } else if (value.has_number_value()) {
    return value.number_value() > 0;
  } else if (value.has_string_value()) {
    return !value.string_value().empty();
  } else if (value.has_bool_value()) {
    return value.bool_value();
  } else if (value.has_struct_value()) {
    return true;
  } else if (value.has_list_value()) {
    return !value.list_value().values().empty();
  }
  return false;
}
inline bool isTruthy(const google::protobuf::Any &value) {
  return true;
}
inline bool isTruthy(const Value &value) {
  return std::visit([](const auto &value) { return isTruthy(value); }, value);
}
inline bool isTruthy(Stream stream) {
  return ranges::all_of(stream, [](auto &&value) { return value && isTruthy(*value); });
}

template <typename T>
concept IsCondition = InVariant<variant_ext_t<Value, Stream>, T>;

struct TernaryConditional {
  auto operator()(const IsCondition auto &a, const auto &b, const auto &c) -> Operand {
    return isTruthy(a) ? Operand(b) : c;
  }
  Stream operator()(const auto &...) { return ranges::yield(std::unexpected(Error::kInvalidOp)); }
};

struct Assignment {
  Stream operator()(const google::protobuf::Value &lhs, const google::protobuf::Value &rhs) {
    if (!lhs.has_struct_value() || lhs.struct_value().fields().size() != 1) {
      return ranges::yield(std::unexpected(Error::kInvalidStructOp));
    }

    google::protobuf::Value result;
    (*result.mutable_struct_value()->mutable_fields())[lhs.struct_value().fields().begin()->first] =
        rhs;

    return ranges::yield(result);
  }
  Stream operator()(const auto &...) { return ranges::yield(std::unexpected(Error::kInvalidOp)); }
};

struct Iota {
  auto operator()(int64_t from) -> Stream { return ranges::views::iota(from) | toNumber; }
  auto operator()(int64_t from, int64_t to) -> Stream {
    return ranges::views::iota(from, to + 1) | toNumber;
  }

 private:
  static constexpr auto toNumber = ranges::views::transform([](auto i) {
    google::protobuf::Value value;
    value.set_number_value(i);
    return value;
  });
};

struct Background {
  auto operator()(const auto &) -> Stream {
    // todo: implement backgrounding
    return ranges::yield(std::unexpected(Error::kInvalidOp));
  }
};

struct Scope;

namespace operand_op {
using ValuePair = std::pair<Result<Value>, Result<Value>>;
ranges::any_view<ValuePair> zipRepeating(Stream lhs, Stream rhs);

struct BinaryContext {
  const Env &env;
  const Scope &lhs_scope;
  const Scope &rhs_scope;

  bool sharesStream(const StreamRef &lhs, const StreamRef &rhs) const;
};

Stream resolveStream(const Env &env, const Scope &scope, const StreamRef &ref);
}  // namespace operand_op

/** Applies value operations to operands and their stream elements. */
template <typename ValueT>
struct ValueTransform {
  ValueTransform(ValueT value_t, const operand_op::BinaryContext *context = nullptr)
      : _value_t(std::move(value_t)), _context(context) {}

  auto operator()(const IsValue auto &...v) -> Stream { return _value_t(v...); }
  auto operator()(const auto &...v) -> Stream { return eval(v...); }

 private:
  auto eval(const Stream &s) -> Stream {
    return Stream(s) | ranges::views::for_each([value_t = _value_t](const Result<Value> &result) {
             return result ? std::visit(value_t, *result) : ranges::yield(result);
           });
  }

  auto eval(const Result<Value> &lhs, const Result<Value> &rhs) -> Stream {
    return rhs ? lhs ? std::visit(_value_t, *lhs, *rhs) : ranges::yield(lhs) : ranges::yield(rhs);
  }
  auto eval(const Stream &lhs, const IsValue auto &rhs) -> Stream {
    return eval(lhs, Stream(ranges::yield(rhs)));
  }
  auto eval(const IsValue auto &lhs, const Stream &rhs) -> Stream {
    return eval(Stream(ranges::yield(lhs)), rhs);
  }
  auto eval(const Stream &lhs, const Stream &rhs) -> Stream {
    return operand_op::zipRepeating(lhs, rhs) |
           ranges::views::for_each([op = ValueTransform(_value_t)](const auto &results) mutable {
             const auto &[lhs, rhs] = results;
             return op.eval(lhs, rhs);
           });
  }
  auto eval(const StreamRef &lhs, const auto &rhs) -> Stream {
    if (!_context) {
      return ranges::yield(std::unexpected(Error::kInvalidOp));
    }
    return eval(operand_op::resolveStream(_context->env, _context->lhs_scope, lhs), rhs);
  }
  auto eval(const auto &lhs, const StreamRef &rhs) -> Stream {
    if (!_context) {
      return ranges::yield(std::unexpected(Error::kInvalidOp));
    }
    return eval(lhs, operand_op::resolveStream(_context->env, _context->rhs_scope, rhs));
  }
  auto eval(const StreamRef &lhs, const StreamRef &rhs) -> Stream {
    if (!_context) {
      return ranges::yield(std::unexpected(Error::kInvalidOp));
    }
    auto left = operand_op::resolveStream(_context->env, _context->lhs_scope, lhs);
    if (_context->sharesStream(lhs, rhs)) {
      // Both references can share one input cursor.
      return std::move(left) |
             ranges::views::for_each(
                 [op = ValueTransform(_value_t)](const Result<Value> &item) mutable {
                   return op.eval(item, item);
                 });
    }
    return eval(left, operand_op::resolveStream(_context->env, _context->rhs_scope, rhs));
  }
  auto eval(const auto &...) -> Stream { return ranges::yield(std::unexpected(Error::kInvalidOp)); }

  ValueT _value_t;
  const operand_op::BinaryContext *_context;
};

struct OperandOp {
  OperandOp(Token op) : op(op | ranges::to<std::string>) {}

  OperandOp(Token op, const Env &env, const Scope &lhs_scope, const Scope &rhs_scope)
      : op(op | ranges::to<std::string>), context(operand_op::BinaryContext{env, lhs_scope, rhs_scope}) {}

  auto operator()(const auto &v) const -> Stream {
    return ValueTransform([op = op](const auto &v) -> Stream {
      if (op == "+") return ValueOp<std::identity>()(v);
      if (op == "-") return ValueOp<std::negate<>>()(v);
      if (op == "!") return ValueOp<std::logical_not<>, bool>()(v);
      if (op == "..") return ValueOp<Iota>()(v);
      if (op == "&") return Background()(v);
      return ranges::yield(std::unexpected(Error::kInvalidOp));
    })(v);
  }
  auto operator()(const auto &...v) const -> Operand {
    if (op == ":") return TernaryConditional()(v...);
    return ValueTransform([op = op](const auto &...v) -> Stream {
      if (op == "=") return Assignment()(v...);
      if (op == "||") return ValueOp<std::logical_or<>, bool>()(v...);
      if (op == "&&") return ValueOp<std::logical_and<>, bool>()(v...);
      if (op == "==") return ValueOp<std::equal_to<>, bool>()(v...);
      if (op == "!=") return ValueOp<std::not_equal_to<>, bool>()(v...);
      if (op == "<") return ValueOp<std::less<>, bool>()(v...);
      if (op == "<=") return ValueOp<std::less_equal<>, bool>()(v...);
      if (op == ">") return ValueOp<std::greater<>, bool>()(v...);
      if (op == ">=") return ValueOp<std::greater_equal<>, bool>()(v...);
      if (op == "+") return ValueOp<std::plus<>>()(v...);
      if (op == "-") return ValueOp<std::minus<>>()(v...);
      if (op == "*") return ValueOp<std::multiplies<>>()(v...);
      if (op == "/") return ValueOp<std::divides<>>()(v...);
      if (op == "%") return ValueOp<std::modulus<>>()(v...);
      if (op == "..") return ValueOp<Iota>()(v...);
      return ranges::yield(std::unexpected(Error::kInvalidOp));
    }, context ? &*context : nullptr)(v...);
  }

 private:
  std::string op;
  std::optional<operand_op::BinaryContext> context;
};
