#ifndef CDX_PROCESS_EXCHANGE_H
#define CDX_PROCESS_EXCHANGE_H

#include "cdx/process.h"

/* Internal, single outstanding binary request. A partial reply produces no
   new input. Returning zero ends the exchange and closes child stdin. */
typedef struct cdx_exchange {
    const unsigned char *data;
    size_t size;
    int (*receive)(struct cdx_exchange *, const unsigned char *, size_t);
} cdx_exchange;

#ifdef _WIN32
/* Published by the job owner after resume. The session acknowledges readiness
   with its own lease deadline, independent of the setup deadline. */
typedef struct cdx_process_watch {
    volatile LONG pid;
    volatile LONG64 expires;
    unsigned int lease_ms;
} cdx_process_watch;
cdx_status cdx_execute_watched(const cdx_exec_request *, cdx_exec_result *, cdx_exchange *, cdx_process_watch *);
#endif
cdx_status cdx_execute_exchange(const cdx_exec_request *, cdx_exec_result *, cdx_exchange *);
#endif
