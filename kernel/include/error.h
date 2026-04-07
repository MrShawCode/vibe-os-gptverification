#ifndef MYVIBEOS_ERROR_H
#define MYVIBEOS_ERROR_H

enum myv_error {
  MYV_EOK = 0,
  MYV_EINVAL = 1,
  MYV_ERANGE = 2,
  MYV_EEXIST = 3,
  MYV_ENODEV = 4,
  MYV_ENOSYS = 5,
  MYV_ESTATE = 6,
  MYV_EIO = 7
};

const char *error_string(int code);
void error_log(const char *where, int code);

#endif