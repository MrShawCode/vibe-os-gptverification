#include "syscall.h"

#define USH_LINE_CAP 96

static unsigned long ush_len(const char *s) {
  unsigned long n = 0;
  while (s[n] != '\0') {
    ++n;
  }
  return n;
}

static void ush_puts(const char *s) {
  (void)user_write(1, s, ush_len(s));
}

static int ush_streq(const char *a, const char *b) {
  unsigned long i = 0;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i]) {
      return 0;
    }
    ++i;
  }
  return a[i] == '\0' && b[i] == '\0';
}

static int ush_starts_with(const char *s, const char *prefix) {
  unsigned long i = 0;
  while (prefix[i] != '\0') {
    if (s[i] != prefix[i]) {
      return 0;
    }
    ++i;
  }
  return 1;
}

static void ush_copy(char *dst, unsigned long cap, const char *src) {
  unsigned long i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  if (cap != 0) {
    dst[i] = '\0';
  }
}

static void ush_make_path(char *dst, unsigned long cap, const char *arg, int bin_default) {
  unsigned long pos = 0;
  unsigned long i = 0;
  const char *prefix = bin_default ? "/bin/" : "/";

  if (arg[0] == '/') {
    ush_copy(dst, cap, arg);
    return;
  }
  while (prefix[pos] != '\0' && pos + 1 < cap) {
    dst[pos] = prefix[pos];
    ++pos;
  }
  while (arg[i] != '\0' && pos + 1 < cap) {
    dst[pos++] = arg[i++];
  }
  dst[pos] = '\0';
}

static int ush_split(char *line, char **cmd, char **arg) {
  unsigned long i = 0;

  while (line[i] == ' ') {
    ++i;
  }
  if (line[i] == '\0') {
    return 0;
  }
  *cmd = &line[i];
  while (line[i] != '\0' && line[i] != ' ') {
    ++i;
  }
  if (line[i] == '\0') {
    *arg = &line[i];
    return 1;
  }
  line[i++] = '\0';
  while (line[i] == ' ') {
    ++i;
  }
  *arg = &line[i];
  return 1;
}

static int ush_next_token(char **cursor, char **out) {
  char *p = *cursor;

  while (*p == ' ') {
    ++p;
  }
  if (*p == '\0') {
    *out = p;
    *cursor = p;
    return 0;
  }
  *out = p;
  while (*p != '\0' && *p != ' ') {
    ++p;
  }
  if (*p != '\0') {
    *p++ = '\0';
  }
  *cursor = p;
  return 1;
}

static int ush_parse_u32(const char *text, unsigned long *out) {
  unsigned long value = 0;
  unsigned long i = 0;

  if (text[0] == '\0') {
    return 0;
  }
  while (text[i] != '\0') {
    if (text[i] < '0' || text[i] > '9') {
      return 0;
    }
    value = value * 10UL + (unsigned long)(text[i] - '0');
    ++i;
  }
  *out = value;
  return 1;
}

static void ush_prompt(void) {
  printf("ush> ");
}

static void ush_help(void) {
  printf("builtins: help ls [path] cat <path> run <prog|/path> fsck devplan netdev netinfo netstat ipconfig ping devdiag netfuture halt exit\n");
  printf("notes: current stage keeps / as the only working directory, /bin stores runnable ELF files, and devdiag/netfuture summarize diagnostics and future boundaries\n");
}

int main(void) {
  char line[USH_LINE_CAP];
  char path[32];

  printf("MyVibeOS user shell ready\n");
  printf("filesystem root is FAT32 mounted at / ; kernel shell remains fallback-only\n");

  for (;;) {
    unsigned long len = 0;
    ush_prompt();
    for (;;) {
      int ch = user_getc();
      if (ch < 0) {
        continue;
      }
      if (ch == '\r' || ch == '\n') {
        user_write(1, "\n", 1);
        line[len] = '\0';
        break;
      }
      if ((ch == '\b' || ch == 127) && len > 0) {
        len -= 1;
        user_write(1, "\b \b", 3);
        continue;
      }
      if (ch >= 32 && ch <= 126 && len + 1 < USH_LINE_CAP) {
        char out = (char)ch;
        line[len++] = out;
        user_write(1, &out, 1);
      }
    }

    if (line[0] == '\0') {
      continue;
    }

    {
      char *cmd;
      char *arg;
      if (!ush_split(line, &cmd, &arg)) {
        continue;
      }
      if (ush_streq(cmd, "help")) {
        ush_help();
        continue;
      }
      if (ush_streq(cmd, "ls")) {
        ush_make_path(path, sizeof(path), arg[0] != '\0' ? arg : "/", 0);
        if (arg[0] == '\0') {
          ush_copy(path, sizeof(path), "/");
        }
        (void)user_ls(path);
        continue;
      }
      if (ush_streq(cmd, "cat")) {
        if (arg[0] == '\0') {
          printf("cat: missing path\n");
          continue;
        }
        ush_make_path(path, sizeof(path), arg, 0);
        (void)user_cat(path);
        continue;
      }
      if (ush_streq(cmd, "run")) {
        if (arg[0] == '\0') {
          printf("run: missing program name or path\n");
          continue;
        }
        ush_make_path(path, sizeof(path), arg, !ush_starts_with(arg, "/"));
        ush_puts("run: launching ");
        ush_puts(path);
        ush_puts("\n");
        (void)user_run(path);
        continue;
      }
      if (ush_streq(cmd, "fsck")) {
        (void)user_fsck();
        continue;
      }
      if (ush_streq(cmd, "devplan")) {
        (void)user_devplan();
        continue;
      }
      if (ush_streq(cmd, "netdev")) {
        (void)user_netdev();
        continue;
      }
      if (ush_streq(cmd, "netinfo")) {
        (void)user_netinfo();
        continue;
      }
      if (ush_streq(cmd, "netstat")) {
        (void)user_netstat();
        continue;
      }
      if (ush_streq(cmd, "ipconfig")) {
        char *cursor = arg;
        char *ifname;
        char *ipv4;
        char *netmask;
        if (!ush_next_token(&cursor, &ifname) ||
            !ush_next_token(&cursor, &ipv4) ||
            !ush_next_token(&cursor, &netmask)) {
          printf("usage: ipconfig <ifname> <ipv4> <netmask>\n");
          continue;
        }
        (void)user_ipconfig(ifname, ipv4, netmask);
        continue;
      }
      if (ush_streq(cmd, "ping")) {
        char *cursor = arg;
        char *dest;
        char *count_text;
        unsigned long count;
        if (!ush_next_token(&cursor, &dest) || !ush_next_token(&cursor, &count_text) ||
            !ush_parse_u32(count_text, &count)) {
          printf("usage: ping <dest_ipv4> <count>\n");
          continue;
        }
        (void)user_ping(dest, count);
        continue;
      }
      if (ush_streq(cmd, "devdiag")) {
        (void)user_devdiag();
        continue;
      }
      if (ush_streq(cmd, "netfuture")) {
        (void)user_netfuture();
        continue;
      }
      if (ush_streq(cmd, "halt")) {
        user_shutdown();
      }
      if (ush_streq(cmd, "exit")) {
        user_exit(0);
      }
      ush_puts("unknown command: ");
      ush_puts(cmd);
      ush_puts("\n");
    }
  }
}
