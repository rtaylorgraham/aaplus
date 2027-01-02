/* lang.c - the app's texts in the user's language. English is in the program. Each other language is a file, lang\<id>.txt beside
 * the program: lines "English = translation", UTF-8. A new language is a new file and nothing else.
 *
 * Which one: `language` in settings.txt, else the one chosen in Homebrew, else the one the unit reports. Whether that last one follows the
 * language in the car's own menu is not known. It is read once, before there are other threads, and stays until the app is closed. */
#include "unit.h"

#define MOST 256
#define HOMEBREW L"\\HDD3\\Qt\\0x000000C1\\data\\language"
static struct { const char *from, *to; } pair[MOST];
static int pairs;

static int letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-'; }

/* a translation goes where the English was: into fmt() with the same numbers, or it would read what is not there */
static int fits(const char *a, const char *b)
{
  for (;; a++, b++) {
    while (*a && *a != '%') a++;
    while (*b && *b != '%') b++;
    if (!*a || !*b) return *a == *b;
    if (a[1] != b[1] || !a[1]) return 0;
    a++; b++;
  }
}

static char *trim(char *a, char *end)
{
  while (a < end && (u8)*a <= ' ') a++;
  while (end > a && (u8)end[-1] <= ' ') end--;
  *end = 0;
  return a;
}

/* t stays: the pairs point into it */
static void take(char *t, u32 n)
{
  char *p = t, *stop = t + n;
  if (n >= 3 && (u8)p[0] == 0xEF && (u8)p[1] == 0xBB && (u8)p[2] == 0xBF) p += 3;
  while (p < stop) {
    char *line = p, *is = 0;
    for (; p < stop && *p != '\n'; p++) if (*p == '=' && !is) is = p;
    char *end = p < stop ? p++ : p;
    if (!is || *line == ';' || pairs == MOST) continue;
    char *to = trim(is + 1, end), *from = trim(line, is);
    if (!*from || !*to) continue;
    if (!fits(from, to)) { LOGE("[lang] left out, its %% is another: %s", from); continue; }
    pair[pairs].from = from; pair[pairs++].to = to;
  }
}

static int load(const char *id)                        /* 1: there is such a file */
{
  wchar_t w[320], name[16];
  DWORD n = 0;
  int k = 0;
  for (; id[k]; k++) name[k] = (wchar_t)id[k];
  name[k] = 0;
  wsprintfW(w, L"%slang\\%s.txt", g_app, name);
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  if (!t) return 0;
  char *own = ihu_alloc(n + 1);                        /* with room for the last line's end */
  if (own) { memcpy(own, t, n); own[n] = 0; take(own, n); }
  ihu_free(t);
  return own != 0;
}

static void chosen_in_homebrew(char id[16])
{
  DWORD n = 0;
  char *t = ihu_file_exists(HOMEBREW) ? ihu_read_file(HOMEBREW, &n) : 0;
  int k = 0;
  if (t) { while (k < (int)n && k < 15 && letter(t[k])) { id[k] = t[k]; k++; } ihu_free(t); }
  id[k] = 0;
}

static void told_by_unit(char id[16])
{
  HANDLE dll = LoadLibraryW(L"coredll.dll");
  unsigned short (*language)(void) = dll_function(dll, "GetUserDefaultUILanguage");
  int (*about)(DWORD, DWORD, wchar_t *, int) = dll_function(dll, "GetLocaleInfoW");
  wchar_t w[16] = { 0 };
  int k = 0;
  if (language && about && about(language(), 0x59, w, 15) > 0)      /* LOCALE_SISO639LANGNAME: "pl" */
    for (; k < 15 && w[k] < 127 && letter((char)w[k]); k++) id[k] = (char)w[k];
  id[k] = 0;
}

void lang_load(void)
{
  char id[16] = "";
  const char *by = "settings.txt";
  int k = 0;
  for (; k < 15 && letter(g_set.language[k]); k++) id[k] = g_set.language[k];
  id[k] = 0;
  if (!id[0]) { by = "Homebrew"; chosen_in_homebrew(id); }
  if (!id[0]) { by = "the unit"; told_by_unit(id); }
  int there = id[0] && load(id);
  if (!there && id[0]) {                               /* "zh-Hans": else the language alone */
    for (k = 0; id[k] && id[k] != '-'; k++) { }
    if (id[k]) { id[k] = 0; there = load(id); }
  }
  LOG("[lang] %s, by %s: %s, %d texts", id[0] ? id : "not known", by, there ? "there" : "English", pairs);
}

const char *lang_words(void)                           /* for the pages, which look theirs up themselves: a line in English, a line as it is said */
{
  int n = 1, o = 0;
  for (int i = 0; i < pairs; i++) for (int k = 0; k < 2; k++) for (const char *p = k ? pair[i].to : pair[i].from; ; p++) { n++; if (!*p) break; }
  char *t = ihu_alloc(n);
  if (!t) return "";
  for (int i = 0; i < pairs; i++) o += fmt(t + o, n - o, "%s\n%s\n", pair[i].from, pair[i].to);
  t[o] = 0;
  return t;
}

const char *tr(const char *english)
{
  for (int i = 0; i < pairs; i++) if (str_eq(pair[i].from, english)) return pair[i].to;
  return english;
}
