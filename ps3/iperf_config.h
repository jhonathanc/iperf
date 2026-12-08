#ifndef IPERF_PS3_CONFIG_H
#define IPERF_PS3_CONFIG_H

#define IPERF_PS3 1
#define HAVE_STDATOMIC_H 1
#define HAVE_POLL_H 1
#define HAVE_SOCKET_SHUTDOWN_SHUT_WR 1
#define IPERF_PROJECT_URL "https://software.es.net/iperf/"

#include "platform.h"
#include "version.h"

#define PACKAGE_STRING "iperf " IPERF_VERSION

#endif
