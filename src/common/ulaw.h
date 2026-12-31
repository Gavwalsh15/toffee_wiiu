#pragma once
// G.711 mu-law: one byte per 16-bit sample, with a step that grows with the sample.
#include "wire_limits.h"
#include <stddef.h>
#include <stdint.h>

#define ULAW_BLOCK_BYTES (AUDIO_CHUNK_BYTES / 2u)
#define ULAW_BIAS 132
#define ULAW_MAX 32635
// A block carries these bits flipped, as in A-law.
#define ULAW_BLOCK_FLIP 0x55

static inline uint8_t ulaw_encode(int16_t sample)
{
    const int sign = sample < 0 ? 0x80 : 0;
    int magnitude = sign ? -sample : sample;
    magnitude = (magnitude > ULAW_MAX ? ULAW_MAX : magnitude) + ULAW_BIAS;
    int exponent = 7;
    while (exponent && magnitude < 128 << exponent)
        --exponent;
    return (uint8_t)~(sign | exponent << 4 | ((magnitude >> (exponent + 3)) & 15));
}

static inline int16_t ulaw_decode(uint8_t code)
{
    code = (uint8_t)~code;
    const int magnitude = ((((code & 15) << 3) + ULAW_BIAS) << ((code >> 4) & 7)) - ULAW_BIAS;
    return (int16_t)(code & 0x80 ? -magnitude : magnitude);
}

static inline void ulaw_encode_block(const uint8_t* pcm, uint8_t* out)
{
    for (size_t i = 0; i < ULAW_BLOCK_BYTES; ++i)
        out[i] = ulaw_encode((int16_t)(pcm[2 * i] | pcm[2 * i + 1] << 8)) ^ ULAW_BLOCK_FLIP;
}

static inline void ulaw_decode_block(const uint8_t* in, uint8_t* pcm)
{
    for (size_t i = 0; i < ULAW_BLOCK_BYTES; ++i)
    {
        const uint16_t sample = (uint16_t)ulaw_decode(in[i] ^ ULAW_BLOCK_FLIP);
        pcm[2 * i] = (uint8_t)sample;
        pcm[2 * i + 1] = (uint8_t)(sample >> 8);
    }
}
