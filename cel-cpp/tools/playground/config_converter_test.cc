// Copyright 2026 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "cel-cpp/tools/playground/config_converter.h"

#include <string>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "cel-cpp/env/config.h"
#include "cel-cpp/internal/testing.h"
#include "cel-cpp/tools/playground/playground.pb.h"
#include "google/protobuf/json/json.h"

namespace cel::playground {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Pair;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;

EnvConfig ParseEnvJson(const std::string& json) {
  EnvConfig config;
  EXPECT_THAT(google::protobuf::json::JsonStringToMessage(json, &config), IsOk());
  return config;
}

TEST(ConfigConverterTest, EmptyConfig) {
  EnvConfig env_proto;
  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  EXPECT_TRUE(config.GetName().empty());
  EXPECT_TRUE(config.GetExtensionConfigs().empty());
  EXPECT_TRUE(config.GetVariableConfigs().empty());
}

TEST(ConfigConverterTest, ContainerAndAliases) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "name": "demo-env",
    "container": {
      "name": "google.protobuf",
      "abbreviations": ["google.protobuf.Timestamp"],
      "aliases": [
        {"alias": "dur", "qualifiedName": "google.protobuf.Duration"}
      ]
    }
  })json");

  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  EXPECT_EQ(config.GetName(), "demo-env");
  EXPECT_EQ(config.GetContainerConfig().name, "google.protobuf");
  EXPECT_THAT(config.GetContainerConfig().abbreviations,
              ElementsAre("google.protobuf.Timestamp"));
  ASSERT_THAT(config.GetContainerConfig().aliases, SizeIs(1));
  EXPECT_EQ(config.GetContainerConfig().aliases[0].alias, "dur");
  EXPECT_EQ(config.GetContainerConfig().aliases[0].qualified_name,
            "google.protobuf.Duration");
}

TEST(ConfigConverterTest, ExtensionsVersions) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "extensions": [
      {"name": "strings"},
      {"name": "math", "version": "2"},
      {"name": "lists", "version": "latest"}
    ]
  })json");

  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  ASSERT_THAT(config.GetExtensionConfigs(), SizeIs(3));
  EXPECT_EQ(config.GetExtensionConfigs()[0].name, "strings");
  EXPECT_EQ(config.GetExtensionConfigs()[0].version, 0);
  EXPECT_EQ(config.GetExtensionConfigs()[1].name, "math");
  EXPECT_EQ(config.GetExtensionConfigs()[1].version, 2);
  EXPECT_EQ(config.GetExtensionConfigs()[2].name, "lists");
  EXPECT_EQ(config.GetExtensionConfigs()[2].version,
            cel::Config::ExtensionConfig::kLatest);
}

TEST(ConfigConverterTest, InvalidExtensionVersionRejected) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "extensions": [{"name": "strings", "version": "-1"}]
  })json");
  EXPECT_THAT(EnvConfigToCelConfig(env_proto),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(ConfigConverterTest, StdlibSubsetting) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "stdlib": {
      "excludeMacros": ["has"],
      "excludeFunctions": [
        {"name": "_+_", "overloadIds": ["add_string"]},
        {"name": "matches"}
      ]
    }
  })json");

  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  EXPECT_THAT(config.GetStandardLibraryConfig().excluded_macros,
              UnorderedElementsAre("has"));
  EXPECT_THAT(config.GetStandardLibraryConfig().excluded_functions,
              UnorderedElementsAre(Pair("_+_", "add_string"),
                                   Pair("matches", "")));
}

TEST(ConfigConverterTest, VariablesWithSignatureAndConstants) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "variables": [
      {"name": "x", "type": "int", "constantValue": 42},
      {"name": "tags", "type": "list<string>"},
      {
        "name": "scores",
        "typeInfo": {
          "typeName": "map",
          "params": [{"typeName": "string"}, {"typeName": "int"}]
        }
      }
    ]
  })json");

  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  ASSERT_THAT(config.GetVariableConfigs(), SizeIs(3));
  EXPECT_EQ(config.GetVariableConfigs()[0].name, "x");
  EXPECT_EQ(config.GetVariableConfigs()[0].type_info.name, "int");
  ASSERT_TRUE(config.GetVariableConfigs()[0].value.has_int_value());
  EXPECT_EQ(config.GetVariableConfigs()[0].value.int_value(), 42);

  EXPECT_EQ(config.GetVariableConfigs()[1].type_info.name, "list");
  ASSERT_THAT(config.GetVariableConfigs()[1].type_info.params, SizeIs(1));
  EXPECT_EQ(config.GetVariableConfigs()[1].type_info.params[0].name, "string");

  EXPECT_EQ(config.GetVariableConfigs()[2].type_info.name, "map");
  ASSERT_THAT(config.GetVariableConfigs()[2].type_info.params, SizeIs(2));
}

TEST(ConfigConverterTest, DeclaredTypesAndFunctions) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "types": [
      {"name": "com.example.Box", "kind": "opaque", "params": ["~T"]}
    ],
    "functions": [
      {
        "name": "greet",
        "overloads": [
          {"signature": "string.greet(int)", "returnType": "string"},
          {"id": "greet_global", "args": ["string"], "returnType": "string"}
        ]
      }
    ]
  })json");

  ASSERT_OK_AND_ASSIGN(cel::Config config, EnvConfigToCelConfig(env_proto));
  ASSERT_THAT(config.GetTypeConfigs(), SizeIs(1));
  EXPECT_EQ(config.GetTypeConfigs()[0].type_info.name, "com.example.Box");
  ASSERT_THAT(config.GetTypeConfigs()[0].type_info.params, SizeIs(1));
  EXPECT_TRUE(config.GetTypeConfigs()[0].type_info.params[0].is_type_param);

  ASSERT_THAT(config.GetFunctionConfigs(), SizeIs(1));
  ASSERT_THAT(config.GetFunctionConfigs()[0].overload_configs, SizeIs(2));
  EXPECT_TRUE(config.GetFunctionConfigs()[0].overload_configs[0].is_member_function);
  EXPECT_FALSE(config.GetFunctionConfigs()[0].overload_configs[1].is_member_function);
}

TEST(ConfigConverterTest, FunctionNameMismatchRejected) {
  EnvConfig env_proto = ParseEnvJson(R"json({
    "functions": [
      {
        "name": "foo",
        "overloads": [
          {"signature": "bar(int)", "returnType": "int"}
        ]
      }
    ]
  })json");
  EXPECT_THAT(EnvConfigToCelConfig(env_proto),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("does not match")));
}

}  // namespace
}  // namespace cel::playground
