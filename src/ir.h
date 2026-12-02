// ir.h - infrared receiver (code learning) and transmitter.
#pragma once
#include <Arduino.h>

void irBegin();               // configure receiver and transmitter
void irLoop();                // collect the frames received

// Hardware check of the transmitter: sends a fixed code.
// Returns false when infrared is not enabled in this firmware.
bool irSendTest();
