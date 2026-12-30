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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "cel-cpp/checker/optional.h"
#include "cel-cpp/checker/type_check_issue.h"
#include "cel-cpp/checker/validation_result.h"
#include "cel-cpp/common/ast.h"
#include "cel-cpp/common/expr_printer.h"
#include "cel-cpp/common/minimal_descriptor_pool.h"
#include "cel-cpp/common/signature.h"
#include "cel-cpp/common/value.h"
#include "cel-cpp/compiler/compiler.h"
#include "cel-cpp/env/config.h"
#include "cel-cpp/env/env.h"
#include "cel-cpp/env/env_runtime.h"
#include "cel-cpp/env/env_std_extensions.h"
#include "cel-cpp/env/runtime_std_extensions.h"
#include "cel-cpp/extensions/lists_functions.h"
#include "cel-cpp/extensions/math_ext_decls.h"
#include "cel-cpp/extensions/network_ext.h"
#include "cel-cpp/extensions/strings.h"
#include "cel-cpp/internal/noop_delete.h"
#include "cel-cpp/internal/status_macros.h"
#include "cel-cpp/runtime/activation.h"
#include "cel-cpp/runtime/runtime.h"
#include "cel-cpp/runtime/runtime_options.h"
#include "cel-cpp/tools/playground/config_converter.h"
#include "cel-cpp/tools/playground/playground.pb.h"
#include "google/protobuf/arena.h"
#include "google/protobuf/descriptor.h"
#include "google/protobuf/json/json.h"
#include "google/protobuf/message.h"
#include "google/protobuf/struct.pb.h"

namespace cel::playground {
namespace {

constexpr int kDefaultMaxComprehensionIterations = 10000;
constexpr int kHardMaxComprehensionIterations = 100000;

std::shared_ptr<const google::protobuf::DescriptorPool>
GetSharedMinimalDescriptorPool() {
  return std::shared_ptr<const google::protobuf::DescriptorPool>(
      cel::GetMinimalDescriptorPool(),
      cel::internal::NoopDeleteFor<const google::protobuf::DescriptorPool>());
}

std::string SeverityToString(cel::TypeCheckIssue::Severity severity) {
  switch (severity) {
    case cel::TypeCheckIssue::Severity::kError:
      return "ERROR";
    case cel::TypeCheckIssue::Severity::kWarning:
      return "WARNING";
    case cel::TypeCheckIssue::Severity::kInformation:
      return "INFORMATION";
    case cel::TypeCheckIssue::Severity::kDeprecated:
      return "DEPRECATED";
  }
  return "ERROR";
}

absl::StatusOr<cel::Value> ConvertJsonValueWithType(
    const google::protobuf::Value& json_val,
    const cel::Config::TypeInfo* type_info,
    const google::protobuf::DescriptorPool* descriptor_pool,
    google::protobuf::MessageFactory* message_factory,
    google::protobuf::Arena* arena) {
  if (type_info == nullptr || type_info->name.empty() ||
      type_info->name == "dyn" || type_info->name == "any" ||
      type_info->name == "google.protobuf.Value" ||
      type_info->name == "google.protobuf.Struct" ||
      type_info->name == "google.protobuf.ListValue") {
    return cel::Value::FromMessage(json_val, descriptor_pool, message_factory,
                                   arena);
  }

  const std::string& type_name = type_info->name;

  if (type_name == "optional_type") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue ||
        json_val.kind_case() == google::protobuf::Value::KIND_NOT_SET) {
      return cel::OptionalValue::None();
    }
    const cel::Config::TypeInfo* inner_type =
        type_info->params.empty() ? nullptr : &type_info->params[0];
    CEL_ASSIGN_OR_RETURN(
        cel::Value inner,
        ConvertJsonValueWithType(json_val, inner_type, descriptor_pool,
                                 message_factory, arena));
    return cel::OptionalValue::Of(std::move(inner), arena);
  }

  if (type_name == "null_type") {
    if (json_val.kind_case() != google::protobuf::Value::kNullValue) {
      return absl::InvalidArgumentError("Expected null for type 'null_type'");
    }
    return cel::NullValue();
  }

  if (type_name == "bool" || type_name == "google.protobuf.BoolValue") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name == "google.protobuf.BoolValue") {
      return cel::NullValue();
    }
    if (json_val.kind_case() != google::protobuf::Value::kBoolValue) {
      return absl::InvalidArgumentError(
          absl::StrCat("Expected boolean for type '", type_name, "'"));
    }
    return cel::BoolValue(json_val.bool_value());
  }

  if (type_name == "int" || type_name == "google.protobuf.Int64Value" ||
      type_name == "google.protobuf.Int32Value") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name != "int") {
      return cel::NullValue();
    }
    if (json_val.kind_case() == google::protobuf::Value::kNumberValue) {
      double d = json_val.number_value();
      if (!std::isfinite(d) || std::trunc(d) != d ||
          d < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          d >= 9223372036854775808.0) {
        return absl::InvalidArgumentError(
            absl::StrCat("Expected integer for type '", type_name, "'"));
      }
      return cel::IntValue(static_cast<int64_t>(d));
    }
    if (json_val.kind_case() == google::protobuf::Value::kStringValue) {
      int64_t v = 0;
      if (absl::SimpleAtoi(json_val.string_value(), &v)) {
        return cel::IntValue(v);
      }
    }
    return absl::InvalidArgumentError(
        absl::StrCat("Expected integer for type '", type_name, "'"));
  }

  if (type_name == "uint" || type_name == "google.protobuf.UInt64Value" ||
      type_name == "google.protobuf.UInt32Value") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name != "uint") {
      return cel::NullValue();
    }
    if (json_val.kind_case() == google::protobuf::Value::kNumberValue) {
      double d = json_val.number_value();
      if (!std::isfinite(d) || std::trunc(d) != d || d < 0.0 ||
          d >= 18446744073709551616.0) {
        return absl::InvalidArgumentError(absl::StrCat(
            "Expected non-negative integer for type '", type_name, "'"));
      }
      return cel::UintValue(static_cast<uint64_t>(d));
    }
    if (json_val.kind_case() == google::protobuf::Value::kStringValue) {
      absl::string_view s = json_val.string_value();
      absl::ConsumeSuffix(&s, "u");
      uint64_t v = 0;
      if (absl::SimpleAtoi(s, &v)) {
        return cel::UintValue(v);
      }
    }
    return absl::InvalidArgumentError(absl::StrCat(
        "Expected non-negative integer for type '", type_name, "'"));
  }

  if (type_name == "double" || type_name == "google.protobuf.DoubleValue" ||
      type_name == "google.protobuf.FloatValue") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name != "double") {
      return cel::NullValue();
    }
    if (json_val.kind_case() == google::protobuf::Value::kNumberValue) {
      return cel::DoubleValue(json_val.number_value());
    }
    if (json_val.kind_case() == google::protobuf::Value::kStringValue) {
      absl::string_view s = json_val.string_value();
      if (absl::EqualsIgnoreCase(s, "nan")) {
        return cel::DoubleValue(std::numeric_limits<double>::quiet_NaN());
      }
      if (absl::EqualsIgnoreCase(s, "inf") ||
          absl::EqualsIgnoreCase(s, "+inf")) {
        return cel::DoubleValue(std::numeric_limits<double>::infinity());
      }
      if (absl::EqualsIgnoreCase(s, "-inf")) {
        return cel::DoubleValue(-std::numeric_limits<double>::infinity());
      }
      double d = 0.0;
      if (absl::SimpleAtod(s, &d)) {
        return cel::DoubleValue(d);
      }
    }
    return absl::InvalidArgumentError(
        absl::StrCat("Expected number for type '", type_name, "'"));
  }

  if (type_name == "string" || type_name == "google.protobuf.StringValue") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name != "string") {
      return cel::NullValue();
    }
    if (json_val.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          absl::StrCat("Expected string for type '", type_name, "'"));
    }
    return cel::StringValue::From(json_val.string_value(), arena);
  }

  if (type_name == "bytes" || type_name == "google.protobuf.BytesValue") {
    if (json_val.kind_case() == google::protobuf::Value::kNullValue &&
        type_name != "bytes") {
      return cel::NullValue();
    }
    if (json_val.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          absl::StrCat("Expected string for type '", type_name, "'"));
    }
    std::string decoded;
    if (absl::Base64Unescape(json_val.string_value(), &decoded)) {
      return cel::BytesValue::From(std::move(decoded), arena);
    }
    return cel::BytesValue::From(json_val.string_value(), arena);
  }

  if (type_name == "google.protobuf.Timestamp" || type_name == "timestamp") {
    if (json_val.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Expected RFC 3339 string for 'google.protobuf.Timestamp'");
    }
    absl::Time ts;
    std::string err;
    if (!absl::ParseTime(absl::RFC3339_full, json_val.string_value(), &ts,
                         &err)) {
      return absl::InvalidArgumentError(absl::StrCat(
          "Invalid RFC 3339 timestamp '", json_val.string_value(), "': ", err));
    }
    return cel::TimestampValue(ts);
  }

  if (type_name == "google.protobuf.Duration" || type_name == "duration") {
    if (json_val.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Expected duration string (e.g. '30s') for 'google.protobuf.Duration'");
    }
    absl::Duration dur;
    if (!absl::ParseDuration(json_val.string_value(), &dur)) {
      return absl::InvalidArgumentError(absl::StrCat(
          "Invalid duration '", json_val.string_value(), "'"));
    }
    return cel::DurationValue(dur);
  }

  if (type_name == "list") {
    if (json_val.kind_case() != google::protobuf::Value::kListValue) {
      return absl::InvalidArgumentError("Expected JSON array for type 'list'");
    }
    const cel::Config::TypeInfo* elem_type =
        type_info->params.empty() ? nullptr : &type_info->params[0];
    auto builder = cel::NewListValueBuilder(arena);
    builder->Reserve(json_val.list_value().values_size());
    for (const google::protobuf::Value& elem : json_val.list_value().values()) {
      CEL_ASSIGN_OR_RETURN(
          cel::Value converted_elem,
          ConvertJsonValueWithType(elem, elem_type, descriptor_pool,
                                   message_factory, arena));
      CEL_RETURN_IF_ERROR(builder->Add(std::move(converted_elem)));
    }
    return std::move(*builder).Build();
  }

  if (type_name == "map") {
    if (json_val.kind_case() != google::protobuf::Value::kStructValue) {
      return absl::InvalidArgumentError("Expected JSON object for type 'map'");
    }
    const cel::Config::TypeInfo* key_type =
        type_info->params.size() >= 1 ? &type_info->params[0] : nullptr;
    const cel::Config::TypeInfo* val_type =
        type_info->params.size() >= 2 ? &type_info->params[1] : nullptr;
    auto builder = cel::NewMapValueBuilder(arena);
    builder->Reserve(json_val.struct_value().fields_size());
    for (const auto& [k, v] : json_val.struct_value().fields()) {
      cel::Value key_val;
      if (key_type == nullptr || key_type->name == "string" ||
          key_type->name == "dyn") {
        key_val = cel::StringValue::From(k, arena);
      } else if (key_type->name == "int") {
        int64_t parsed_key = 0;
        if (!absl::SimpleAtoi(k, &parsed_key)) {
          return absl::InvalidArgumentError(
              absl::StrCat("Map key '", k, "' is not a valid int"));
        }
        key_val = cel::IntValue(parsed_key);
      } else if (key_type->name == "uint") {
        uint64_t parsed_key = 0;
        if (!absl::SimpleAtoi(k, &parsed_key)) {
          return absl::InvalidArgumentError(
              absl::StrCat("Map key '", k, "' is not a valid uint"));
        }
        key_val = cel::UintValue(parsed_key);
      } else if (key_type->name == "bool") {
        bool parsed_key = false;
        if (!absl::SimpleAtob(k, &parsed_key)) {
          return absl::InvalidArgumentError(
              absl::StrCat("Map key '", k, "' is not a valid bool"));
        }
        key_val = cel::BoolValue(parsed_key);
      } else {
        return absl::InvalidArgumentError(absl::StrCat(
            "Unsupported map key type '", key_type->name, "' for JSON object"));
      }
      CEL_ASSIGN_OR_RETURN(
          cel::Value converted_val,
          ConvertJsonValueWithType(v, val_type, descriptor_pool,
                                   message_factory, arena));
      CEL_RETURN_IF_ERROR(
          builder->Put(std::move(key_val), std::move(converted_val)));
    }
    return std::move(*builder).Build();
  }

  // Fallback to dynamic JSON value conversion.
  return cel::Value::FromMessage(json_val, descriptor_pool, message_factory,
                                 arena);
}

std::string SerializeToJson(const google::protobuf::Message& message) {
  std::string output;
  google::protobuf::json::PrintOptions options;
  options.always_print_fields_with_no_presence = true;
  absl::Status status =
      google::protobuf::json::MessageToJsonString(message, &output, options);
  if (!status.ok()) {
    return absl::StrCat(
        "{\"ok\":false,\"stage\":\"internal\",\"error\":\"Failed to serialize "
        "response\"}");
  }
  return output;
}

}  // namespace

EvaluateResponse Evaluate(const EvaluateRequest& request) {
  EvaluateResponse response;
  response.set_ok(false);

  if (request.expression().empty()) {
    response.set_stage("compile");
    response.set_error("Expression must not be empty");
    return response;
  }

  // 1. Convert EnvConfig proto -> cel::Config.
  absl::StatusOr<cel::Config> config_or = EnvConfigToCelConfig(request.env());
  if (!config_or.ok()) {
    response.set_stage("config");
    response.set_error(std::string(config_or.status().message()));
    return response;
  }
  cel::Config config = *std::move(config_or);

  // 2. Build cel::Env and compile expression.
  auto descriptor_pool = GetSharedMinimalDescriptorPool();
  cel::Env env;
  env.SetDescriptorPool(descriptor_pool);
  cel::RegisterStandardExtensions(env);
  env.SetConfig(config);

  absl::StatusOr<std::unique_ptr<cel::Compiler>> compiler_or =
      env.NewCompiler();
  if (!compiler_or.ok()) {
    response.set_stage("config");
    response.set_error(std::string(compiler_or.status().message()));
    return response;
  }

  absl::StatusOr<cel::ValidationResult> validation_or =
      (*compiler_or)->Compile(request.expression());
  if (!validation_or.ok()) {
    response.set_stage("compile");
    response.set_error(std::string(validation_or.status().message()));
    return response;
  }

  cel::ValidationResult validation = *std::move(validation_or);
  for (const cel::TypeCheckIssue& issue : validation.GetIssues()) {
    Issue* out_issue = response.add_issues();
    out_issue->set_severity(SeverityToString(issue.severity()));
    out_issue->set_line(issue.location().line);
    out_issue->set_column(issue.location().column);
    out_issue->set_message(std::string(issue.message()));
  }

  if (!validation.IsValid()) {
    response.set_stage("compile");
    response.set_error(validation.FormatError());
    return response;
  }

  absl::StatusOr<std::unique_ptr<cel::Ast>> ast_or = validation.ReleaseAst();
  if (!ast_or.ok()) {
    response.set_stage("compile");
    response.set_error(std::string(ast_or.status().message()));
    return response;
  }
  std::unique_ptr<cel::Ast> ast = *std::move(ast_or);

  // Record inferred static type and pretty-printed AST.
  absl::StatusOr<std::string> return_type_sig =
      cel::MakeTypeSpecSignature(ast->GetReturnType());
  if (return_type_sig.ok()) {
    response.set_checked_type(*return_type_sig);
  }
  cel::ExprPrinter printer;
  response.set_ast_text(printer.Print(ast->root_expr()));

  if (request.compile_only()) {
    response.set_ok(true);
    response.set_stage("ok");
    return response;
  }

  // 3. Build runtime & program.
  cel::EnvRuntime env_runtime;
  env_runtime.SetDescriptorPool(descriptor_pool);
  cel::RegisterStandardExtensions(env_runtime);
  env_runtime.SetConfig(config);

  cel::RuntimeOptions runtime_options;
  int max_iters = request.max_comprehension_iterations() > 0
                      ? request.max_comprehension_iterations()
                      : kDefaultMaxComprehensionIterations;
  runtime_options.comprehension_max_iterations =
      std::min(max_iters, kHardMaxComprehensionIterations);
  runtime_options.enable_timestamp_duration_overflow_errors = true;

  absl::StatusOr<std::unique_ptr<cel::Runtime>> runtime_or =
      env_runtime.NewRuntime(runtime_options);
  if (!runtime_or.ok()) {
    response.set_stage("config");
    response.set_error(std::string(runtime_or.status().message()));
    return response;
  }

  absl::StatusOr<std::unique_ptr<cel::Program>> program_or =
      (*runtime_or)->CreateProgram(std::move(ast));
  if (!program_or.ok()) {
    response.set_stage("eval");
    response.set_error(std::string(program_or.status().message()));
    return response;
  }

  // 4. Bind runtime variables with type coercion based on declared variable types.
  google::protobuf::Arena arena;
  cel::Activation activation;
  absl::flat_hash_map<absl::string_view, const cel::Config::TypeInfo*>
      var_types;
  for (const cel::Config::VariableConfig& var_cfg :
       config.GetVariableConfigs()) {
    var_types[var_cfg.name] = &var_cfg.type_info;
  }

  google::protobuf::MessageFactory* message_factory =
      google::protobuf::MessageFactory::generated_factory();
  if (request.has_bindings()) {
    for (const auto& [name, json_val] : request.bindings().fields()) {
      const cel::Config::TypeInfo* declared_type = nullptr;
      if (auto it = var_types.find(name); it != var_types.end()) {
        declared_type = it->second;
      }
      absl::StatusOr<cel::Value> val_or =
          ConvertJsonValueWithType(json_val, declared_type,
                                   descriptor_pool.get(), message_factory,
                                   &arena);
      if (!val_or.ok()) {
        response.set_stage("bind");
        response.set_error(absl::StrCat("Variable '", name,
                                        "': ", val_or.status().message()));
        return response;
      }
      activation.InsertOrAssignValue(name, *std::move(val_or));
    }
  }

  // 5. Evaluate program.
  absl::StatusOr<cel::Value> result_or =
      (*program_or)->Evaluate(&arena, activation);
  if (!result_or.ok()) {
    response.set_stage("eval");
    response.set_error(std::string(result_or.status().message()));
    return response;
  }

  cel::Value result = *std::move(result_or);
  if (result.IsError()) {
    response.set_stage("eval");
    response.set_error(std::string(result.GetError().ToStatus().message()));
    return response;
  }

  response.set_ok(true);
  response.set_stage("ok");
  response.set_result_type(std::string(result.GetTypeName()));
  response.set_result_debug(result.DebugString());

  google::protobuf::Value json_result;
  if (result
          .ConvertToJson(descriptor_pool.get(), message_factory, &json_result)
          .ok()) {
    *response.mutable_result_json() = std::move(json_result);
  }
  return response;
}

std::string EvaluateJson(absl::string_view request_json) {
  EvaluateRequest request;
  google::protobuf::json::ParseOptions parse_options;
  parse_options.ignore_unknown_fields = false;
  absl::Status status = google::protobuf::json::JsonStringToMessage(
      request_json, &request, parse_options);
  if (!status.ok()) {
    EvaluateResponse response;
    response.set_ok(false);
    response.set_stage("request");
    response.set_error(
        absl::StrCat("Invalid request JSON: ", status.message()));
    return SerializeToJson(response);
  }
  return SerializeToJson(Evaluate(request));
}

MetadataResponse GetMetadata() {
  MetadataResponse metadata;
  auto add_ext = [&](absl::string_view name, absl::string_view alias,
                     int latest_version, absl::string_view description) {
    ExtensionMetadata* ext = metadata.add_extensions();
    ext->set_name(std::string(name));
    ext->set_alias(std::string(alias));
    ext->set_latest_version(latest_version);
    ext->set_description(std::string(description));
  };

  add_ext("cel.lib.ext.strings", "strings",
          cel::extensions::kStringsExtensionLatestVersion,
          "String manipulation and formatting functions (split, join, format, "
          "replace, lowerAscii, etc.)");
  add_ext("cel.lib.ext.math", "math",
          cel::extensions::kMathExtensionLatestVersion,
          "Mathematical helpers and macros (math.greatest, math.least, "
          "math.ceil, math.sqrt, bitwise ops, etc.)");
  add_ext("cel.lib.ext.lists", "lists",
          cel::extensions::kListsExtensionLatestVersion,
          "List utilities (slice, flatten, distinct, sort, range, reverse)");
  add_ext("optional", "optional", cel::kOptionalExtensionLatestVersion,
          "Optional values and safe field/index selection (optional.of, "
          "optional.none, .?field, orValue)");
  add_ext("cel.lib.ext.sets", "sets", 0,
          "Set operations on lists (sets.contains, sets.equivalent, "
          "sets.intersects)");
  add_ext("cel.lib.ext.encoders", "encoders", 0,
          "Base64 encoding and decoding (base64.encode, base64.decode)");
  add_ext("cel.lib.ext.bindings", "bindings", 0,
          "Local variable bindings macro (cel.bind(var, init, expr))");
  add_ext("cel.lib.ext.comprev2", "two-var-comprehensions", 0,
          "Two-variable comprehensions (all, exists, existsOne, transformList, "
          "transformMap)");
  add_ext("cel.lib.ext.regex", "regex", 0,
          "RE2 regular expression extract/replace functions (regex.extract, "
          "regex.extractAll, regex.replace)");
  add_ext("cel.lib.ext.network", "network",
          cel::extensions::kNetworkExtensionLatestVersion,
          "IP address and CIDR helpers (ip, cidr, isIP, containsIP, masked)");
  add_ext("cel.lib.ext.protos", "protos", 0,
          "Protobuf extension field access macros (proto.getExt, proto.hasExt)");

  return metadata;
}

std::string GetMetadataJson() { return SerializeToJson(GetMetadata()); }

}  // namespace cel::playground
