#include "value_op.h"

#include <memory>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/dynamic_message.h>
#include <google/protobuf/util/json_util.h>

namespace value_op {
namespace {

namespace pb = google::protobuf;

Result<pb::Any> packRecordAs(const pb::Value &record, const pb::Any &any) {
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
  if (!any.UnpackTo(message.get())) {
    return std::unexpected(Error::kInvalidStructOp);
  }

  message->Clear();
  std::string json;
  pb::Any result;
  result.set_type_url(any.type_url());
  if (!pb::json::MessageToJsonString(record.struct_value(), &json).ok() ||
      !pb::json::JsonStringToMessage(json, message.get()).ok() ||
      !message->SerializeToString(result.mutable_value())) {
    return std::unexpected(Error::kInvalidStructOp);
  }
  return result;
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
  auto record = packRecordAs(lhs, rhs);
  return record ? addRecords(*record, rhs) : ranges::yield(std::unexpected(record.error()));
}

Stream addRecords(const pb::Any &lhs, const pb::Value &rhs) {
  if (!rhs.has_struct_value()) {
    return ranges::yield(std::unexpected(Error::kInvalidOp));
  }
  auto record = packRecordAs(rhs, lhs);
  return record ? addRecords(lhs, *record) : ranges::yield(std::unexpected(record.error()));
}

}  // namespace value_op
