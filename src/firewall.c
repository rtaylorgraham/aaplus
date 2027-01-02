/* firewall.c - leave for our own connections (Windows Filtering Platform of Windows CE 7). The service has this file as well.
 *
 * From Homebrew (SPAppstore), where it runs on a car. The rule is a *hard* permit (flag 8, FWPM_FILTER_FLAG_CLEAR_ACTION_RIGHT):
 * without that flag a block of the unit's own still wins and connect says 10013. The session is a dynamic one: the rule is there
 * as long as the program runs, and nothing of it stays behind. fwpuclnt.dll is a part of the system and looked up while running. */
#include "unit.h"

typedef struct { u32 a; u16 b, c; u8 d[8]; } fw_guid;
typedef struct { u32 type; union { u32 u; const void *p; } v; } fw_value;               /* 1 uint8, 2 uint16, 4 pointer to uint64 */
typedef struct { fw_guid field; u32 match; fw_value value; } fw_cond;                   /* match 0: equal */
typedef struct {
  fw_guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 blob[2];
  fw_guid layer, sublayer; fw_value weight; u32 nconds; fw_cond *conds; u32 action; fw_guid callout;
  u32 pad; u32 context[4]; void *reserved; u32 pad2; u32 id[2]; fw_value effective;
} fw_filter;
typedef struct { fw_guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 blob[2]; u16 weight, pad; } fw_sublayer;
typedef struct { fw_guid key; const wchar_t *name, *text; u32 flags, wait, pid; const void *sid; const wchar_t *user; BOOL kernel; } fw_session;
typedef char fw_check[sizeof(fw_cond) == 28 && sizeof(fw_filter) == 152 && sizeof(fw_sublayer) == 44 && sizeof(fw_session) == 48 &&
                      offsetof(fw_filter, weight) == 72 && offsetof(fw_filter, action) == 88 && offsetof(fw_filter, id) == 136 ? 1 : -1];

static const fw_guid LAYER_CONNECT_V4 = { 0xc38d57d1, 0x05a7, 0x4c33, { 0x90, 0x4f, 0x7f, 0xbc, 0xee, 0xe6, 0x0e, 0x82 } };
static const fw_guid LAYER_ACCEPT_V4 = { 0xe1cd9fe7, 0xf4b5, 0x4273, { 0x96, 0xc0, 0x59, 0x2e, 0x48, 0x7b, 0x86, 0x50 } };
static const fw_guid COND_LOCAL_PORT = { 0x0c1ba1af, 0x5765, 0x453f, { 0xaf, 0x22, 0xa8, 0xf7, 0x91, 0xac, 0x77, 0x5b } };
static const fw_guid COND_PROTOCOL = { 0x3971ef2b, 0x623e, 0x4f9a, { 0x8c, 0xb1, 0x6e, 0x79, 0xb8, 0x06, 0xb9, 0xa7 } };
static const fw_guid COND_REMOTE_PORT = { 0xc35a604d, 0xd22b, 0x4e1a, { 0x91, 0xb4, 0x68, 0xf6, 0x74, 0xee, 0x67, 0x4b } };
/* A sublayer belongs to the session that made it: a rule of another session is refused there (0x8032000C). So all rules of a program are
 * in one session, and the app and the service have a sublayer each. */
static fw_guid sublayer = { 0x5d0b7c46, 0x93e1, 0x4a58, { 0xb7, 0x21, 0x41, 0x41, 0x50, 0x52, 0x4f, 0xda } };
void firewall_service(void) { sublayer.d[7] = 0xdb; }

/* incoming: connections to our port; 2: what goes out from our port; 0: those we make to this port of others. protocol 6 TCP, 17 UDP. 0: the rule is in force */
int firewall_rule(int incoming, int protocol, int port)
{
  typedef DWORD (*open_fn)(const wchar_t *, u32, void *, const void *, HANDLE *);
  typedef DWORD (*close_fn)(HANDLE);
  typedef DWORD (*layer_fn)(HANDLE, const fw_sublayer *, void *);
  typedef DWORD (*filter_fn)(HANDLE, const fw_filter *, void *, void *);
  static const u32 high[2] = { 0xffffffffu, 0xffffffffu };
  static const wchar_t name[] = L"AAProdigy";
  static HANDLE engine;                                /* open: the rules below are in force */
  static filter_fn add_rule;
  static u32 have[24]; static int count;
  u32 key = (u32)incoming << 30 | (u32)(protocol << 16 | port);
  DWORD e;
  for (int i = 0; i < count; i++) if (have[i] == key) return 0;
  if (count == (int)(sizeof have / sizeof *have)) return -1;
  if (!engine) {
    HANDLE d = dll_load("fwpuclnt.dll");
    open_fn open_it = dll_function(d, "FwpmEngineOpen0");
    close_fn close_it = dll_function(d, "FwpmEngineClose0");
    layer_fn add_layer = dll_function(d, "FwpmSubLayerAdd0");
    add_rule = dll_function(d, "FwpmFilterAdd0");
    if (!open_it || !close_it || !add_layer || !add_rule) return -1;
    static fw_session session;
    static fw_sublayer layer;
    memset(&session, 0, sizeof session); memset(&layer, 0, sizeof layer);
    session.name = session.text = name; session.flags = 1;     /* dynamic */
    e = open_it(0, 10, 0, &session, &engine);
    if (e) { engine = 0; LOGE("[net] the firewall cannot be spoken to: %x", e); return (int)e; }
    layer.key = sublayer; layer.name = layer.text = name; layer.weight = 0xffff;
    e = add_layer(engine, &layer, 0);
    if (e && e != 0x80320009u) {                       /* that one: there already */
      LOGE("[net] the firewall takes no rules of ours: %x", e);
      close_it(engine); engine = 0;
      return (int)e;
    }
  }
  static fw_filter rule;
  static fw_cond when[2];
  u32 id[2] = { 0, 0 };
  memset(&rule, 0, sizeof rule); memset(when, 0, sizeof when);
  when[0].field = COND_PROTOCOL; when[0].value.type = 1; when[0].value.v.u = (u32)protocol;
  when[1].field = incoming ? COND_LOCAL_PORT : COND_REMOTE_PORT; when[1].value.type = 2; when[1].value.v.u = (u32)port;
  rule.name = rule.text = name;
  rule.flags = 8;
  rule.layer = incoming == 1 ? LAYER_ACCEPT_V4 : LAYER_CONNECT_V4; rule.sublayer = sublayer;
  rule.weight.type = 4; rule.weight.v.p = high;
  rule.nconds = 2; rule.conds = when;
  rule.action = 0x1002;
  e = add_rule(engine, &rule, 0, id);
  LOG("[net] leave for connections %s port %d, protocol %d: %x (0 is good), rule %u", incoming == 1 ? "from others to our" : incoming ? "from our" : "to", port, protocol, e, id[0]);
  if (!e) have[count++] = key;
  return (int)e;
}
int firewall_permit(int port) { return firewall_rule(0, 6, port); }     /* outgoing TCP to this port */
