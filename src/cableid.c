/* SPDX-License-Identifier: GPL-3.0-only */
/* See cableid.h for what this makes and why. */
#include "cableid.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* 10.42.T.4k+1 with T from 2 to 255: 254 third octets of 64 blocks */
#define NET_A       10
#define NET_B       42
#define FIRST_T     2
#define BLOCKS      (254u * 64u)

/* The serial as one word: anything up to its first NUL, line end or space
 * after spaces before it, into `out`. Its length. */
static size_t word_of(const char *s, char *out, size_t n)
{
	size_t len = 0;

	if (!n) return 0;
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
	while (s[len] && s[len] != ' ' && s[len] != '\t' && s[len] != '\n' && s[len] != '\r' && len + 1 < n) {
		out[len] = s[len];
		len++;
	}
	out[len] = '\0';
	return len;
}

static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* SHA-256, FIPS 180-4: plain and small, as src/p2d/sha1.c is SHA-1; the
 * boot helper runs before anything else and links nothing but libc */
static const uint32_t K256[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR32(x, k) (((x) >> (k)) | ((x) << (32 - (k))))

static void sha256_block(uint32_t h[8], const uint8_t b[64])
{
	uint32_t w[64], v[8], t1, t2;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)b[4 * i] << 24 | (uint32_t)b[4 * i + 1] << 16 | (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
	for (i = 16; i < 64; i++)
		w[i] = (ROR32(w[i - 2], 17) ^ ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
		       (ROR32(w[i - 15], 7) ^ ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
	memcpy(v, h, sizeof v);
	for (i = 0; i < 64; i++) {
		t1 = v[7] + (ROR32(v[4], 6) ^ ROR32(v[4], 11) ^ ROR32(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) +
		     K256[i] + w[i];
		t2 = (ROR32(v[0], 2) ^ ROR32(v[0], 13) ^ ROR32(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
		memmove(v + 1, v, 7 * sizeof v[0]);
		v[4] += t1;
		v[0] = t1 + t2;
	}
	for (i = 0; i < 8; i++) h[i] += v[i];
}

void cableid_sha256(const void *data, size_t n, uint8_t out[32])
{
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
	                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	const uint8_t *p = data;
	uint8_t last[128];
	size_t rest = n % 64, tail;
	uint64_t bits = (uint64_t)n * 8;
	int i;

	for (; n >= 64; n -= 64, p += 64) sha256_block(h, p);
	/* The rest, a 1 bit, zeros, and the length in bits: one block or two */
	memset(last, 0, sizeof last);
	memcpy(last, p, rest);
	last[rest] = 0x80;
	tail = rest < 56 ? 64 : 128;
	for (i = 0; i < 8; i++) last[tail - 1 - i] = (uint8_t)(bits >> (8 * i));
	sha256_block(h, last);
	if (tail == 128) sha256_block(h, last + 64);
	for (i = 0; i < 8; i++) {
		out[4 * i] = (uint8_t)(h[i] >> 24);
		out[4 * i + 1] = (uint8_t)(h[i] >> 16);
		out[4 * i + 2] = (uint8_t)(h[i] >> 8);
		out[4 * i + 3] = (uint8_t)h[i];
	}
}

static bool device_ok(const char *d)
{
	size_t i;

	if (!d || !d[0]) return false;
	for (i = 0; d[i]; i++)
		if (i >= CABLEID_DEVICE_MAX || !((d[i] >= 'a' && d[i] <= 'z') || (d[i] >= '0' && d[i] <= '9')))
			return false;
	return true;
}

bool cableid_make(const char *device, const char *serial, cable_id *out)
{
	char w[128], msg[sizeof CABLEID_SALT + sizeof w];
	uint8_t d[32];
	uint64_t h = 0;
	unsigned idx, t, base, k;

	memset(out, 0, sizeof *out);
	if (!device_ok(device) || !serial || !word_of(serial, w, sizeof w)) return false;
	/* One hash, its bytes each used once: the block from the first eight,
	 * the MACs from the next four, the name from the two after */
	snprintf(msg, sizeof msg, "%s%s", CABLEID_SALT, w);
	cableid_sha256(msg, strlen(msg), d);
	for (k = 0; k < 8; k++) h = h << 8 | d[k];
	idx = (unsigned)(h % BLOCKS);
	t = FIRST_T + idx / 64u;
	base = (idx % 64u) * 4u;
	snprintf(out->addr, sizeof out->addr, "%d.%d.%u.%u", NET_A, NET_B, t, base + 1);
	snprintf(out->peer, sizeof out->peer, "%d.%d.%u.%u", NET_A, NET_B, t, base + 2);
	snprintf(out->dev_mac, sizeof out->dev_mac, "02:%02x:%02x:%02x:%02x:01", d[8], d[9], d[10], d[11]);
	snprintf(out->host_mac, sizeof out->host_mac, "02:%02x:%02x:%02x:%02x:02", d[8], d[9], d[10], d[11]);
	snprintf(out->name, sizeof out->name, "%s-%02x%02x", device, d[12], d[13]);
	return true;
}

bool cableid_other_end(const char *addr, const char *mask, char *out, size_t n)
{
	struct in_addr a, m;
	uint32_t v;

	if (n) out[0] = '\0';
	if (!addr || !mask || inet_pton(AF_INET, addr, &a) != 1 || inet_pton(AF_INET, mask, &m) != 1) return false;
	if (ntohl(m.s_addr) != 0xFFFFFFFCu) return false;
	v = ntohl(a.s_addr);
	if ((v & 3u) == 1u) v += 1;
	else if ((v & 3u) == 2u) v -= 1;
	else return false;
	a.s_addr = htonl(v);
	return inet_ntop(AF_INET, &a, out, (socklen_t)n) != NULL;
}

bool cableid_if_peer(const char *ifname, char *own, size_t on, char *peer, size_t pn)
{
	struct ifaddrs *all, *p;
	bool ok = false;

	if (on) own[0] = '\0';
	if (pn) peer[0] = '\0';
	if (getifaddrs(&all) != 0) return false;
	for (p = all; p && !ok; p = p->ifa_next) {
		char mask[INET_ADDRSTRLEN];

		if (!p->ifa_addr || !p->ifa_netmask || p->ifa_addr->sa_family != AF_INET ||
		    (ifname && strcmp(p->ifa_name, ifname)))
			continue;
		if (!inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)p->ifa_addr)->sin_addr, own, (socklen_t)on) ||
		    !inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)p->ifa_netmask)->sin_addr, mask, sizeof mask))
			continue;
		ok = cableid_other_end(own, mask, peer, pn);
	}
	freeifaddrs(all);
	return ok;
}

size_t cableid_udhcpd_conf(const cable_id *id, const char *leases, char *out, size_t n)
{
	int len = snprintf(out, n,
	                   "# The computer on this handheld's USB cable, given the one address beside\n"
	                   "# the handheld's own (ZyperOS's src/cableid.h). No router and no DNS: the\n"
	                   "# link reaches the handheld and nothing else.\n"
	                   "interface usb0\n"
	                   "start %s\n"
	                   "end %s\n"
	                   "max_leases 1\n"
	                   "option subnet " CABLEID_MASK "\n"
	                   "option lease 86400\n"
	                   "lease_file %s\n",
	                   id->peer, id->peer, leases);

	return len > 0 && (size_t)len < n ? (size_t)len : 0;
}

/* A small file's first word; false when there is none */
static bool read_word(const char *path, char *out, size_t n)
{
	char buf[160];
	ssize_t got;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (n) out[0] = '\0';
	if (fd < 0) return false;
	got = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (got <= 0) return false;
	buf[got] = '\0';
	return word_of(buf, out, n) > 0;
}

/* A serial of zeros is no unit's */
static bool all_zero(const char *s)
{
	for (; *s; s++)
		if (*s != '0') return false;
	return true;
}

/* A made value as it is kept: sixteen hex digits */
static bool made_ok(const char *s)
{
	size_t i;

	for (i = 0; s[i]; i++)
		if (!is_hex(s[i])) return false;
	return i == 16;
}

/* The folder `path` is in, and the one over it (the card's .userdata on a
 * new card): made where missing */
static void parents_of(const char *path)
{
	char dir[300];
	char *slash;

	snprintf(dir, sizeof dir, "%s", path);
	if (!(slash = strrchr(dir, '/')) || slash == dir) return;
	*slash = '\0';
	if (access(dir, F_OK) == 0) return;
	if ((slash = strrchr(dir, '/')) && slash != dir) {
		*slash = '\0';
		mkdir(dir, 0755);
		*slash = '/';
	}
	mkdir(dir, 0755);
}

/* `value` kept at `path` unless a value is there already: written beside
 * it, then linked in, which never replaces one (moved in on a card with no
 * links). What `path` holds after,
 * into `out`; false when it holds nothing. */
static bool keep_at(const char *path, const char *value, char *out, size_t n)
{
	char tmp[320], line[24];
	int fd;

	parents_of(path);
	snprintf(tmp, sizeof tmp, "%s.%ld", path, (long)getpid());
	snprintf(line, sizeof line, "%s\n", value);
	if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) >= 0) {
		bool whole = write(fd, line, strlen(line)) == (ssize_t)strlen(line) && fsync(fd) == 0;

		close(fd);
		/* Taken already (EEXIST): the one there is read back below */
		if (whole && link(tmp, path) != 0 && errno != EEXIST &&
		    access(path, F_OK) != 0) {
			/* A card in FAT or exFAT has no links (EPERM): moved in
			 * instead. Without this nothing was ever kept there, and each
			 * start made another value and waited for the card to take a
			 * file it then lost. */
			if (rename(tmp, path) != 0)
				fprintf(stderr, "cable: couldn't keep %s: %s\n", path, strerror(errno));
		}
		unlink(tmp);
	}
	return read_word(path, out, n) && made_ok(out);
}

bool cableid_serial(const char *dt, const char *const *keeps, int nkeeps, char *out, size_t n)
{
	unsigned char rnd[8];
	char made[24], got[24];
	int i, j, fd;
	bool have = false;

	if (dt && read_word(dt, out, n) && !all_zero(out)) return true;
	for (i = 0; i < nkeeps; i++)
		if (keeps[i] && read_word(keeps[i], out, n) && made_ok(out)) {
			/* The places before it given it too, where they have none: a
			 * card that could not take it when it was made */
			for (j = 0; j < i; j++)
				if (keeps[j]) keep_at(keeps[j], out, got, sizeof got);
			return true;
		}
	if ((fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC)) < 0) return false;
	if (read(fd, rnd, sizeof rnd) != (ssize_t)sizeof rnd) {
		close(fd);
		return false;
	}
	close(fd);
	for (i = 0; i < 8; i++) snprintf(made + 2 * i, 3, "%02x", rnd[i]);
	/* The first place that keeps one decides it; the others are given that
	 * one, so a card and /run never say two */
	for (i = 0; i < nkeeps; i++) {
		if (!keeps[i]) continue;
		if (keep_at(keeps[i], made, got, sizeof got)) {
			if (!have) snprintf(made, sizeof made, "%s", got);
			have = true;
		}
	}
	snprintf(out, n, "%s", made);
	return true;
}

bool cableid_write(const char *path, const char *text)
{
	char tmp[320];
	size_t len = strlen(text);
	bool ok;
	int fd;

	snprintf(tmp, sizeof tmp, "%s.%ld", path, (long)getpid());
	if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) < 0) return false;
	ok = write(fd, text, len) == (ssize_t)len;
	close(fd);
	if (ok) ok = rename(tmp, path) == 0;
	if (!ok) unlink(tmp);
	return ok;
}
