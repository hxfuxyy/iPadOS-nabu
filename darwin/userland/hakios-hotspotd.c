#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <netinet/in.h>
#include <notify.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#include "../../include/board/ap.h"
#include "hakios_net_private.h"
#include "hotspot_dhcp.h"
#include "hotspot_settings_logic.h"

#define HOTSPOT_CONF_PATH "/private/var/mobile/Library/Preferences/com.hakios.hotspot.conf"
#define HOTSPOT_NOTIFY_NAME "com.hakios.hotspot.changed"
#define HOTSPOT_AP_IF "en2"
#define HOTSPOT_AP_IP 0xac140a01u
#define HOTSPOT_AP_MASK 0xfffffff0u
#define DNS_PENDING_MAX 32u

struct dns_pending {
	int fd;
	struct sockaddr_in client;
	time_t created;
};

static volatile sig_atomic_t keep_running = 1;

static void
on_signal(int sig)
{
	(void)sig;
	keep_running = 0;
}

static uint64_t
mono_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec;
}

static bool
load_conf(struct hotspot_conf *cfg)
{
	hotspot_conf_defaults(cfg);
	FILE *f = fopen(HOTSPOT_CONF_PATH, "r");
	if (f == NULL) {
		return false;
	}
	char buf[1024];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	hotspot_conf_parse(cfg, buf);
	return true;
}

static bool
save_conf(const struct hotspot_conf *cfg)
{
	FILE *f = fopen(HOTSPOT_CONF_PATH, "w");
	if (f == NULL) {
		return false;
	}
	fprintf(f, "enabled=%u\nssid=%s\npassword=%s\nchannel=%u\n",
	    cfg->enabled ? 1u : 0u, cfg->ssid, cfg->password, cfg->channel);
	fclose(f);
	chmod(HOTSPOT_CONF_PATH, 0666);
	return true;
}

static int
set_ap_config(const struct hotspot_conf *cfg, bool enable)
{
	struct hakios_ap_config ap;
	memset(&ap, 0, sizeof(ap));
	ap.enable = enable ? 1u : 0u;
	ap.channel = cfg != NULL ? cfg->channel : 0u;
	if (enable && cfg != NULL) {
		size_t slen = strlen(cfg->ssid);
		size_t plen = strlen(cfg->password);
		if (slen == 0 || slen > HAKIOS_AP_SSID_MAX ||
		    plen < HAKIOS_AP_PASS_MIN || plen > HAKIOS_AP_PASS_MAX) {
			return EINVAL;
		}
		ap.ssid_len = (uint8_t)slen;
		ap.pass_len = (uint8_t)plen;
		memcpy(ap.ssid, cfg->ssid, slen);
		memcpy(ap.passphrase, cfg->password, plen);
	}
	if (sysctlbyname("kern.hakios.hotspot_cfg", NULL, NULL, &ap, sizeof(ap)) != 0) {
		return errno;
	}
	return 0;
}

static int
set_nat_config(const struct hakios_hotspot_nat_cfg *nat)
{
	if (sysctlbyname("kern.hakios.hotspot_nat", NULL, NULL, (void *)nat, sizeof(*nat)) != 0) {
		return errno;
	}
	return 0;
}

static bool
configure_ap_if(uint8_t mac_out[6])
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) {
		return false;
	}

	struct ifaliasreq ifra;
	memset(&ifra, 0, sizeof(ifra));
	strlcpy(ifra.ifra_name, HOTSPOT_AP_IF, sizeof(ifra.ifra_name));

	struct sockaddr_in *addr = (struct sockaddr_in *)&ifra.ifra_addr;
	addr->sin_len = sizeof(*addr);
	addr->sin_family = AF_INET;
	addr->sin_addr.s_addr = htonl(HOTSPOT_AP_IP);

	struct sockaddr_in *mask = (struct sockaddr_in *)&ifra.ifra_mask;
	mask->sin_len = sizeof(*mask);
	mask->sin_family = AF_INET;
	mask->sin_addr.s_addr = htonl(HOTSPOT_AP_MASK);

	struct sockaddr_in *bcast = (struct sockaddr_in *)&ifra.ifra_broadaddr;
	bcast->sin_len = sizeof(*bcast);
	bcast->sin_family = AF_INET;
	bcast->sin_addr.s_addr = htonl((HOTSPOT_AP_IP & HOTSPOT_AP_MASK) | ~HOTSPOT_AP_MASK);

	(void)ioctl(s, SIOCDIFADDR, &ifra);
	int rc = ioctl(s, SIOCAIFADDR, &ifra);

	struct ifreq ifr;
	memset(&ifr, 0, sizeof(ifr));
	strlcpy(ifr.ifr_name, HOTSPOT_AP_IF, sizeof(ifr.ifr_name));
	if (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags |= IFF_UP;
		(void)ioctl(s, SIOCSIFFLAGS, &ifr);
	}
	close(s);

	if (mac_out != NULL) {
		memset(mac_out, 0, 6);
		struct ifaddrs *ifa = NULL;
		if (getifaddrs(&ifa) == 0) {
			for (struct ifaddrs *p = ifa; p != NULL; p = p->ifa_next) {
				if (p->ifa_name != NULL && strcmp(p->ifa_name, HOTSPOT_AP_IF) == 0 &&
				    p->ifa_addr != NULL && p->ifa_addr->sa_family == AF_LINK) {
					struct sockaddr_dl *sdl = (struct sockaddr_dl *)p->ifa_addr;
					if (sdl->sdl_alen == 6) {
						memcpy(mac_out, LLADDR(sdl), 6);
					}
					break;
				}
			}
			freeifaddrs(ifa);
		}
	}
	return rc == 0 || errno == EEXIST;
}

static int
open_ap_bpf(unsigned *buf_len_out)
{
	int fd = -1;
	char dev[32];
	for (unsigned i = 0; i < 32u; i++) {
		snprintf(dev, sizeof(dev), "/dev/bpf%u", i);
		fd = open(dev, O_RDWR | O_NONBLOCK);
		if (fd >= 0) {
			break;
		}
	}
	if (fd < 0) {
		return -1;
	}
	unsigned blen = 32768u;
	(void)ioctl(fd, BIOCSBLEN, &blen);
	struct ifreq ifr;
	memset(&ifr, 0, sizeof(ifr));
	strlcpy(ifr.ifr_name, HOTSPOT_AP_IF, sizeof(ifr.ifr_name));
	if (ioctl(fd, BIOCSETIF, &ifr) < 0) {
		close(fd);
		return -1;
	}
	unsigned one = 1u, zero = 0u;
	(void)ioctl(fd, BIOCIMMEDIATE, &one);
	(void)ioctl(fd, BIOCSHDRCMPLT, &one);
	(void)ioctl(fd, BIOCSSEESENT, &zero);
	if (ioctl(fd, BIOCGBLEN, &blen) < 0 || blen == 0u) {
		blen = 32768u;
	}
	*buf_len_out = blen;
	return fd;
}

static int
open_dns_socket(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) {
		return -1;
	}
	int one = 1;
	(void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in sin;
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons(53);
	sin.sin_addr.s_addr = htonl(HOTSPOT_AP_IP);
	if (bind(fd, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, O_NONBLOCK);
	return fd;
}

static uint32_t
read_upstream_dns(void)
{
	FILE *f = fopen("/etc/resolv.conf", "r");
	if (f != NULL) {
		char line[256];
		while (fgets(line, sizeof(line), f) != NULL) {
			char ipstr[64];
			if (sscanf(line, "nameserver %63s", ipstr) == 1) {
				struct in_addr a;
				if (inet_pton(AF_INET, ipstr, &a) == 1) {
					uint32_t host = ntohl(a.s_addr);
					if ((host >> 24) != 127u && (host & HOTSPOT_AP_MASK) != (HOTSPOT_AP_IP & HOTSPOT_AP_MASK)) {
						fclose(f);
						return host;
					}
				}
			}
		}
		fclose(f);
	}
	return 0x01010101u;
}

static bool
find_default_route(unsigned *unit_out, uint32_t *gw_out)
{
	int mib[6] = { CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_DUMP, 0 };
	size_t needed = 0;
	if (sysctl(mib, 6, NULL, &needed, NULL, 0) != 0 || needed == 0) {
		return false;
	}
	uint8_t *buf = malloc(needed);
	if (buf == NULL) {
		return false;
	}
	bool found = false;
	if (sysctl(mib, 6, buf, &needed, NULL, 0) == 0) {
		uint8_t *p = buf;
		uint8_t *end = buf + needed;
		while (p + sizeof(struct rt_msghdr) <= end) {
			struct rt_msghdr *rtm = (struct rt_msghdr *)p;
			if (rtm->rtm_msglen == 0 || p + rtm->rtm_msglen > end) {
				break;
			}
			if ((rtm->rtm_addrs & (RTA_DST | RTA_GATEWAY)) == (RTA_DST | RTA_GATEWAY)) {
				struct sockaddr *sa = (struct sockaddr *)(rtm + 1);
				struct sockaddr_in *dst = NULL;
				struct sockaddr_in *gw = NULL;
				for (int i = 0; i < RTAX_MAX; i++) {
					if (rtm->rtm_addrs & (1 << i)) {
						if (i == RTAX_DST && sa->sa_family == AF_INET) {
							dst = (struct sockaddr_in *)sa;
						} else if (i == RTAX_GATEWAY && sa->sa_family == AF_INET) {
							gw = (struct sockaddr_in *)sa;
						}
						size_t step = sa->sa_len > 0 ? ((sa->sa_len + 3u) & ~3u) : sizeof(uint32_t);
						sa = (struct sockaddr *)((uint8_t *)sa + step);
						if ((uint8_t *)sa >= p + rtm->rtm_msglen) {
							break;
						}
					}
				}
				if (dst != NULL && gw != NULL && dst->sin_addr.s_addr == 0) {
					char ifname[IF_NAMESIZE];
					if (if_indextoname(rtm->rtm_index, ifname) != NULL &&
					    (strcmp(ifname, "en0") == 0 || strcmp(ifname, "en1") == 0)) {
						*unit_out = (unsigned)(ifname[2] - '0');
						*gw_out = ntohl(gw->sin_addr.s_addr);
						found = true;
						break;
					}
				}
			}
			p += rtm->rtm_msglen;
		}
	}
	free(buf);
	return found;
}

static bool
find_upstream(struct hakios_hotspot_nat_cfg *out)
{
	unsigned unit = 0u;
	uint32_t gw = 0u;
	if (!find_default_route(&unit, &gw)) {
		return false;
	}
	char ifname[8];
	snprintf(ifname, sizeof(ifname), "en%u", unit);
	struct ifaddrs *ifa = NULL;
	if (getifaddrs(&ifa) != 0) {
		return false;
	}
	bool ok = false;
	for (struct ifaddrs *p = ifa; p != NULL; p = p->ifa_next) {
		if (p->ifa_name != NULL && strcmp(p->ifa_name, ifname) == 0 &&
		    p->ifa_addr != NULL && p->ifa_addr->sa_family == AF_INET &&
		    p->ifa_netmask != NULL) {
			struct sockaddr_in *a = (struct sockaddr_in *)p->ifa_addr;
			struct sockaddr_in *m = (struct sockaddr_in *)p->ifa_netmask;
			out->enable = 1u;
			out->upstream_unit = unit;
			out->upstream_ip = ntohl(a->sin_addr.s_addr);
			out->upstream_mask = ntohl(m->sin_addr.s_addr);
			out->gateway_ip = gw;
			out->ap_ip = HOTSPOT_AP_IP;
			out->ap_mask = HOTSPOT_AP_MASK;
			ok = true;
			break;
		}
	}
	freeifaddrs(ifa);
	return ok;
}

static void
probe_gateway_arp(uint32_t gw_ip)
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) {
		return;
	}
	struct sockaddr_in sin;
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons(9);
	sin.sin_addr.s_addr = htonl(gw_ip);
	uint8_t zero = 0;
	(void)sendto(s, &zero, 1, 0, (struct sockaddr *)&sin, sizeof(sin));
	close(s);
}

static void
print_status(void)
{
	struct hakios_ap_status st;
	size_t len = sizeof(st);
	if (sysctlbyname("kern.hakios.hotspot_state", &st, &len, NULL, 0) != 0) {
		perror("hakios-hotspotd: hotspot_state");
		return;
	}
	printf("active=%u ssid=\"%.*s\" ch=%u (%u MHz) bssid=%02x:%02x:%02x:%02x:%02x:%02x clients=%u err=%d\n",
	    st.active, (int)st.ssid_len, (const char *)st.ssid, st.channel, st.frequency,
	    st.bssid[0], st.bssid[1], st.bssid[2], st.bssid[3], st.bssid[4], st.bssid[5],
	    st.client_count, st.last_error);
}

static void
attach_console(void)
{
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	if (fd >= 0 && fd != 2) {
		dup2(fd, 2);
		close(fd);
	}
}

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "--status") == 0) {
		print_status();
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "--start") == 0) {
		struct hotspot_conf cfg;
		load_conf(&cfg);
		cfg.enabled = true;
		if (argc >= 3 && argv[2][0] != '\0') {
			strlcpy(cfg.ssid, argv[2], sizeof(cfg.ssid));
		}
		if (argc >= 4 && strlen(argv[3]) >= 8) {
			strlcpy(cfg.password, argv[3], sizeof(cfg.password));
		}
		save_conf(&cfg);
		notify_post(HOTSPOT_NOTIFY_NAME);
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "--stop") == 0) {
		struct hotspot_conf cfg;
		load_conf(&cfg);
		cfg.enabled = false;
		save_conf(&cfg);
		notify_post(HOTSPOT_NOTIFY_NAME);
		return 0;
	}

	attach_console();
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);

	struct hotspot_conf conf;
	if (!load_conf(&conf)) {
		save_conf(&conf);
	}

	int notify_token = -1;
	(void)notify_register_check(HOTSPOT_NOTIFY_NAME, &notify_token);

	bool running = false;
	struct hotspot_conf active_conf;
	memset(&active_conf, 0, sizeof(active_conf));
	struct hakios_hotspot_nat_cfg active_nat;
	memset(&active_nat, 0, sizeof(active_nat));

	int bpf_fd = -1;
	unsigned dhcp_diagnostics = 0u;
	int last_start_error = 0;
	unsigned bpf_blen = 0u;
	uint8_t *bpf_buf = NULL;
	int dns_fd = -1;
	struct hotspot_dhcp_server dhcp;
	struct dns_pending pending[DNS_PENDING_MAX];
	for (unsigned i = 0; i < DNS_PENDING_MAX; i++) {
		pending[i].fd = -1;
	}

	time_t last_check = 0;
	struct hotspot_conf_stamp conf_stamp;
	memset(&conf_stamp, 0, sizeof(conf_stamp));

	fprintf(stderr, "hakios-hotspotd: started\n");
	fflush(stderr);

	while (keep_running) {
		time_t now = time(NULL);
		int changed = 0;
		if (notify_token >= 0) {
			(void)notify_check(notify_token, &changed);
		}
		if (changed || now - last_check >= 2) {
			last_check = now;
			struct stat sb;
			if (stat(HOTSPOT_CONF_PATH, &sb) == 0 &&
			    hotspot_conf_stamp_changed(&conf_stamp,
			    (int64_t)sb.st_mtimespec.tv_sec, (int64_t)sb.st_mtimespec.tv_nsec,
			    (int64_t)sb.st_size, changed != 0)) {
				load_conf(&conf);
			}
			struct hakios_ap_status st;
			size_t st_len = sizeof(st);
			bool ap_lost = running &&
			    sysctlbyname("kern.hakios.hotspot_state", &st, &st_len, NULL, 0) == 0 &&
			    st_len == sizeof(st) && !st.active;
			bool need_restart = conf.enabled && (!running || ap_lost ||
			    strcmp(conf.ssid, active_conf.ssid) != 0 ||
			    strcmp(conf.password, active_conf.password) != 0 ||
			    conf.channel != active_conf.channel);
			if (!conf.enabled && running) {
				struct hakios_hotspot_nat_cfg off;
				memset(&off, 0, sizeof(off));
				(void)set_nat_config(&off);
				memset(&active_nat, 0, sizeof(active_nat));
				if (bpf_fd >= 0) {
					close(bpf_fd);
					bpf_fd = -1;
				}
				if (dns_fd >= 0) {
					close(dns_fd);
					dns_fd = -1;
				}
				for (unsigned i = 0; i < DNS_PENDING_MAX; i++) {
					if (pending[i].fd >= 0) {
						close(pending[i].fd);
						pending[i].fd = -1;
					}
				}
				(void)set_ap_config(NULL, false);
				running = false;
				fprintf(stderr, "hakios-hotspotd: hotspot stopped\n");
				fflush(stderr);
			} else if (need_restart) {
				int err = set_ap_config(&conf, true);
				if (err == 0) {
					last_start_error = 0;
					dhcp_diagnostics = 0u;
					uint8_t ap_mac[6];
					bool if_ok = configure_ap_if(ap_mac);
					hotspot_dhcp_init(&dhcp, ap_mac, HOTSPOT_AP_IP, HOTSPOT_AP_MASK);
					if (bpf_fd >= 0) {
						close(bpf_fd);
					}
					bpf_fd = open_ap_bpf(&bpf_blen);
					if (bpf_fd >= 0) {
						free(bpf_buf);
						bpf_buf = malloc(bpf_blen);
					}
					if (dns_fd >= 0) {
						close(dns_fd);
					}
					dns_fd = open_dns_socket();
					active_conf = conf;
					running = true;
					memset(&active_nat, 0, sizeof(active_nat));
					fprintf(stderr, "hakios-hotspotd: hotspot active SSID=\"%s\" (en2=172.20.10.1/28 if=%d bpf=%d dns=%d)\n",
					    conf.ssid, if_ok ? 1 : 0, bpf_fd >= 0 ? 1 : 0, dns_fd >= 0 ? 1 : 0);
					fflush(stderr);
				} else if (err != last_start_error) {
					last_start_error = err;
					fprintf(stderr, "hakios-hotspotd: SoftAP start failed (%d)\n", err);
					fflush(stderr);
				}
			}

			if (running) {
				struct hakios_hotspot_nat_cfg want_nat;
				memset(&want_nat, 0, sizeof(want_nat));
				if (find_upstream(&want_nat)) {
					if (memcmp(&want_nat, &active_nat, sizeof(want_nat)) != 0) {
						if (set_nat_config(&want_nat) == 0) {
							active_nat = want_nat;
							probe_gateway_arp(want_nat.gateway_ip);
							fprintf(stderr, "hakios-hotspotd: NAT enabled via en%u\n",
							    want_nat.upstream_unit);
							fflush(stderr);
						}
					}
				} else if (active_nat.enable) {
					struct hakios_hotspot_nat_cfg off;
					memset(&off, 0, sizeof(off));
					(void)set_nat_config(&off);
					memset(&active_nat, 0, sizeof(active_nat));
				}
			}
		}

		struct pollfd fds[2 + DNS_PENDING_MAX];
		nfds_t nfds = 0;
		int bpf_idx = -1, dns_idx = -1;
		int pend_idx[DNS_PENDING_MAX];
		if (bpf_fd >= 0) {
			bpf_idx = (int)nfds;
			fds[nfds].fd = bpf_fd;
			fds[nfds].events = POLLIN;
			nfds++;
		}
		if (dns_fd >= 0) {
			dns_idx = (int)nfds;
			fds[nfds].fd = dns_fd;
			fds[nfds].events = POLLIN;
			nfds++;
		}
		for (unsigned i = 0; i < DNS_PENDING_MAX; i++) {
			pend_idx[i] = -1;
			if (pending[i].fd >= 0) {
				if (now - pending[i].created > 5) {
					close(pending[i].fd);
					pending[i].fd = -1;
				} else {
					pend_idx[i] = (int)nfds;
					fds[nfds].fd = pending[i].fd;
					fds[nfds].events = POLLIN;
					nfds++;
				}
			}
		}

		if (nfds == 0) {
			sleep(1);
			continue;
		}
		int pr = poll(fds, nfds, 500);
		if (pr <= 0) {
			continue;
		}

		if (bpf_idx >= 0 && (fds[bpf_idx].revents & POLLIN) && bpf_buf != NULL) {
			ssize_t n = read(bpf_fd, bpf_buf, bpf_blen);
			if (n > 0) {
				uint8_t *p = bpf_buf;
				uint8_t *end = bpf_buf + n;
				while (p + sizeof(struct bpf_hdr) <= end) {
					struct bpf_hdr *bh = (struct bpf_hdr *)p;
					if (p + bh->bh_hdrlen + bh->bh_caplen > end) {
						break;
					}
					uint8_t reply[HOTSPOT_DHCP_FRAME_MAX];
					unsigned rlen = hotspot_dhcp_handle_frame(&dhcp,
					    p + bh->bh_hdrlen, bh->bh_caplen, mono_sec(), reply);
					if (rlen != 0u) {
						ssize_t written = write(bpf_fd, reply, rlen);
						if (dhcp_diagnostics < 16u) {
							dhcp_diagnostics++;
							fprintf(stderr, "hakios-hotspotd: DHCP reply type=%u bytes=%u written=%zd\n",
							    reply[14u + 20u + 8u + 242u], rlen, written);
							fflush(stderr);
						}
					}
					p += BPF_WORDALIGN(bh->bh_hdrlen + bh->bh_caplen);
				}
			}
		}

		if (dns_idx >= 0 && (fds[dns_idx].revents & POLLIN)) {
			uint8_t q[1500];
			struct sockaddr_in cli;
			socklen_t clen = sizeof(cli);
			ssize_t qlen = recvfrom(dns_fd, q, sizeof(q), 0, (struct sockaddr *)&cli, &clen);
			if (qlen >= 12) {
				int slot = -1;
				for (unsigned i = 0; i < DNS_PENDING_MAX; i++) {
					if (pending[i].fd < 0) {
						slot = (int)i;
						break;
					}
				}
				if (slot >= 0) {
					int ufd = socket(AF_INET, SOCK_DGRAM, 0);
					if (ufd >= 0) {
						fcntl(ufd, F_SETFL, O_NONBLOCK);
						struct sockaddr_in up;
						memset(&up, 0, sizeof(up));
						up.sin_family = AF_INET;
						up.sin_port = htons(53);
						up.sin_addr.s_addr = htonl(read_upstream_dns());
						if (sendto(ufd, q, (size_t)qlen, 0, (struct sockaddr *)&up, sizeof(up)) == qlen) {
							pending[slot].fd = ufd;
							pending[slot].client = cli;
							pending[slot].created = now;
						} else {
							close(ufd);
						}
					}
				}
			}
		}

		for (unsigned i = 0; i < DNS_PENDING_MAX; i++) {
			if (pend_idx[i] >= 0 && (fds[pend_idx[i]].revents & POLLIN)) {
				uint8_t ans[1500];
				ssize_t alen = recv(pending[i].fd, ans, sizeof(ans), 0);
				if (alen >= 12 && dns_fd >= 0) {
					(void)sendto(dns_fd, ans, (size_t)alen, 0,
					    (struct sockaddr *)&pending[i].client, sizeof(pending[i].client));
				}
				close(pending[i].fd);
				pending[i].fd = -1;
			}
		}
	}

	if (running) {
		struct hakios_hotspot_nat_cfg off;
		memset(&off, 0, sizeof(off));
		(void)set_nat_config(&off);
		(void)set_ap_config(NULL, false);
	}
	if (bpf_fd >= 0) {
		close(bpf_fd);
	}
	if (dns_fd >= 0) {
		close(dns_fd);
	}
	free(bpf_buf);
	return 0;
}
