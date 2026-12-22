#ifndef HAKIOS_NET_PRIVATE_H
#define HAKIOS_NET_PRIVATE_H

#include <stdint.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/types.h>

#define BPF_ALIGNMENT sizeof(int32_t)
#define BPF_WORDALIGN(x) (((x) + (BPF_ALIGNMENT - 1)) & ~(BPF_ALIGNMENT - 1))

#define BIOCGBLEN _IOR('B', 102, u_int)
#define BIOCSBLEN _IOWR('B', 102, u_int)
#define BIOCSETIF _IOW('B', 108, struct ifreq)
#define BIOCIMMEDIATE _IOW('B', 112, u_int)
#define BIOCSHDRCMPLT _IOW('B', 117, u_int)
#define BIOCSSEESENT _IOW('B', 119, u_int)

struct hakios_bpf_timeval32 {
	int32_t tv_sec;
	int32_t tv_usec;
};

struct bpf_hdr {
	struct hakios_bpf_timeval32 bh_tstamp;
	uint32_t bh_caplen;
	uint32_t bh_datalen;
	u_short bh_hdrlen;
};

#ifndef NET_RT_DUMP
#define NET_RT_DUMP 1
#endif

#define RTA_DST 0x1
#define RTA_GATEWAY 0x2
#define RTAX_DST 0
#define RTAX_GATEWAY 1
#define RTAX_MAX 8

struct rt_metrics {
	uint32_t rmx_locks;
	uint32_t rmx_mtu;
	uint32_t rmx_hopcount;
	int32_t rmx_expire;
	uint32_t rmx_recvpipe;
	uint32_t rmx_sendpipe;
	uint32_t rmx_ssthresh;
	uint32_t rmx_rtt;
	uint32_t rmx_rttvar;
	uint32_t rmx_pksent;
	uint32_t rmx_filler[4];
};

struct rt_msghdr {
	u_short rtm_msglen;
	u_char rtm_version;
	u_char rtm_type;
	u_short rtm_index;
	int rtm_flags;
	int rtm_addrs;
	pid_t rtm_pid;
	int rtm_seq;
	int rtm_errno;
	int rtm_use;
	uint32_t rtm_inits;
	struct rt_metrics rtm_rmx;
};

#endif
