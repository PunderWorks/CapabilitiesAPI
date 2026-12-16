// Prints the capabilities schema version this build of the library speaks.
// CI compiles this sketch for the ESP32-S3, the ESP32-C3 and the Arduino Uno
// to prove the library builds on each.

#include <CapabilitiesAPI.h>

void setup() {
  Serial.begin(115200);
  Serial.print(F("Capabilities schema "));
  Serial.print(capabilities::kSchemaVersion.major);
  Serial.print('.');
  Serial.println(capabilities::kSchemaVersion.minor);
}

void loop() {}
