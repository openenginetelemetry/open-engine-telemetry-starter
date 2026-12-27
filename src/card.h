// The SD card, written by a task of its own: a card can stop for a moment to tidy itself, and the sensors must not wait for it.
#pragma once
#include <Arduino.h>

void beginCard();
/** Samples wait in a queue. When it is full the oldest is dropped, and the log says how many were. */
void toCard(uint8_t stream, uint32_t ms, const double *values, size_t count);
void markOnCard(uint32_t ms);
