#pragma once

#include <charconv>
#include <type_traits>
#include "stream-shell/operand.h"

inline auto lookupField(Value input, ranges::forward_range auto path) -> Stream {
  if (ranges::empty(path)) {
    return ranges::yield(input);
  }
  auto value = ranges::fold_left(
      path,
      std::get_if<google::protobuf::Value>(&input),
      [&](google::protobuf::Value *json, auto field_rng) -> google::protobuf::Value * {
        if (!json) {
          return nullptr;
        }
        auto field = field_rng | ranges::to<std::string>;
        if (json->has_struct_value()) {
          auto *fields = json->mutable_struct_value()->mutable_fields();
          if (auto it = fields->find(field); it != fields->end()) {
            return &it->second;
          }
        } else if (json->has_list_value()) {
          int index;
          auto [_, err] = std::from_chars(field.data(), field.data() + field.size(), index);
          if (err == std::errc() && index < json->list_value().values_size()) {
            return json->mutable_list_value()->mutable_values(index);
          }
        }
        return nullptr;
      });

  if (!value) {
    // Don't treat this as error - just omit this value
    return Stream();

  } else if (value->has_list_value()) {
    auto list = std::move(*value->mutable_list_value());
    return ranges::views::iota(0, list.values().size()) |
           ranges::views::transform([list = std::move(list)](auto i) { return list.values(i); });
  }
  return ranges::yield(std::move(*value));
}

inline Stream get(Value value, const google::protobuf::Struct &config) {
  if (auto it = config.fields().find("@");
      it == config.fields().end() || it->second.list_value().values().size() != 1) {
    return ranges::yield(std::unexpected(Error::kMissingOperand));

  } else if (auto &json = it->second.list_value().values(0); !json.has_string_value()) {
    return ranges::yield(std::unexpected(Error::kMissingOperand));

  } else {
    auto path = json.string_value() | ranges::views::split('.');
    return lookupField(std::move(value), path);
  }
}
