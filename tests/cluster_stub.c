/* cluster_stub.c - for tests/emulate.py: the driver display's decoder and surface are functions written there, found by their names */
#include "cluster.h"

#define CALL(name) ((int (*)())(void *)GetProcAddressW(LoadLibraryW(L"cluster_test.dll"), L##name))
int clusterdec_open(void) { return CALL("test_dec_open")(); }
int clusterdec_push(const u8 *p, u32 n, cluster_picture *out)
{
  static u8 planes[832 * 480 * 3 / 2];                 /* plane.c reads it */
  static u32 dot;                                      /* one bright point, elsewhere in another picture */
  planes[dot] = 0; dot = n > 5 ? 80 + p[5] * 97 % 640 + (p[5] * 37 % 270 + 40) * 832 : 80;
  if (n > 5) for (int r = 0; r < 480; r++) if (r < 32 || r >= 416 || r == 100) planes[r * 832 + 90] = (u8)(16 + p[5] % 7 * 4);      /* under the car's frame, and one row that is seen */
  if (n > 2500) for (int r = 200; r < 300; r++) for (int x = 0; x < 800; x++) planes[r * 832 + x] = (u8)(40 + ((x + r + p[5] * 3) >> 3 & 7) * 12);      /* a fifth of it moves */
  if (n > 3500) for (int r = 110; r < 400; r++) for (int x = 0; x < 800; x++) planes[r * 832 + x] = (u8)(40 + ((x + r + p[5] * 8) >> 3 & 7) * 12);      /* more than half of it, each point */
  if (n > 2250 && n <= 2500) for (int r = 110; r < 400; r++) for (int x = 0; x < 800; x += n > 2450 ? 1 : 5) planes[r * 832 + x] = (u8)(80 + (x + r + p[5]) % 3);      /* it stands still and trembles, as a film does: a fifth of its points by a step or two, or each */
  planes[80] = 200; planes[dot] = 235;
  out->y = planes; out->u = planes + 832 * 480; out->v = out->u + 416 * 240; out->y_row = 832; out->uv_row = 416; out->w = 800; out->h = 480;
  return CALL("test_dec_push")(p, n);
}
void clusterdec_close(void) { CALL("test_dec_close")(); }
int clusterout_open(void) { return CALL("test_out_open")(); }
int clusterout_draw(const cluster_picture *p, int x, int y, int w, int h) { return p->w == 800 && p->h == 480 && CALL("test_out_draw")(x, y, w, h); }
void clusterout_close(void) { CALL("test_out_close")(); }
void clusterout_dare(void) { }
int clusterout_held(void) { return 0; }
