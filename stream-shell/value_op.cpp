#include "value_op.h"

#include <memory>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/dynamic_message.h>
#include <google/protobuf/util/json_util.h>

namespace value_op {
namespace {

namespace pb = google::protobuf;

Result<pb::Value> unpackRecord(const pb::Any &any) {
  std::string type;
  if (!pb::Any::ParseAnyTypeUrl(any.type_url(), &type)) {
    return std::unexpected(Error::kInvalidStructOp);
  }
  const auto *descriptor = pb::DescriptorPool::generated_pool()->FindMessageTypeByName(type);
  if (!descriptor) {
    return std::unexpected(Error::kInvalidStructOp);
  }

  pb::DynamicMessageFactory factory;
  std::unique_ptr<pb::Message> message(factory.GetPrototype(descriptor)->New());
  std::string json;
  pb::Value record;
  if (!any.UnpackTo(message.get()) || !pb::json::MessageToJsonString(*message, &json).ok() ||
      !pb::json::JsonStringToMessage(json, record.mutable_struct_value()).ok()) {
    return std::unexpected(Error::kInvalidStructOp);
  }
  return record;
}

}  // namespace

Stream addRecords(const pb::Value &lhs, const pb::Value &rhs) {
  pb::Value result = lhs;
  result.mutable_struct_value()->MergeFrom(rhs.struct_value());
  return ranges::yield(std::move(result));
}

Stream addRecords(const pb::Any &lhs, const pb::Any &rhs) {
  std::string lhs_type, rhs_type;
  if (!pb::Any::ParseAnyTypeUrl(lhs.type_url(), &lhs_type) ||
      !pb::Any::ParseAnyTypeUrl(rhs.type_url(), &rhs_type) || lhs_type.empty() ||
      lhs_type != rhs_type) {
    return ranges::yield(std::unexpected(Error::kInvalidStructOp));
  }
  pb::Any result = lhs;
  // Concatenating wire payloads implements protobuf merge semantics without a schema.
  result.mutable_value()->append_range(rhs.value());
  return ranges::yield(std::move(result));
}

Stream addRecords(const pb::Value &lhs, const pb::Any &rhs) {
  if (!lhs.has_struct_value()) {
    return ranges::yield(std::unexpected(Error::kInvalidOp));
  }
  auto record = unpackRecord(rhs);
  return record ? addRecords(lhs, *record) : ranges::yield(std::unexpected(record.error()));
}

Stream addRecords(const pb::Any &lhs, const pb::Value &rhs) {
  if (!rhs.has_struct_value()) {
    return ranges::yield(std::unexpected(Error::kInvalidOp));
  }
  auto record = unpackRecord(lhs);
  return record ? addRecords(*record, rhs) : ranges::yield(std::unexpected(record.error()));
}

}  // namespace value_op
