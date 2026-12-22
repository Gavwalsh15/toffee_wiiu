#pragma once

#define MAX_USB_PAYLOAD 65536u
#define DRH_CHUNK_COUNT 5u
#define DRH_RECORD_HEADER_SIZE 5u
#define DRH_RECORD_OVERHEAD (DRH_RECORD_HEADER_SIZE + 4u * DRH_CHUNK_COUNT)
#define MAX_CHUNK_SIZE (MAX_USB_PAYLOAD - DRH_RECORD_OVERHEAD)
#define MAX_VIDEO_PACKET_PAYLOAD 1400u

#define MAX_OUTSTANDING_RECORDS 3u
#define AUDIO_CHUNK_BYTES 960u

enum {
    STREAM_BEGIN = 1,
    VIDEO_FRAME = 2,
    STREAM_END = 3,
    VIBRATE = 6,          // u32 LE duration in ms
    AUDIO_DATA_ADPCM = 7,
    PAIR_RESET = 8,
    GAMEPAD_BRIGHTNESS = 9,
    ANTENNA_SELECT = 10,  // u32 LE, ANTENNA_ONBOARD or ANTENNA_EXTERNAL
};
#define GAMEPAD_BRIGHTNESS_MIN 1u
#define GAMEPAD_BRIGHTNESS_MAX 5u
#define PAIR_RESET_MAGIC 0x52494150u /* "PAIR" */
#define PAIR_RESET_BYTES 8u

/* The antenna a bridge uses, in ANTENNA_SELECT and in the fourth byte of BRIDGE_STATE. */
#define ANTENNA_FIXED 0u /* the board has no switch, or the firmware cannot set it */
#define ANTENNA_ONBOARD 1u
#define ANTENNA_EXTERNAL 2u

