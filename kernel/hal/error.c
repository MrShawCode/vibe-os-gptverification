#include "error.h"
#include "log.h"

const char *error_string(int code) {
  switch (code) {
    case MYV_EOK:
      return "success";
    case MYV_EINVAL:
      return "invalid argument";
    case MYV_ERANGE:
      return "out of supported range";
    case MYV_EEXIST:
      return "resource already exists";
    case MYV_ENODEV:
      return "device or controller not available";
    case MYV_ENOSYS:
      return "operation not implemented";
    case MYV_ESTATE:
      return "invalid state for requested operation";
    case MYV_EIO:
      return "I/O or firmware operation failed";
    default:
      return "unknown MyVibeOS error";
  }
}

void error_log(const char *where, int code) {
  log_printf("error: %s code=%lu (%s)\n", where, (uint64_t)code, error_string(code));
}