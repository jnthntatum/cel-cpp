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

#ifndef THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_ENGINE_H_
#define THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_ENGINE_H_

#include <string>

#include "absl/strings/string_view.h"
#include "cel-cpp/tools/playground/playground.pb.h"

namespace cel::playground {

// Compiles (and optionally evaluates) a CEL expression using the environment
// configuration and runtime bindings specified in `request`.
EvaluateResponse Evaluate(const EvaluateRequest& request);

// JSON entrypoint accepting a JSON-encoded `EvaluateRequest` and returning
// a JSON-encoded `EvaluateResponse`.
std::string EvaluateJson(absl::string_view request_json);

// Returns metadata describing all standard CEL extensions registered in the
// playground engine (names, aliases, latest versions, descriptions).
MetadataResponse GetMetadata();

// JSON entrypoint returning a JSON-encoded `MetadataResponse`.
std::string GetMetadataJson();

}  // namespace cel::playground

#endif  // THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_ENGINE_H_
