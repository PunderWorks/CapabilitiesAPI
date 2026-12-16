#include "capabilities/version.h"

namespace capabilities {

bool canRead(SchemaVersion reader, SchemaVersion document) {
  if (reader.major != document.major) return false;
  if (reader.major == 0) return reader.minor == document.minor;
  return true;
}

}  // namespace capabilities
