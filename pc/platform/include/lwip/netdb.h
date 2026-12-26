#pragma once
#include <netdb.h>
#define lwip_gethostbyname gethostbyname
#define lwip_getaddrinfo getaddrinfo
#define lwip_freeaddrinfo freeaddrinfo
