/*
 * ps5-cec2pad - the system calls and layouts this project uses, with their source.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The SDK's stub libraries (sce_stubs/libScePad.c, libSceUserService.c) export
 * these names but carry no prototypes. The signatures come from:
 *   [SDL] ps5-payload-dev/SDL src/joystick/ps5/SDL_ps5joystick.h, SDL_ps5joystick.c
 *         and src/video/ps5/SDL_ps5remote.c at ee4c47dc0d61
 *   [DL]  griches/PS5_DevLoop payload/main.c at 118000a73dc7 (firmware 13.60)
 * None of it is confirmed on firmware 14.40.
 */
#ifndef C2P_PAD_API_H
#define C2P_PAD_API_H

#include <stddef.h>
#include <stdint.h>

/* [SDL] SDL_ps5joystick.h: PS5_USER_ID_SYSTEM, PS5_PAD_PORT_TYPE_*,
 * PS5_PAD_ERROR_ALREADY_OPENED. The same user and port are used by PS5LM
 * (scePadOpen(0xFF, 16, 0, nullptr)) and Jelly5 (app/src/nuvio_input.c). */
#define PAD_USER_SYSTEM 0xff
#define PAD_PORT_STANDARD 0
#define PAD_PORT_REMOTE 16
#define PAD_ERROR_ALREADY_OPENED 0x80920004u
/* [SDL] SDL_ps5remote.c: accepted from sceUserServiceInitialize (already done). */
#define USER_SERVICE_ALREADY_INITIALIZED 0x80960003u

/* One pad sample, 120 bytes. Field names and order: [DL] pad_data_t, which agrees
 * with [SDL] PS5_PadData on every offset asserted below. */
typedef struct pad_touch
{
    uint16_t x;
    uint16_t y;
    uint8_t id;
    uint8_t reserved[3];
} pad_touch_t;

typedef struct pad_data
{
    uint32_t buttons;
    uint8_t lx, ly, rx, ry;
    uint8_t l2, r2;
    uint8_t reserved0[2];
    float orientation[4];
    float acceleration[3];
    float angular_velocity[3];
    uint8_t touch_count;
    uint8_t reserved1[7];
    pad_touch_t touch[2];
    uint8_t connected;
    uint8_t reserved2[3];
    uint64_t timestamp;
    uint8_t extension[16];
    uint8_t connected_count;
    uint8_t reserved3[15];
} pad_data_t;

/* Where the remote's key code is: [SDL] unknown[PS5_REMOTE_KEY_OFFSET = 3], and
 * Jelly5 app/src/nuvio_input.c, bytes[0x6c]. */
#define PAD_REMOTE_CODE_OFFSET 0x6c

_Static_assert(sizeof(pad_data_t) == 120, "the pad sample is 120 bytes");
_Static_assert(offsetof(pad_data_t, connected) == 0x4c, "connected");
_Static_assert(offsetof(pad_data_t, timestamp) == 0x50, "timestamp");
_Static_assert(offsetof(pad_data_t, connected_count) == 0x68, "connected count");
_Static_assert(offsetof(pad_data_t, reserved3) + 3 == PAD_REMOTE_CODE_OFFSET, "remote key code");

/* AddDevice's parameter block: [DL] add_device_param_t. The last six words are
 * unknown there too; the bridge logs them raw. */
typedef struct add_device_param
{
    int32_t size;
    int32_t user_id;
    int32_t unknown[6];
} add_device_param_t;

/* [SDL] */
int scePadInit(void);
int scePadOpen(int user_id, int type, int index, void *param);
int scePadGetHandle(int user_id, int type, int index);
int scePadReadState(int handle, void *data);
int scePadClose(int handle);
int sceUserServiceInitialize(void *param);
int sceUserServiceGetLoginUserIdList(int user_id[4]);
/* Declared in cobanov/PS5LM ps5/app/usb_input.cpp. */
int sceUserServiceGetInitialUser(int *user_id);

/* [DL] */
int32_t scePadSetProcessPrivilege(int32_t privilege);
int32_t scePadVirtualDeviceAddDevice(void *param, int32_t device_type);
int32_t scePadVirtualDeviceInsertData(int32_t handle, const void *data);
int32_t scePadVirtualDeviceDeleteDevice(int32_t handle);
int sceUserServiceGetForegroundUser(int *user_id);

#endif
