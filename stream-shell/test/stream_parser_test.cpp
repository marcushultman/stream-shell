
#include "stream-shell/stream_parser.h"
#include <map>
#include <string>
#include <vector>
#include <boost/test/unit_test.hpp>
#include <google/protobuf/struct.pb.h>
#include <google/protobuf/util/json_util.h>
#include <google/protobuf/util/message_differencer.h>
#include <range/v3/all.hpp>
#include "stream-shell/operand_op.h"
#include "stream-shell/tokenize.h"
#include "test_env.h"

using namespace std::string_view_literals;

constexpr auto each = boost::test_tools::per_element();

namespace google::protobuf {

bool operator==(const IsValue auto &lhs, const IsValue auto &rhs) {
  return google::protobuf::util::MessageDifferencer::Equals(lhs, rhs);
}

auto &operator<<(std::ostream &os, const IsValue auto &value) {
  std::string str;
  BOOST_TEST(google::protobuf::util::MessageToJsonString(value, &str).ok());
  return os << str;
}

auto &operator<<(std::ostream &os, const ::Value &value) {
  return std::visit([&](auto &value) -> auto & { return os << value; }, value);
}

auto &operator<<(std::ostream &os, const Result<::Value> &value) {
  return value ? (os << *value) : (os << "Error " << int(value.error()));
}

}  // namespace google::protobuf

BOOST_AUTO_TEST_SUITE(stream_parser_test)

google::protobuf::Value makeValue(bool b) {
  google::protobuf::Value v;
  v.set_bool_value(b);
  return v;
}

google::protobuf::Value makeValue(int d) {
  google::protobuf::Value v;
  v.set_number_value(d);
  return v;
}

google::protobuf::Value makeValue(double d) {
  google::protobuf::Value v;
  v.set_number_value(d);
  return v;
}

google::protobuf::Value makeValue(std::string_view s) {
  google::protobuf::Value v;
  v.set_string_value(s);
  return v;
}

struct JSON {
  std::string str;
};
google::protobuf::Value makeValue(JSON json) {
  google::protobuf::Value v;
  BOOST_TEST(google::protobuf::json::JsonStringToMessage(json.str, v.mutable_struct_value()).ok());
  return v;
}

template <typename... Args>
std::vector<Value> makeValues(Args &&...args) {
  return {makeValue(std::forward<Args>(args))...};
}

TestEnv env;

auto parse(std::string_view input, Env &env) {
  auto stream = makeStreamParser(env)->parse(tokenize(input));
  return stream | ranges::to<std::vector<Result<Value>>>();
}

auto parse(std::string_view input) {
  return parse(input, env);
}

// Keep environment state local to each test, while preserving lazy stream definitions.
struct StreamEnv : TestEnv {
  std::map<StreamRef, EnvStream> streams;

  EnvStream getEnv(StreamRef ref) const override {
    auto it = streams.find(ref);
    return it == streams.end() ? EnvStream{} : it->second;
  }

  void setEnv(StreamRef ref, EnvStream stream) override {
    streams[std::move(ref)] = std::move(stream);
  }
};

BOOST_AUTO_TEST_CASE(empty) {
  BOOST_TEST(parse("").empty());
}

BOOST_AUTO_TEST_CASE(bools) {
  BOOST_TEST(parse("true") == makeValues(true), each);
  BOOST_TEST(parse("false || false") == makeValues(false), each);
  BOOST_TEST(parse("true && false") == makeValues(false), each);
  BOOST_TEST(parse("true && !false") == makeValues(true), each);
  BOOST_TEST(parse("true !false true || true") == makeValues(true, true, true), each);
}

BOOST_AUTO_TEST_CASE(numbers) {
  BOOST_TEST(parse("1 + 2") == makeValues(3), each);
  BOOST_TEST(parse("1.5 - 0.75") == makeValues(.75), each);
  BOOST_TEST(parse("10 % 3") == makeValues(1), each);
  BOOST_TEST(parse("1 2 3") == makeValues(1, 2, 3), each);
  BOOST_TEST(parse("1 2..4 5") == makeValues(1, 2, 3, 4, 5), each);
}

BOOST_AUTO_TEST_CASE(strings) {
  BOOST_TEST(parse("foo + bar") == makeValues("foobar"sv), each);
  BOOST_TEST(parse("'foo' + 'bar'") == makeValues("foobar"sv), each);
  BOOST_TEST(parse("\"foo\" + \"bar\"") == makeValues("foobar"sv), each);
  BOOST_TEST(parse("`foo` + `bar`") == makeValues("foobar"sv), each);
  BOOST_TEST(parse("f + 'o' + \"o\" + `bar`") == makeValues("foobar"sv), each);
  // todo: fix double negation
  // BOOST_TEST(parse("!!`foo` !`foo`") == makeValues(true, false), each);
  // todo: stop using json for string interpolation
  // BOOST_TEST(parse("FOO=(1..3) `foo $FOO`") == makeValues("foo 1 2 3"sv), each);
}

BOOST_AUTO_TEST_CASE(options) {
  BOOST_TEST(parse("-ABC") == makeValues(JSON("{ A: true, B: true, C: true }")), each);
  BOOST_TEST(parse("--foo") == makeValues(JSON("{ foo: true }")), each);
  BOOST_TEST(parse("--no-foo") == makeValues(JSON("{ foo: false }")), each);
  BOOST_TEST(parse("--foo=bar") == makeValues(JSON("{ foo: \"bar\" }")), each);
  BOOST_TEST(parse("--foo --bar") == makeValues(JSON("{ foo: true }"), JSON("{ bar: true }")),
             each);
}

BOOST_AUTO_TEST_CASE(parentheses) {
  BOOST_TEST(parse("1 -2 + 3") == makeValues(2), each);
  BOOST_TEST(parse("1 (-2 + 3)") == makeValues(1, 1), each);
  BOOST_TEST(parse("(1 -2)(+3)") == makeValues(-1, 3), each);
}

BOOST_AUTO_TEST_CASE(pipe) {
  BOOST_TEST(parse("1 | 2") == makeValues(2), each);
  BOOST_TEST(parse("1.. | 2 3") == makeValues(2, 3), each);
  BOOST_TEST(parse("1 | ({ name: `Bernard` })") == makeValues(JSON("{ name: \"Bernard\" }")), each);
}

BOOST_AUTO_TEST_CASE(json) {
  BOOST_TEST(parse("{ foo: 'bar' }") == makeValues(JSON("{ foo: \"bar\" }")), each);
  BOOST_TEST(parse("{ name: `Bernard` }") == makeValues(JSON("{ name: \"Bernard\" }")), each);
  BOOST_TEST(parse("{ foo: { bar: 'baz' }}") == makeValues(JSON("{ foo: { bar: \"baz\" }}")), each);
}

BOOST_AUTO_TEST_CASE(closure) {
  BOOST_TEST(parse("1..2 | { add 1 }") == makeValues(2, 3), each);
  BOOST_TEST(parse("1..2 | { i -> i i * 2 }") == makeValues(1, 2, 2, 4), each);
  BOOST_TEST(parse(R"cmd(
    { name: `Albert` }
    { name: `Bernard` }
    | { person -> person.name })cmd") == makeValues("Albert"sv, "Bernard"sv),
             each);
  BOOST_TEST(parse("{ numbers: [1, 2] } { numbers: [3, 4] } | { e -> e.numbers }") ==
                 makeValues(1, 2, 3, 4),
             each);
}

BOOST_AUTO_TEST_CASE(builtins) {
  BOOST_TEST(parse("exit").empty());
  BOOST_TEST(env.exited);
}

BOOST_AUTO_TEST_CASE(closure_regression) {
  BOOST_TEST(parse("1..3 | { 1 | 2 }") == makeValues(2, 2, 2), each);
  BOOST_TEST(parse("1..3 | { 1..2 | 2 }") == makeValues(2, 2, 2), each);
}

BOOST_AUTO_TEST_CASE(readme_streams_and_expressions) {
  BOOST_TEST(parse(R"("I'm just a single string")") == makeValues("I'm just a single string"sv),
             each);
  BOOST_TEST(parse("true 1 `foo`") == makeValues(true, 1, "foo"sv), each);
  BOOST_TEST(parse(R"(1 + 2 3 "foo" + "bar" 10 % 3)") == makeValues(3, 3, "foobar"sv, 1), each);
  BOOST_TEST(parse("1\n2\n3") == makeValues(1, 2, 3), each);
  BOOST_TEST(parse("1 (2 (3 4)) 5") == makeValues(1, 2, 3, 4, 5), each);
  BOOST_TEST(parse(R"({ name: "Albert" } { name: "Bernard" })") ==
                 makeValues(JSON(R"({name:"Albert"})"), JSON(R"({name:"Bernard"})")),
             each);
}

BOOST_AUTO_TEST_CASE(readme_list_index) {
  BOOST_TEST(
      parse("{ numbers: [1, 2] } { numbers: [3, 4] } | { e -> e.numbers.0 }") == makeValues(1, 3),
      each);
}

BOOST_AUTO_TEST_CASE(readme_nested_pipeline) {
  // Exercise the README's friends traversal separately from its unsupported
  // ${p.name} string interpolation syntax.
  BOOST_TEST(parse(R"cmd(
    (
      { name: "Albert", friends: [{ name: "Bernard" }, { name: "Cedric" }] }
      { name: "Derek" }
    ) | { person -> person.name (person.friends | { p -> p.name }) }
  )cmd") == makeValues("Albert"sv, "Bernard"sv, "Cedric"sv, "Derek"sv),
             each);
}

BOOST_AUTO_TEST_CASE(readme_environment_streams) {
  StreamEnv local;
  BOOST_TEST(parse("$myVar = 100..", local).empty());
  // Bound consumption in the test: an infinite assignment must stay lazy.
  auto input = std::string("$myVar");
  auto stream = makeStreamParser(local)->parse(tokenize(input));
  auto first = stream | ranges::views::take(3) | ranges::to<std::vector<Result<Value>>>();
  BOOST_TEST(first == makeValues(100, 101, 102), each);

  BOOST_TEST(parse("$myVar = 1 2 3", local).empty());
  BOOST_TEST(parse("$myVar", local) == makeValues(1, 2, 3), each);
  BOOST_TEST(parse("$myVar", local) == makeValues(1, 2, 3), each);
  BOOST_TEST(parse("$myVar = 4 5", local).empty());
  BOOST_TEST(parse("$myVar", local) == makeValues(4, 5), each);
}

BOOST_AUTO_TEST_CASE(readme_assignment_defers_side_effects) {
  StreamEnv local;
  BOOST_TEST(parse("$deferred = exit", local).empty());
  BOOST_TEST(!local.exited);
  BOOST_TEST(parse("$deferred", local).empty());
  BOOST_TEST(local.exited);
}

BOOST_AUTO_TEST_CASE(readme_environment_override) {
  StreamEnv local;
  BOOST_TEST(parse("$FOO = 'original'", local).empty());
  BOOST_TEST(parse(R"(FOO="bar" $FOO)", local) == makeValues("bar"sv), each);
  BOOST_TEST(parse("$FOO", local) == makeValues("original"sv), each);
  // A local override takes only the next operand, leaving the rest as output.
  BOOST_TEST(parse("FOO=1 $FOO 2", local) == makeValues(1, 2), each);
}

BOOST_AUTO_TEST_CASE(readme_string_quoting_and_interpolation) {
  StreamEnv local;
  BOOST_TEST(parse("$HOME = '/Users/marcus'", local).empty());
  BOOST_TEST(parse("`Home: $HOME`", local) == makeValues("Home: /Users/marcus"sv), each);
  BOOST_TEST(parse(R"cmd("'single'" '"double"')cmd") == makeValues("'single'"sv, "\"double\""sv),
             each);
  BOOST_TEST(parse(R"cmd("$HOME" '$HOME')cmd", local) == makeValues("$HOME"sv, "$HOME"sv), each);
}

BOOST_AUTO_TEST_CASE(readme_option_assignment) {
  BOOST_TEST(
      parse(R"(--foo=42 --bar="foo")") == makeValues(JSON("{foo:42}"), JSON(R"({bar:"foo"})")),
      each);
}

BOOST_AUTO_TEST_CASE(command_repeated_options) {
  BOOST_TEST(parse("echo --foo=1 { foo: [2,3] } sub --foo=4 --foo=5") ==
                 makeValues(JSON(R"({foo:[1,2,3],sub:{foo:[4,5]}})")),
             each);
  BOOST_TEST(
      parse("args --foo=1 { foo: [2,3] } -- tail") == makeValues("--foo=1 --foo=2 --foo=3 -- tail"sv),
      each);
}

BOOST_AUTO_TEST_CASE(add_struct_records) {
  BOOST_TEST(parse("{a:1, shared:{old:true}} + {b:2, shared:{new:true}}") ==
                 makeValues(JSON("{a:1, b:2, shared:{new:true}}")),
             each);
}

BOOST_AUTO_TEST_CASE(arithmetic_pairs_stream_items) {
  BOOST_TEST(parse("(1 2) + (10 20)") == makeValues(11, 22), each);
  BOOST_TEST(parse("(1 2) + (10 20 30)") == makeValues(11, 22, 31), each);
  BOOST_TEST(parse("(1 2) + (10 20 30 40 50)") == makeValues(11, 22, 31, 42, 51), each);
  BOOST_TEST(parse("(10 20 30 40 50) - (1 2)") == makeValues(9, 18, 29, 38, 49), each);
  BOOST_TEST(parse("3 * (1 2 3)") == makeValues(3, 6, 9), each);
  BOOST_TEST(parse("(6 8 10) / 2") == makeValues(3, 4, 5), each);
  BOOST_TEST(parse("() + (1 2)").empty());
  BOOST_TEST(parse("(1 2) + ()").empty());
  BOOST_TEST(parse("1..2 | { i -> i * (2 3) }") == makeValues(2, 3, 4, 6), each);
}

BOOST_AUTO_TEST_CASE(comparisons_pair_stream_items) {
  BOOST_TEST(parse("('a' 'b' 'c') < ('b' 'a')") == makeValues(true, false, false), each);
  BOOST_TEST(parse("'b' == ('a' 'b' 'c')") == makeValues(false, true, false), each);

  StreamEnv local;
  BOOST_TEST(parse("$values = 'a' 'b' 'c'", local).empty());
  BOOST_TEST(parse("$values == 'b'", local) == makeValues(false, true, false), each);
}

BOOST_AUTO_TEST_CASE(arithmetic_streams_stay_lazy_and_replayable) {
  StreamEnv local;
  BOOST_TEST(parse("$offsets = 10 20", local).empty());
  BOOST_TEST(parse("$offsets + $offsets", local) == makeValues(20, 40), each);
  BOOST_TEST(parse("$sum = (1 2 3) + $offsets", local).empty());
  BOOST_TEST(parse("$sum", local) == makeValues(11, 22, 13), each);
  BOOST_TEST(parse("$sum", local) == makeValues(11, 22, 13), each);

  auto stream = makeStreamParser(local)->parse(tokenize("$offsets + (1..)"sv));
  auto first = stream | ranges::views::take(5) | ranges::to<std::vector<Result<Value>>>();
  BOOST_TEST(first == makeValues(11, 22, 13, 24, 15), each);
}

BOOST_AUTO_TEST_CASE(arithmetic_populates_each_typed_record) {
  auto result = parse("@google.protobuf.Struct + (--name=a --name=b)");
  BOOST_REQUIRE_EQUAL(result.size(), 2);
  for (std::size_t i = 0; i < result.size(); ++i) {
    BOOST_REQUIRE(result[i].has_value());
    const auto *typed = std::get_if<google::protobuf::Any>(&*result[i]);
    BOOST_REQUIRE(typed);
    google::protobuf::Value unpacked;
    BOOST_REQUIRE(typed->UnpackTo(unpacked.mutable_struct_value()));
    BOOST_TEST(unpacked == makeValue(i == 0 ? JSON(R"({name:"a"})") : JSON(R"({name:"b"})")));
  }
}

BOOST_AUTO_TEST_CASE(add_typed_records) {
  auto add = [](const Value &lhs, const Value &rhs) {
    auto result = std::visit(OperandOp(Token("+"sv)), lhs, rhs);
    return std::get<Stream>(result) | ranges::to<std::vector<Result<Value>>>();
  };

  auto left = makeValue(JSON("{a:1, shared:1}"));
  auto right = makeValue(JSON("{b:2, shared:2}"));
  google::protobuf::Any typed_left, typed_right;
  BOOST_REQUIRE(typed_left.PackFrom(left.struct_value()));
  BOOST_REQUIRE(typed_right.PackFrom(right.struct_value(), "example.test"));

  auto check_sum = [&](const Value &lhs, const Value &rhs, JSON expected) {
    auto result = add(lhs, rhs);
    BOOST_REQUIRE_EQUAL(result.size(), 1);
    BOOST_REQUIRE(result.front().has_value());
    const auto *typed = std::get_if<google::protobuf::Any>(&*result.front());
    BOOST_REQUIRE(typed);
    google::protobuf::Value unpacked;
    BOOST_REQUIRE(typed->UnpackTo(unpacked.mutable_struct_value()));
    BOOST_TEST(unpacked == makeValue(expected));
  };
  check_sum(typed_left, typed_right, JSON("{a:1, b:2, shared:2}"));
  check_sum(left, typed_right, JSON("{a:1, b:2, shared:2}"));
  check_sum(typed_right, left, JSON("{a:1, b:2, shared:1}"));

  google::protobuf::Any different_type, unknown, malformed = typed_right;
  BOOST_REQUIRE(different_type.PackFrom(google::protobuf::ListValue{}));
  unknown.set_type_url("example.test/test.Unknown");
  malformed.set_value("\xff");
  const std::vector<Result<Value>> error = {std::unexpected(Error::kInvalidStructOp)};
  BOOST_TEST(add(typed_left, different_type) == error, each);
  BOOST_TEST(add(left, unknown) == error, each);
  BOOST_TEST(add(unknown, left) == error, each);
  BOOST_TEST(add(left, malformed) == error, each);
  BOOST_TEST(add(malformed, left) == error, each);
}

BOOST_AUTO_TEST_CASE(type_references) {
  auto result = parse("@google.protobuf.Struct "
                      "@https://example.test/types/google.protobuf.Struct+{name: 'Albert'} "
                      "{name: 'Bernard'}");
  BOOST_REQUIRE_EQUAL(result.size(), 3);
  BOOST_REQUIRE(result[0].has_value());
  const auto *empty = std::get_if<google::protobuf::Any>(&*result[0]);
  BOOST_REQUIRE(empty);
  BOOST_TEST(empty->type_url() == "type.googleapis.com/google.protobuf.Struct");
  BOOST_TEST(empty->value().empty());
  BOOST_REQUIRE(result[1].has_value());
  const auto *typed = std::get_if<google::protobuf::Any>(&*result[1]);
  BOOST_REQUIRE(typed);
  BOOST_TEST(typed->type_url() == "https://example.test/types/google.protobuf.Struct");
  google::protobuf::Value unpacked;
  BOOST_REQUIRE(typed->UnpackTo(unpacked.mutable_struct_value()));
  BOOST_TEST(unpacked == makeValue(JSON(R"({name:"Albert"})")));
  BOOST_REQUIRE(result[2].has_value());
  BOOST_TEST(*result[2] == Value(makeValue(JSON(R"({name:"Bernard"})"))));

  BOOST_TEST(parse("google.protobuf.Struct {} '@google.protobuf.Struct'") ==
                 makeValues("google.protobuf.Struct"sv, JSON("{}"), "@google.protobuf.Struct"sv),
             each);
  const std::vector<Result<Value>> error = {std::unexpected(Error::kInvalidStructOp)};
  BOOST_TEST(parse("@example.test/test.Unknown + {}") == error, each);
}

BOOST_AUTO_TEST_CASE(readme_command_flags_and_subcommands) {
  // echo exposes the command configuration, avoiding external processes and
  // nondeterministic option ordering when serializing it back into argv.
  BOOST_TEST(parse("echo --verbose -ab subcommand 42 --no-c") ==
                 makeValues(JSON(R"({verbose:true,a:true,b:true,subcommand:{
                   "@":[42],c:false}})")),
             each);
}

BOOST_AUTO_TEST_CASE(readme_command_sentinel) {
  BOOST_TEST(parse("echo subcommand 42 -- foo") ==
                 makeValues(JSON(R"({subcommand:{"@":[42,"--","foo"]}})")),
             each);
}

BOOST_AUTO_TEST_SUITE_END()
