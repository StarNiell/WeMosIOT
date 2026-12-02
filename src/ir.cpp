// ir.cpp - infrared receiver (code learning) and transmitter,
// based on the IRremoteESP8266 library.
//
// Hardware (pins in defaults.h):
//   receiver     demodulating module (VS1838B, TSOP382xx...) powered at
//                3.3 V, output on PIN_IR_RECV
//   transmitter  infrared LED driven by an NPN transistor whose base is
//                connected to PIN_IR_SEND (with a pull-down resistor)
//
// Current stage (hardware check):
//   - every frame received is described on the serial monitor: protocol
//     (when recognised), bits, number of raw timings and a fingerprint of
//     the code, so that different buttons can be compared;
//   - irSendTest() sends a fixed NEC code. With the receiver in front of
//     the LED the same code shows up in the log.
#include "ir.h"

#include "defaults.h"
#include "log.h"

#if CFG_INFRARED_ENABLED

#include <IRremoteESP8266.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>

// Shorter frames are treated as noise.
static const uint16_t MIN_FRAME_TIMINGS = 12;

// Fixed code of the transmitter check: NEC, 32 bits.
static const uint64_t TEST_CODE = 0x20DF10EFULL;

// save_buffer = true: each frame is copied as soon as it is complete and
// the receiver is re-armed at once, so a long frame is not overwritten
// while it is being decoded.
static IRrecv s_recv(PIN_IR_RECV, IR_CAPTURE_BUFFER, IR_CAPTURE_TIMEOUT_MS, true);
static IRsend s_send(PIN_IR_SEND);
static decode_results s_results;

void irBegin() {
  s_send.begin();                                // LED pin as output, LED off
  s_recv.setUnknownThreshold(MIN_FRAME_TIMINGS);
  s_recv.enableIRIn();
  LOG("Infrared ready (receiver GPIO%d, transmitter GPIO%d)", PIN_IR_RECV, PIN_IR_SEND);
}

void irLoop() {
  // decode() re-arms the receiver by itself (save buffer in use).
  if (!s_recv.decode(&s_results)) return;

  const uint16_t timings = s_results.rawlen > 0 ? s_results.rawlen - 1 : 0;
  const String protocol = typeToString(s_results.decode_type, s_results.repeat);
  const String code     = resultToHexidecimal(&s_results);
  LOG("IR received: %s, %u bits, %u timings, code %s%s",
      protocol.c_str(), (unsigned)s_results.bits, (unsigned)timings, code.c_str(),
      s_results.overflow ? " - TRUNCATED, frame longer than the buffer" : "");
}

bool irSendTest() {
  LOG("IR test: sending NEC 0x%08lX", (unsigned long)TEST_CODE);
  s_send.sendNEC(TEST_CODE, kNECBits);
  return true;
}

#else  // CFG_INFRARED_ENABLED

void irBegin() {}
void irLoop() {}
bool irSendTest() { return false; }

#endif  // CFG_INFRARED_ENABLED
