// SPDX-License-Identifier: MIT
#pragma once

#include "common/paths.h"
#include "common/result.h"

namespace lr::pipeline {

// The pipeline deletes whole folders under the data root (game/, work/generated/, work/build/). Call this before any
// stage runs: a root where one of them already holds files that are not ours is refused, untouched. A root is ours
// when it has our marker (<root>/.legacyrecomp, written here on success) or, for installs made before the marker
// existed, work/state.toml or game/.extracted.
Result<void> claim_data_root(const DataPaths& paths);

}  // namespace lr::pipeline
