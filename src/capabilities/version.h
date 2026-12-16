#pragma once

// The version of the capabilities schema, and the rule for whether a reader
// built against one version can read a document written at another.

#include <stdint.h>

namespace capabilities {

struct SchemaVersion {
  uint8_t major;
  uint8_t minor;
};

// The schema version this build of the library reads and writes.
constexpr SchemaVersion kSchemaVersion = {0, 1};

// True if a reader at `reader` can read a document written at `document`.
// Same major version is required. Before 1.0 every minor version may break
// compatibility, so major 0 also requires the same minor version.
bool canRead(SchemaVersion reader, SchemaVersion document);

}  // namespace capabilities
