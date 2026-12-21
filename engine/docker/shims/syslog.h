/* Minimal syslog.h for building OpenSSL's apps/ on QNX, which has no syslog.
   Only the build of the (unused) openssl command-line tool needs it. */
#ifndef BB10_SHIM_SYSLOG_H
#define BB10_SHIM_SYSLOG_H

#define LOG_EMERG   0
#define LOG_ALERT   1
#define LOG_CRIT    2
#define LOG_ERR     3
#define LOG_WARNING 4
#define LOG_NOTICE  5
#define LOG_INFO    6
#define LOG_DEBUG   7

#define LOG_PID     0x01
#define LOG_CONS    0x02
#define LOG_NDELAY  0x08
#define LOG_NOWAIT  0x10
#define LOG_PERROR  0x20

#define LOG_USER    (1 << 3)
#define LOG_DAEMON  (3 << 3)
#define LOG_LOCAL0  (16 << 3)

#define LOG_MASK(pri) (1 << (pri))
#define LOG_UPTO(pri) ((1 << ((pri) + 1)) - 1)

#ifdef __cplusplus
extern "C" {
#endif

void openlog(const char *ident, int option, int facility);
void closelog(void);
void syslog(int priority, const char *format, ...);
int setlogmask(int mask);

#ifdef __cplusplus
}
#endif

#endif
