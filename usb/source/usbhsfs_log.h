/*
 * usbhsfs_log.h
 *
 * Switch 2 port for KaiVideo, in place of libusbhsfs's log file (sdmc:/libusbhsfs.log, DEBUG builds only): every
 * message goes to the function the app sets with usbHsFsSetLogFunction (usbhsfs_s2.h), in every build, so a drive
 * that doesn't mount says why in the app's own log.
 */

#pragma once

#ifndef __USBHSFS_LOG_H__
#define __USBHSFS_LOG_H__

#include <stddef.h>

/// Formats a message and hands it to the app's log function, if one is set.
__attribute__((format(printf, 3, 4))) void usbHsFsLogMessage(const char *func_name, int line, const char *fmt, ...);

#define USBHSFS_LOG_MSG(fmt, ...)                       usbHsFsLogMessage(__func__, __LINE__, fmt, ##__VA_ARGS__)
#define USBHSFS_LOG_DATA(data, data_size, fmt, ...)     usbHsFsLogMessage(__func__, __LINE__, fmt " (%zu bytes)", ##__VA_ARGS__, (size_t)(data_size))
#define usbHsFsLogWriteStringToLogFile(...)             do {} while(0)
#define usbHsFsLogWriteFormattedStringToLogFile(...)    do {} while(0)
#define usbHsFsLogWriteBinaryDataToLogFile(...)         do {} while(0)
#define usbHsFsLogFlushLogFile(...)                     do {} while(0)
#define usbHsFsLogCloseLogFile(...)                     do {} while(0)

#endif /* __USBHSFS_LOG_H__ */
