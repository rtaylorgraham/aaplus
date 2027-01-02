/* cars.h - the two IHU builds we know, and where in each DIMManager.exe the pieces are.
 *
 * Shared by the helper (hud/helper.c), which draws, and by the loader (src/hud.c), which identifies the car
 * by reading DIMManager's PE header CROSS-PROCESS and then walks to the EventHandler object to hook it. One
 * source of truth for both. The addresses were read out of the two DIMManager.exe builds; the 3.2 is proven
 * on the road, the 3.0 has not run yet (the loader gates on the window vtable, so a wrong walk writes
 * nothing). Only the loader uses the first few fields; the helper uses them all. */
#pragma once
#include <ihu/ihu.h>

typedef struct {
  u32 stamp, code_size, code_sum;                      /* of the file's header; how long its code is, from 0x11000, and the CRC-32 of that */
  u32 service, data, window_table, handler_table;      /* where the two objects are kept; what the objects of the way to the event thread begin with */
  u32 draw, area, forget, connected, find, read;
  u32 pictures, queue;                                 /* where the data's object has the one that keeps the drawn signs, and the list of those to be drawn */
  u32 make[5], drop[5], make_head, make_items, drop_items;     /* sign, pictures, road, exit, lanes */
  u32 bool_at, int_at, string_at, set_string, event_make, event_post;      /* the program's slots for these of other libraries */
} program;

static const program programs[2] = {
  { 0x60F0631F, 0x82D70, 0x6B0DACAB, 0x165244, 0x165724, 0x96864, 0x94B2C, 0x160B8, 0x15E1C, 0x16128, 0x23754, 0x37E28, 0x3804C, 0x90, 0x94,    /* an IHU 3.2 */
    { 0x1C3E4, 0x1CEC8, 0x1D230, 0x1DB40, 0x1E120 }, { 0x16ADC, 0x16BD8, 0x16CD8, 0x16E38, 0x16F38 }, 0x1A8E0, 0x1AAD8, 0x166E8,
    0xBD0D4, 0xBD0DC, 0xBD0E4, 0xBD12C, 0xBD45C, 0xBD470 },
  { 0x5D6FEC01, 0x7FE48, 0xA3A0A4D4, 0x160A4C, 0x160F2C, 0x9395C, 0x91B6C, 0x15C4C, 0x159B0, 0x15CBC, 0x23044, 0x34EC4, 0x350E8, 0x8C, 0x90,    /* an IHU 3.0 */
    { 0x1BF88, 0x1CA6C, 0x1CDD4, 0x1D6E4, 0x1DCC4 }, { 0x16670, 0x1676C, 0x1686C, 0x169CC, 0x16ACC }, 0x1A484, 0x1A67C, 0x1627C,
    0xB90D4, 0xB90DC, 0xB90E4, 0xB912C, 0xB944C, 0xB9460 },
};

/* the object walk (same in both builds): the service object holds the window at +0x30, the window holds the
 * EventHandler at +0x04, and a live handler has a non-zero word at +444. DIMManager code is from 0x11000. */
#define HUD_WINDOW_OFF  0x30
#define HUD_HANDLER_OFF 0x04
#define HUD_H444_OFF    444
#define HUD_CODE_LO     0x11000u
