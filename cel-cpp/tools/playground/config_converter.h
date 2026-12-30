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

#ifndef THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_CONFIG_CONVERTER_H_
#define THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_CONFIG_CONVERTER_H_

#include "absl/status/statusor.h"
#include "cel-cpp/env/config.h"
#include "cel-cpp/tools/playground/playground.pb.h"

namespace cel::playground {

// Converts a `cel::playground::EnvConfig` proto into a validated `cel::Config`.
absl::StatusOr<cel::Config> EnvConfigToCelConfig(const EnvConfig& env_config);

}  // namespace cel::playground

#endif  // THIRD_PARTY_CEL_CPP_TOOLS_PLAYGROUND_CONFIG_CONVERTER_H_
