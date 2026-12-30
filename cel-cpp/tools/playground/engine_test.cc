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

#include "cel-cpp/tools/playground/engine.h"

#include <string>

#include "absl/status/status_matchers.h"
#include "cel-cpp/internal/testing.h"
#include "cel-cpp/tools/playground/playground.pb.h"
#include "google/protobuf/json/json.h"

namespace cel::playground {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

EvaluateResponse EvalFromJson(const std::string& json) {
  std::string out_json = EvaluateJson(json);
  EvaluateResponse response;
  EXPECT_THAT(google::protobuf::json::JsonStringToMessage(out_json, &response),
              IsOk())
      << "Raw JSON: " << out_json;
  return response;
}

TEST(EngineTest, SimpleExpression) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "1 + 2 * 3"
  })json");
  EXPECT_TRUE(resp.ok()) << resp.error();
  EXPECT_EQ(resp.stage(), "ok");
  EXPECT_EQ(resp.checked_type(), "int");
  EXPECT_EQ(resp.result_type(), "int");
  EXPECT_EQ(resp.result_debug(), "7");
  EXPECT_THAT(resp.ast_text(), Not(IsEmpty()));
  EXPECT_EQ(resp.result_json().number_value(), 7.0);
}

TEST(EngineTest, TypedRuntimeBindingsCoercion) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "age >= 21 && tags.size() == 2 && scores['math'] == 100 && ts > timestamp('2025-01-01T00:00:00Z') && d == duration('30s') && u == 5u",
    "env": {
      "variables": [
        {"name": "age", "type": "int"},
        {"name": "u", "type": "uint"},
        {"name": "tags", "type": "list<string>"},
        {"name": "scores", "type": "map<string, int>"},
        {"name": "ts", "type": "google.protobuf.Timestamp"},
        {"name": "d", "type": "google.protobuf.Duration"}
      ]
    },
    "bindings": {
      "age": 30,
      "u": 5,
      "tags": ["cel", "wasm"],
      "scores": {"math": 100},
      "ts": "2026-06-15T12:00:00Z",
      "d": "30s"
    }
  })json");
  EXPECT_TRUE(resp.ok()) << resp.error();
  EXPECT_EQ(resp.checked_type(), "bool");
  EXPECT_EQ(resp.result_debug(), "true");
  EXPECT_TRUE(resp.result_json().bool_value());
}

TEST(EngineTest, StandardExtensionsEnabled) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "'hello, %s!'.format(['CEL']) + ' | ' + string(math.greatest(1, 5, 3)) + ' | ' + string(optional.of(42).orValue(0))",
    "env": {
      "extensions": [
        {"name": "strings", "version": "latest"},
        {"name": "math", "version": "latest"},
        {"name": "optional", "version": "latest"}
      ]
    }
  })json");
  EXPECT_TRUE(resp.ok()) << resp.error();
  EXPECT_EQ(resp.result_type(), "string");
  EXPECT_EQ(resp.result_json().string_value(), "hello, CEL! | 5 | 42");
}

TEST(EngineTest, NetworkAndOptionalBindings) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "cidr('10.0.0.0/8').containsIP(ip('10.1.2.3')) && maybe_num.orValue(7) == 7",
    "env": {
      "extensions": [
        {"name": "network", "version": "latest"},
        {"name": "optional", "version": "latest"}
      ],
      "variables": [
        {"name": "maybe_num", "type": "optional_type<int>"}
      ]
    },
    "bindings": {
      "maybe_num": null
    }
  })json");
  EXPECT_TRUE(resp.ok()) << resp.error();
  EXPECT_TRUE(resp.result_json().bool_value());
}

TEST(EngineTest, ConstantVariableAndStdlibSubsetting) {
  EvaluateResponse ok_resp = EvalFromJson(R"json({
    "expression": "answer == 42",
    "env": {
      "variables": [
        {"name": "answer", "type": "int", "constantValue": 42}
      ],
      "stdlib": {
        "excludeMacros": ["exists"]
      }
    }
  })json");
  EXPECT_TRUE(ok_resp.ok()) << ok_resp.error();
  EXPECT_TRUE(ok_resp.result_json().bool_value());

  EvaluateResponse fail_resp = EvalFromJson(R"json({
    "expression": "[1, 2].exists(x, x > 1)",
    "env": {
      "stdlib": {
        "excludeMacros": ["exists"]
      }
    }
  })json");
  EXPECT_FALSE(fail_resp.ok());
  EXPECT_EQ(fail_resp.stage(), "compile");
  EXPECT_THAT(fail_resp.issues(), Not(IsEmpty()));
}

TEST(EngineTest, CompileOnlyWithDeclaredTypesAndFunctions) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "user.greet(42) == 'hi' && type(box) == com.example.Box",
    "compileOnly": true,
    "env": {
      "types": [
        {"name": "com.example.Box", "kind": "opaque", "params": ["~T"]}
      ],
      "variables": [
        {"name": "user", "type": "string"},
        {"name": "box", "type": "com.example.Box<int>"}
      ],
      "functions": [
        {
          "name": "greet",
          "overloads": [
            {"signature": "string.greet(int)", "returnType": "string"}
          ]
        }
      ]
    }
  })json");
  EXPECT_TRUE(resp.ok()) << resp.error();
  EXPECT_EQ(resp.checked_type(), "bool");
  EXPECT_THAT(resp.ast_text(), Not(IsEmpty()));
  EXPECT_TRUE(resp.result_debug().empty());
}

TEST(EngineTest, ReportsCompileErrorWithIssues) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "1 + 'bad'"
  })json");
  EXPECT_FALSE(resp.ok());
  EXPECT_EQ(resp.stage(), "compile");
  EXPECT_THAT(resp.issues(), Not(IsEmpty()));
  EXPECT_EQ(resp.issues(0).severity(), "ERROR");
}

TEST(EngineTest, ReportsBindingTypeError) {
  EvaluateResponse resp = EvalFromJson(R"json({
    "expression": "x + 1",
    "env": {
      "variables": [{"name": "x", "type": "int"}]
    },
    "bindings": {
      "x": "not-an-int"
    }
  })json");
  EXPECT_FALSE(resp.ok());
  EXPECT_EQ(resp.stage(), "bind");
  EXPECT_THAT(resp.error(), HasSubstr("Variable 'x'"));
}

TEST(EngineTest, ReportsRuntimeErrorAndInvalidJson) {
  EvaluateResponse div_zero = EvalFromJson(R"json({
    "expression": "1 / 0"
  })json");
  EXPECT_FALSE(div_zero.ok());
  EXPECT_EQ(div_zero.stage(), "eval");
  EXPECT_THAT(div_zero.error(), HasSubstr("divide by zero"));

  EvaluateResponse bad_json = EvalFromJson("{not json");
  EXPECT_FALSE(bad_json.ok());
  EXPECT_EQ(bad_json.stage(), "request");
}

TEST(EngineTest, MetadataJsonListsStandardExtensions) {
  std::string meta_json = GetMetadataJson();
  MetadataResponse metadata;
  ASSERT_THAT(google::protobuf::json::JsonStringToMessage(meta_json, &metadata),
              IsOk());
  EXPECT_GE(metadata.extensions_size(), 11);
}

}  // namespace
}  // namespace cel::playground
