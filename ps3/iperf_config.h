#ifndef IPERF_PS3_CONFIG_H
#define IPERF_PS3_CONFIG_H

#define IPERF_PS3 1
#define HAVE_STDATOMIC_H 1
#define HAVE_POLL_H 1
#define HAVE_SOCKET_SHUTDOWN_SHUT_WR 1
#define IPERF_PROJECT_URL "https://software.es.net/iperf/"

#include "platform.h"
#include "version.h"
#include "log.h"

#define printf(...) ps3_log_printf(__VA_ARGS__)
#define fprintf(...) ps3_log_fprintf(__VA_ARGS__)
#define vfprintf(...) ps3_log_vfprintf(__VA_ARGS__)
#define puts(...) ps3_log_puts(__VA_ARGS__)
#define fputs(...) ps3_log_fputs(__VA_ARGS__)
#define perror(...) ps3_log_perror(__VA_ARGS__)

#define PACKAGE_STRING "iperf " IPERF_VERSION

#endif
