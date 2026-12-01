#ifndef CDX_INSTALL_WIN32_H
#define CDX_INSTALL_WIN32_H

#include <wchar.h>

int cdx_install_native(int argc, wchar_t **argv);
int cdx_install_native_present(const wchar_t *root);
int cdx_install_native_check(const wchar_t *root);
int cdx_install_native_launch(int argc, wchar_t **argv);

#endif
