/* Copyright (c) 2026 Magnominus
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef ARQ_GBA_DECODE_H
#define ARQ_GBA_DECODE_H

// The instruction decoder is Arqulators' (cpu/arm), with the Wii U Virtual Console's calls let by.

#include "arm.h"

void decodeArm(struct Inst*, uint32_t address, uint32_t opcode);
void decodeThumb(struct Inst*, uint32_t address, uint16_t opcode);

bool instEndsBlock(const struct Inst*);

#endif
