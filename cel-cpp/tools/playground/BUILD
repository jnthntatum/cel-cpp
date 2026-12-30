# Copyright 2026 Google LLC
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     https://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

load("@com_google_protobuf//bazel:cc_proto_library.bzl", "cc_proto_library")
load("@com_google_protobuf//bazel:proto_library.bzl", "proto_library")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")

package(default_visibility = ["//visibility:public"])

licenses(["notice"])

proto_library(
    name = "playground_proto",
    srcs = ["playground.proto"],
    deps = [
        "@com_google_protobuf//:struct_proto",
    ],
)

cc_proto_library(
    name = "playground_cc_proto",
    deps = [":playground_proto"],
)

cc_library(
    name = "config_converter",
    srcs = ["config_converter.cc"],
    hdrs = ["config_converter.h"],
    deps = [
        ":playground_cc_proto",
        "//cel-cpp/common:ast",
        "//cel-cpp/common:constant",
        "//cel-cpp/common:signature",
        "//cel-cpp/env:config",
        "//cel-cpp/internal:lexis",
        "//cel-cpp/internal:status_macros",
        "@com_google_absl//absl/container:flat_hash_set",
        "@com_google_absl//absl/status",
        "@com_google_absl//absl/status:statusor",
        "@com_google_absl//absl/strings",
        "@com_google_absl//absl/time",
        "@com_google_protobuf//:protobuf",
    ],
)

cc_test(
    name = "config_converter_test",
    srcs = ["config_converter_test.cc"],
    deps = [
        ":config_converter",
        ":playground_cc_proto",
        "//cel-cpp/env:config",
        "//cel-cpp/internal:testing",
        "@com_google_absl//absl/status",
        "@com_google_absl//absl/status:status_matchers",
        "@com_google_protobuf//:json_util",
    ],
)

cc_library(
    name = "engine",
    srcs = ["engine.cc"],
    hdrs = ["engine.h"],
    deps = [
        ":config_converter",
        ":playground_cc_proto",
        "//cel-cpp/checker:optional",
        "//cel-cpp/checker:type_check_issue",
        "//cel-cpp/checker:validation_result",
        "//cel-cpp/common:ast",
        "//cel-cpp/common:expr_printer",
        "//cel-cpp/common:minimal_descriptor_pool",
        "//cel-cpp/common:signature",
        "//cel-cpp/common:value",
        "//cel-cpp/compiler",
        "//cel-cpp/env",
        "//cel-cpp/env:config",
        "//cel-cpp/env:env_runtime",
        "//cel-cpp/env:env_std_extensions",
        "//cel-cpp/env:runtime_std_extensions",
        "//cel-cpp/extensions:lists_functions",
        "//cel-cpp/extensions:math_ext_decls",
        "//cel-cpp/extensions:network_ext",
        "//cel-cpp/extensions:strings",
        "//cel-cpp/internal:noop_delete",
        "//cel-cpp/internal:status_macros",
        "//cel-cpp/runtime",
        "//cel-cpp/runtime:activation",
        "//cel-cpp/runtime:runtime_options",
        "@com_google_absl//absl/container:flat_hash_map",
        "@com_google_absl//absl/status",
        "@com_google_absl//absl/status:statusor",
        "@com_google_absl//absl/strings",
        "@com_google_absl//absl/time",
        "@com_google_protobuf//:json_util",
        "@com_google_protobuf//:protobuf",
    ],
)

cc_test(
    name = "engine_test",
    srcs = ["engine_test.cc"],
    deps = [
        ":engine",
        ":playground_cc_proto",
        "//cel-cpp/internal:testing",
        "@com_google_absl//absl/status:status_matchers",
        "@com_google_protobuf//:json_util",
    ],
)
