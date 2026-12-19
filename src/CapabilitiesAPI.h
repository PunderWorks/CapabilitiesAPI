#pragma once

// Umbrella header for the Arduino IDE (library.properties `includes`).
// PlatformIO users can include the headers under capabilities/ directly.
// CAN through PunderCAN: include capabilities/pundercan/exchange.h as well.

#include "capabilities/board.h"
#include "capabilities/board_link.h"
#include "capabilities/can_client_port.h"
#include "capabilities/checksum.h"
#include "capabilities/client.h"
#include "capabilities/line_reader.h"
#include "capabilities/line_writer.h"
#include "capabilities/protocol.h"
#include "capabilities/reply.h"
#include "capabilities/request.h"
#include "capabilities/text.h"

#ifdef ARDUINO
#include "capabilities/arduino/stream_board.h"
#include "capabilities/arduino/stream_client.h"
#endif
