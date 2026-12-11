#pragma once

#include <net/if.h>
#include <sys/ioccom.h>

struct ifmediareq {
    char ifm_name[IFNAMSIZ];
    int ifm_current;
    int ifm_mask;
    int ifm_status;
    int ifm_active;
    int ifm_count;
    int* ifm_ulist;
};

#define IFM_AVALID 0x00000001
#define IFM_ACTIVE 0x00000002

#ifndef SIOCGIFMEDIA
#define SIOCGIFMEDIA _IOWR('i', 56, struct ifmediareq)
#endif
