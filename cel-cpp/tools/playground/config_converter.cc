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

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "cel-cpp/common/ast.h"
#include "cel-cpp/common/constant.h"
#include "cel-cpp/common/signature.h"
#include "cel-cpp/env/config.h"
#include "cel-cpp/env/type_info.h"
#include "cel-cpp/internal/lexis.h"
#include "cel-cpp/internal/status_macros.h"
#include "google/protobuf/struct.pb.h"

namespace cel::playground {
namespace {

constexpr int kMaxTypeDepth = 32;

absl::StatusOr<cel::Config::TypeInfo> ConvertProtoTypeInfo(
    const TypeInfo& proto_type, int depth = 0) {
  if (depth > kMaxTypeDepth) {
    return absl::InvalidArgumentError("Type nesting depth exceeds maximum");
  }
  if (proto_type.type_name().empty()) {
    return absl::InvalidArgumentError("TypeInfo 'type_name' must not be empty");
  }
  cel::Config::TypeInfo result;
  result.name = proto_type.type_name();
  result.is_type_param = proto_type.is_type_param();
  result.params.reserve(proto_type.params_size());
  for (const TypeInfo& param : proto_type.params()) {
    CEL_ASSIGN_OR_RETURN(cel::Config::TypeInfo converted_param,
                         ConvertProtoTypeInfo(param, depth + 1));
    result.params.push_back(std::move(converted_param));
  }
  return result;
}

absl::StatusOr<cel::Config::TypeInfo> ParseTypeSignatureToTypeInfo(
    absl::string_view signature) {
  CEL_ASSIGN_OR_RETURN(cel::TypeSpec type_spec, cel::ParseTypeSpec(signature));
  return cel::TypeSpecToTypeInfo(type_spec);
}

absl::StatusOr<int> ParseExtensionVersion(absl::string_view version_str) {
  version_str = absl::StripAsciiWhitespace(version_str);
  if (version_str.empty()) {
    return 0;
  }
  if (absl::EqualsIgnoreCase(version_str, "latest")) {
    return cel::Config::ExtensionConfig::kLatest;
  }
  int version = 0;
  if (!absl::SimpleAtoi(version_str, &version) || version < 0) {
    return absl::InvalidArgumentError(absl::StrCat(
        "Invalid extension version '", version_str,
        "': expected a non-negative integer or 'latest'"));
  }
  return version;
}

absl::StatusOr<cel::Constant> ConvertConstantValue(
    const cel::Config::TypeInfo& type_info,
    const google::protobuf::Value& value) {
  const std::string& type_name = type_info.name;
  if (type_name == "null_type") {
    if (value.kind_case() != google::protobuf::Value::kNullValue) {
      return absl::InvalidArgumentError(
          "Constant value for 'null_type' must be null");
    }
    return cel::Constant(nullptr);
  }
  if (type_name == "bool") {
    if (value.kind_case() == google::protobuf::Value::kBoolValue) {
      return cel::Constant(value.bool_value());
    }
    if (value.kind_case() == google::protobuf::Value::kStringValue) {
      bool b = false;
      if (absl::SimpleAtob(value.string_value(), &b)) {
        return cel::Constant(b);
      }
    }
    return absl::InvalidArgumentError(
        "Constant value for 'bool' must be a boolean");
  }
  if (type_name == "int") {
    if (value.kind_case() == google::protobuf::Value::kNumberValue) {
      double d = value.number_value();
      if (!std::isfinite(d) || std::trunc(d) != d ||
          d < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          d >= 9223372036854775808.0) {
        return absl::InvalidArgumentError(
            "Constant value for 'int' must be a finite 64-bit integer");
      }
      return cel::Constant(static_cast<int64_t>(d));
    }
    if (value.kind_case() == google::protobuf::Value::kStringValue) {
      int64_t v = 0;
      if (absl::SimpleAtoi(value.string_value(), &v)) {
        return cel::Constant(v);
      }
    }
    return absl::InvalidArgumentError(
        "Constant value for 'int' must be an integer or integer string");
  }
  if (type_name == "uint") {
    if (value.kind_case() == google::protobuf::Value::kNumberValue) {
      double d = value.number_value();
      if (!std::isfinite(d) || std::trunc(d) != d || d < 0.0 ||
          d >= 18446744073709551616.0) {
        return absl::InvalidArgumentError(
            "Constant value for 'uint' must be a non-negative 64-bit integer");
      }
      return cel::Constant(static_cast<uint64_t>(d));
    }
    if (value.kind_case() == google::protobuf::Value::kStringValue) {
      absl::string_view s = value.string_value();
      absl::ConsumeSuffix(&s, "u");
      uint64_t v = 0;
      if (absl::SimpleAtoi(s, &v)) {
        return cel::Constant(v);
      }
    }
    return absl::InvalidArgumentError(
        "Constant value for 'uint' must be a non-negative integer or string");
  }
  if (type_name == "double") {
    if (value.kind_case() == google::protobuf::Value::kNumberValue) {
      return cel::Constant(value.number_value());
    }
    if (value.kind_case() == google::protobuf::Value::kStringValue) {
      absl::string_view s = value.string_value();
      if (absl::EqualsIgnoreCase(s, "nan") ||
          absl::EqualsIgnoreCase(s, ".nan")) {
        return cel::Constant(std::numeric_limits<double>::quiet_NaN());
      }
      if (absl::EqualsIgnoreCase(s, "inf") ||
          absl::EqualsIgnoreCase(s, "+inf") ||
          absl::EqualsIgnoreCase(s, ".inf") ||
          absl::EqualsIgnoreCase(s, "+.inf")) {
        return cel::Constant(std::numeric_limits<double>::infinity());
      }
      if (absl::EqualsIgnoreCase(s, "-inf") ||
          absl::EqualsIgnoreCase(s, "-.inf")) {
        return cel::Constant(-std::numeric_limits<double>::infinity());
      }
      double d = 0.0;
      if (absl::SimpleAtod(s, &d)) {
        return cel::Constant(d);
      }
    }
    return absl::InvalidArgumentError(
        "Constant value for 'double' must be a number or numeric string");
  }
  if (type_name == "string") {
    if (value.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Constant value for 'string' must be a string");
    }
    return cel::Constant(cel::StringConstant(value.string_value()));
  }
  if (type_name == "bytes") {
    if (value.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Constant value for 'bytes' must be a string (base64 or raw)");
    }
    std::string decoded;
    if (absl::Base64Unescape(value.string_value(), &decoded)) {
      return cel::Constant(cel::BytesConstant(std::move(decoded)));
    }
    return cel::Constant(cel::BytesConstant(value.string_value()));
  }
  if (type_name == "google.protobuf.Duration" || type_name == "duration") {
    if (value.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Constant value for 'duration' must be a string (e.g. '30s')");
    }
    absl::Duration dur;
    if (!absl::ParseDuration(value.string_value(), &dur)) {
      return absl::InvalidArgumentError(absl::StrCat(
          "Failed to parse duration constant '", value.string_value(), "'"));
    }
    return cel::Constant(dur);
  }
  if (type_name == "google.protobuf.Timestamp" || type_name == "timestamp") {
    if (value.kind_case() != google::protobuf::Value::kStringValue) {
      return absl::InvalidArgumentError(
          "Constant value for 'timestamp' must be an RFC 3339 string");
    }
    absl::Time ts;
    std::string err;
    if (!absl::ParseTime(absl::RFC3339_full, value.string_value(), &ts, &err)) {
      return absl::InvalidArgumentError(absl::StrCat(
          "Failed to parse timestamp constant '", value.string_value(),
          "': ", err));
    }
    return cel::Constant(ts);
  }
  return absl::InvalidArgumentError(absl::StrCat(
      "Constant values are not supported for variable type '", type_name, "'"));
}

absl::StatusOr<cel::Config::TypeInfo> ParseTypeDeclarationParam(
    absl::string_view param) {
  param = absl::StripAsciiWhitespace(param);
  absl::string_view name = param;
  if (!absl::ConsumePrefix(&name, "~")) {
    return absl::InvalidArgumentError(absl::StrCat(
        "Type parameter '", param, "' must start with '~' (e.g. '~T')"));
  }
  if (name.empty() || !cel::internal::LexisIsIdentifier(name)) {
    return absl::InvalidArgumentError(absl::StrCat(
        "Type parameter '", param, "' is not a valid CEL identifier"));
  }
  return cel::Config::TypeInfo{.name = std::string(name),
                               .is_type_param = true};
}

}  // namespace

absl::StatusOr<cel::Config> EnvConfigToCelConfig(const EnvConfig& env_config) {
  cel::Config config;

  if (!env_config.name().empty()) {
    config.SetName(env_config.name());
  }
  if (!env_config.context_variable().empty()) {
    config.SetContextType(env_config.context_variable());
  }

  // Container
  if (env_config.has_container()) {
    const ContainerConfig& proto_container = env_config.container();
    cel::Config::ContainerConfig container;
    container.name = proto_container.name();
    container.abbreviations.assign(proto_container.abbreviations().begin(),
                                   proto_container.abbreviations().end());
    container.aliases.reserve(proto_container.aliases_size());
    for (const ContainerConfig::Alias& alias : proto_container.aliases()) {
      container.aliases.push_back(
          {.alias = alias.alias(), .qualified_name = alias.qualified_name()});
    }
    config.SetContainerConfig(std::move(container));
  }

  // Extensions
  for (const ExtensionConfig& ext : env_config.extensions()) {
    if (ext.name().empty()) {
      return absl::InvalidArgumentError("Extension name must not be empty");
    }
    CEL_ASSIGN_OR_RETURN(int version, ParseExtensionVersion(ext.version()));
    CEL_RETURN_IF_ERROR(config.AddExtensionConfig(ext.name(), version));
  }

  // Standard library config
  if (env_config.has_stdlib()) {
    const StandardLibraryConfig& proto_stdlib = env_config.stdlib();
    cel::Config::StandardLibraryConfig stdlib;
    stdlib.disable = proto_stdlib.disabled();
    stdlib.disable_macros = proto_stdlib.disable_macros();
    for (const std::string& m : proto_stdlib.include_macros()) {
      stdlib.included_macros.insert(m);
    }
    for (const std::string& m : proto_stdlib.exclude_macros()) {
      stdlib.excluded_macros.insert(m);
    }
    for (const FunctionSelector& fn : proto_stdlib.include_functions()) {
      if (fn.name().empty()) {
        return absl::InvalidArgumentError(
            "stdlib.include_functions entry must have a non-empty name");
      }
      if (fn.overload_ids().empty()) {
        stdlib.included_functions.insert({fn.name(), ""});
      } else {
        for (const std::string& id : fn.overload_ids()) {
          stdlib.included_functions.insert({fn.name(), id});
        }
      }
    }
    for (const FunctionSelector& fn : proto_stdlib.exclude_functions()) {
      if (fn.name().empty()) {
        return absl::InvalidArgumentError(
            "stdlib.exclude_functions entry must have a non-empty name");
      }
      if (fn.overload_ids().empty()) {
        stdlib.excluded_functions.insert({fn.name(), ""});
      } else {
        for (const std::string& id : fn.overload_ids()) {
          stdlib.excluded_functions.insert({fn.name(), id});
        }
      }
    }
    CEL_RETURN_IF_ERROR(config.SetStandardLibraryConfig(stdlib));
  }

  // Declared opaque types
  for (const TypeDeclaration& proto_type : env_config.types()) {
    if (!proto_type.kind().empty() && proto_type.kind() != "opaque") {
      return absl::InvalidArgumentError(absl::StrCat(
          "Unsupported type kind '", proto_type.kind(),
          "': only 'opaque' is supported"));
    }
    cel::Config::TypeConfig type_config;
    type_config.kind = cel::Config::TypeConfig::Kind::kOpaque;
    type_config.type_info.name = proto_type.name();
    type_config.type_info.params.reserve(proto_type.params_size());
    for (const std::string& param : proto_type.params()) {
      CEL_ASSIGN_OR_RETURN(cel::Config::TypeInfo parsed_param,
                           ParseTypeDeclarationParam(param));
      type_config.type_info.params.push_back(std::move(parsed_param));
    }
    CEL_RETURN_IF_ERROR(config.AddTypeConfig(type_config));
  }

  // Variables
  for (const VariableConfig& proto_var : env_config.variables()) {
    if (proto_var.name().empty()) {
      return absl::InvalidArgumentError("Variable name must not be empty");
    }
    if (!proto_var.type().empty() && proto_var.has_type_info()) {
      return absl::InvalidArgumentError(absl::StrCat(
          "Variable '", proto_var.name(),
          "' cannot specify both 'type' and 'type_info'"));
    }
    cel::Config::VariableConfig var_config;
    var_config.name = proto_var.name();
    var_config.description = proto_var.description();
    if (!proto_var.type().empty()) {
      CEL_ASSIGN_OR_RETURN(var_config.type_info,
                           ParseTypeSignatureToTypeInfo(proto_var.type()));
    } else if (proto_var.has_type_info()) {
      CEL_ASSIGN_OR_RETURN(var_config.type_info,
                           ConvertProtoTypeInfo(proto_var.type_info()));
    } else {
      return absl::InvalidArgumentError(absl::StrCat(
          "Variable '", proto_var.name(), "' must specify 'type' or 'type_info'"));
    }

    if (proto_var.has_constant_value() &&
        proto_var.constant_value().kind_case() !=
            google::protobuf::Value::KIND_NOT_SET) {
      CEL_ASSIGN_OR_RETURN(
          var_config.value,
          ConvertConstantValue(var_config.type_info,
                               proto_var.constant_value()));
    }
    CEL_RETURN_IF_ERROR(config.AddVariableConfig(var_config));
  }

  // Functions
  for (const FunctionConfig& proto_fn : env_config.functions()) {
    if (proto_fn.name().empty()) {
      return absl::InvalidArgumentError("Function name must not be empty");
    }
    cel::Config::FunctionConfig fn_config;
    fn_config.name = proto_fn.name();
    fn_config.description = proto_fn.description();
    fn_config.overload_configs.reserve(proto_fn.overloads_size());
    int overload_index = 0;
    for (const FunctionOverloadConfig& proto_overload : proto_fn.overloads()) {
      cel::Config::FunctionOverloadConfig overload;
      overload.overload_id = proto_overload.id();
      overload.examples.assign(proto_overload.examples().begin(),
                               proto_overload.examples().end());
      if (!proto_overload.signature().empty()) {
        if (!proto_overload.target().empty() || !proto_overload.args().empty()) {
          return absl::InvalidArgumentError(absl::StrCat(
              "Function '", proto_fn.name(),
              "' overload cannot specify 'signature' together with 'target' or 'args'"));
        }
        CEL_ASSIGN_OR_RETURN(
            cel::ParsedFunctionOverload parsed,
            cel::ParseFunctionSignature(proto_overload.signature()));
        if (parsed.function_name != proto_fn.name()) {
          return absl::InvalidArgumentError(absl::StrCat(
              "Function overload signature name '", parsed.function_name,
              "' does not match function name '", proto_fn.name(), "'"));
        }
        overload.is_member_function = parsed.is_member;
        if (overload.overload_id.empty()) {
          overload.overload_id = proto_overload.signature();
        }
        if (!parsed.signature_type.has_function()) {
          return absl::InvalidArgumentError(absl::StrCat(
              "Invalid function signature '", proto_overload.signature(), "'"));
        }
        for (const cel::TypeSpec& arg :
             parsed.signature_type.function().arg_types()) {
          CEL_ASSIGN_OR_RETURN(cel::Config::TypeInfo arg_info,
                               cel::TypeSpecToTypeInfo(arg));
          overload.parameters.push_back(std::move(arg_info));
        }
      } else {
        if (!proto_overload.target().empty()) {
          CEL_ASSIGN_OR_RETURN(
              cel::Config::TypeInfo target_info,
              ParseTypeSignatureToTypeInfo(proto_overload.target()));
          overload.is_member_function = true;
          overload.parameters.push_back(std::move(target_info));
        }
        for (const std::string& arg_sig : proto_overload.args()) {
          CEL_ASSIGN_OR_RETURN(cel::Config::TypeInfo arg_info,
                               ParseTypeSignatureToTypeInfo(arg_sig));
          overload.parameters.push_back(std::move(arg_info));
        }
        if (overload.overload_id.empty()) {
          overload.overload_id =
              absl::StrCat(proto_fn.name(), "_overload_", overload_index);
        }
      }
      if (proto_overload.return_type().empty()) {
        return absl::InvalidArgumentError(absl::StrCat(
            "Function '", proto_fn.name(),
            "' overload must specify 'return_type'"));
      }
      CEL_ASSIGN_OR_RETURN(
          overload.return_type,
          ParseTypeSignatureToTypeInfo(proto_overload.return_type()));
      fn_config.overload_configs.push_back(std::move(overload));
      ++overload_index;
    }
    CEL_RETURN_IF_ERROR(config.AddFunctionConfig(fn_config));
  }

  return config;
}

}  // namespace cel::playground
