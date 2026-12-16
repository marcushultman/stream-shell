cc_library(
  name = "stream-shell-lib",
  hdrs = [
    "builtins/add.h",
    "builtins/args.h",
    "builtins/echo.h",
    "builtins/get.h",
    "builtins/now.h",
    "builtins/observe.h",
    "builtin.h",
    "config.h",
    "command.h",
    "env_impl.h",
    "lift.h",
    "scope.h",
    "stream_parser.h",
    "stream_printer.h",
    "stream_transform.h",
    "operand_op.h",
    "operand.h",
    "process.h",
    "process_stream.h",
    "readline.h",
    "readline_impl.h",
    "repl.h",
    "to_stream.h",
    "to_string.h",
    "tokenize.h",
    "trim.h",
    "value_op.h",
    "variant_ext.h",
  ],
  srcs = [
    "config.cpp",
    "env_impl.cpp",
    "operand_op.cpp",
    "process_stream.cpp",
    "stream_parser.cpp",
    "stream_printer.cpp",
    "tokenize.cpp",
    "value_op.cpp",
  ],
  deps = [
    "@protobuf//:json_util",
    "@protobuf//:any_cc_proto",
    "@protobuf//:struct_cc_proto",
    "@protobuf//:wrappers_cc_proto",
    "@range-v3//:range-v3",
  ],
  defines = [
    'STSH_VERSION=\\"0.1.0\\"',
    'META_NO_STD_FORWARD_DECLARATIONS',  # range-v3
  ],
  visibility = ["//stream-shell:__subpackages__"],
)

cc_binary(
  name = "stream-shell",
  srcs = [
    "main.cpp",
  ],
  deps = [
    "@readline//:readline",
    "stream-shell-lib"
  ],
)
