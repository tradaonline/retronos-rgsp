/* SPDX-License-Identifier: GPL-3.0-only */
/* Native on-device System Update client for Retronos on the Anbernic RG SP,
 * from the TrimUI Smart Pro S's (the Trimui repo's tools/tg5050-update.c):
 *   zyperos-update <check|download|rollback|confirm|status>
 *                  [--card DIR] [--device NAME] [--channel STABLE|TEST] [--source URL]
 *
 * Implements zyperos.elf's status/lock/latest-system.txt contract (src/main.c,
 * src/sysupdate.c, src/update_screen.c), the same as the Smart Pro S's, and
 * stages verified files where the RG SP's writers take them, each with its
 * SHA-256 beside it (FILE.sha256, written before the file is renamed into
 * place): the system SquashFS as <card>/.dev/root-update.squashfs, written
 * to p5 by the initramfs at the next boot (tools/build-rgsp-plastron-image.py),
 * and, when a release carries one and p4 does not already hold it, the boot
 * image (the manifest's kernel_* fields) as <card>/.dev/boot-update.img,
 * written to p4 by rgsp-boot-update as the new system starts. The manifest's
 * p4_* fields are the Smart Pro S's ext4 ramdisk partition, which the RG SP
 * does not have: never used here. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <ctype.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <openssl/evp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* Default OTA manifest URLs on GitHub Releases (override locally via
 * <card>/.userdata/rgsp/update/source, e.g. LAN filesrv during dev). */
#define DEFAULT_STABLE_URL \
	"https://github.com/tradaonline/retronos-rgsp/releases/latest/download/retronos-rgsp-update.txt"
#define DEFAULT_TEST_URL \
	"https://github.com/tradaonline/retronos-rgsp/releases/latest/download/retronos-rgsp-test-update.txt"

#define MANIFEST_NAME_STABLE "retronos-rgsp-update.txt"
#define MANIFEST_NAME_TEST   "retronos-rgsp-test-update.txt"
#define MIN_BATTERY_PCT      25
#define SPACE_MARGIN_BYTES   (32ULL * 1024ULL * 1024ULL)
#define UP_PATH_BUF          1024
#define UP_DIR_BUF           512

typedef struct {
	char version[32];
	unsigned long long size;
	char sha256[65];
	char url[1024];
	unsigned long long kernel_size;
	char kernel_sha256[65];
	char kernel_url[1024];
	unsigned long long p4_size;
	char p4_sha256[65];
	char p4_url[1024];
	char notes[16][256];
	int nnotes;
} manifest_t;

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} mem_buf;

static struct {
	char card[UP_DIR_BUF];
	char device[64];
	char channel[16];
	char state_dir[UP_PATH_BUF - 128];
	char root_dir[UP_PATH_BUF - 128];
	char installed[32];
	char source_override[768];
} g_cfg;

static void copy_trunc(char *dst, size_t n, const char *src)
{
	if (!n) return;
	snprintf(dst, n, "%.*s", (int)(n - 1), src ? src : "");
}

static int mkdir_p(const char *path, mode_t mode)
{
	char tmp[UP_PATH_BUF];
	size_t len;

	copy_trunc(tmp, sizeof tmp, path);
	len = strlen(tmp);
	if (len == 0) return 0;
	if (tmp[len - 1] == '/') tmp[len - 1] = '\0';
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			if (mkdir(tmp, mode) != 0 && errno != EEXIST) return -1;
			*p = '/';
		}
	}
	if (mkdir(tmp, mode) != 0 && errno != EEXIST) return -1;
	return 0;
}

static bool read_first_line(const char *path, char *buf, size_t n)
{
	FILE *f = fopen(path, "r");

	if (!f) { buf[0] = '\0'; return false; }
	if (!fgets(buf, (int)n, f)) buf[0] = '\0';
	fclose(f);
	buf[strcspn(buf, "\r\n")] = '\0';
	return buf[0] != '\0';
}

static int su_version_cmp(const char *a, const char *b)
{
	for (int i = 0; i < 3; i++) {
		char *ea, *eb;
		unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);
		if (x != y) return x < y ? -1 : 1;
		a = ea;
		b = eb;
		if (*a == '.') a++;
		if (*b == '.') b++;
	}
	if (*a == '-' && *b != '-') return -1;
	if (*b == '-' && *a != '-') return 1;
	if (*a != '-') return strcmp(a, b) < 0 ? -1 : strcmp(a, b) > 0;
	a++;
	b++;
	while (*a && *b) {
		size_t na = strcspn(a, "."), nb = strcspn(b, ".");
		int da = na && strspn(a, "0123456789") >= na;
		int db = nb && strspn(b, "0123456789") >= nb;

		if (da && db) {
			unsigned long x = strtoul(a, NULL, 10), y = strtoul(b, NULL, 10);
			if (x != y) return x < y ? -1 : 1;
		} else if (da != db) {
			return da ? -1 : 1;
		} else {
			int c = memcmp(a, b, na < nb ? na : nb);
			if (c) return c < 0 ? -1 : 1;
			if (na != nb) return na < nb ? -1 : 1;
		}
		a += na;
		b += nb;
		if (*a == '.') a++;
		if (*b == '.') b++;
	}
	return *a ? 1 : *b ? -1 : 0;
}

static void write_status(const char *state, const char *version,
                         unsigned long long download, unsigned long long done,
                         unsigned long long total, unsigned long long need,
                         const char *msg)
{
	char path[UP_PATH_BUF], tmp[UP_PATH_BUF];
	FILE *f;

	snprintf(path, sizeof path, "%s/status", g_cfg.state_dir);
	snprintf(tmp, sizeof tmp, "%s/status.tmp", g_cfg.state_dir);
	f = fopen(tmp, "w");
	if (!f) return;
	fprintf(f, "state %s\n", state);
	fprintf(f, "installed %s\n", g_cfg.installed);
	if (version && version[0]) fprintf(f, "version %s\n", version);
	fprintf(f, "kind system\n");
	if (download > 0) fprintf(f, "download %llu\n", download);
	if (done > 0)     fprintf(f, "done %llu\n", done);
	if (total > 0)    fprintf(f, "total %llu\n", total);
	if (need > 0)     fprintf(f, "need %llu\n", need);
	if (msg && msg[0]) fprintf(f, "message %s\n", msg);
	/* This program has a cancel (cmd_cancel): the page offers it */
	fprintf(f, "cancel yes\n");
	fprintf(f, "time %lld\n", (long long)time(NULL));
	fflush(f);
	fsync(fileno(f));
	fclose(f);
	rename(tmp, path);
}

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
	mem_buf *b = userdata;
	size_t n = size * nmemb;

	if (b->len + n + 1 > 4u * 1024u * 1024u) return 0;
	if (b->len + n + 1 > b->cap) {
		size_t ncap = b->cap ? b->cap * 2 : 8192;
		while (ncap < b->len + n + 1) ncap *= 2;
		char *p = realloc(b->data, ncap);
		if (!p) return 0;
		b->data = p;
		b->cap = ncap;
	}
	memcpy(b->data + b->len, ptr, n);
	b->len += n;
	b->data[b->len] = '\0';
	return n;
}

static void configure_curl_tls(CURL *curl)
{
	char cacert[UP_PATH_BUF];

	snprintf(cacert, sizeof cacert, "%s/cacert.pem", g_cfg.root_dir);
	if (access(cacert, R_OK) == 0)
		curl_easy_setopt(curl, CURLOPT_CAINFO, cacert);
}

static void resolve_manifest_url(char *out, size_t n)
{
	char src[768] = "";
	const char *mname = strcmp(g_cfg.channel, "test") == 0
	                  ? MANIFEST_NAME_TEST : MANIFEST_NAME_STABLE;

	if (g_cfg.source_override[0]) {
		copy_trunc(src, sizeof src, g_cfg.source_override);
	} else {
		char p[UP_PATH_BUF];
		snprintf(p, sizeof p, "%s/source", g_cfg.state_dir);
		read_first_line(p, src, sizeof src);
	}
	if (!src[0]) {
		copy_trunc(out, n,
		           strcmp(g_cfg.channel, "test") == 0 ? DEFAULT_TEST_URL : DEFAULT_STABLE_URL);
		return;
	}
	size_t l = strlen(src);
	if (l > 0 && src[l - 1] == '/')
		snprintf(out, n, "%s%s", src, mname);
	else if (l > 4 && strcmp(src + l - 4, ".txt") != 0)
		snprintf(out, n, "%s/%s", src, mname);
	else
		copy_trunc(out, n, src);
}

static void resolve_asset_url(const char *manifest_url, const char *raw, char *out, size_t n)
{
	if (strncmp(raw, "http://", 7) == 0 || strncmp(raw, "https://", 8) == 0 ||
	    strncmp(raw, "file://", 7) == 0) {
		copy_trunc(out, n, raw);
		return;
	}
	const char *slash = strrchr(manifest_url, '/');
	if (slash && n > 2) {
		int dirlen = (int)(slash - manifest_url);
		if (dirlen > (int)(n - 2)) dirlen = (int)(n - 2);
		if (dirlen < 0) dirlen = 0;
		snprintf(out, n, "%.*s/%.*s", dirlen, manifest_url,
		         (int)(n - (size_t)dirlen - 2), raw);
	} else {
		copy_trunc(out, n, raw);
	}
}

static bool valid_sha_hex(const char *s)
{
	if (strlen(s) != 64) return false;
	for (int i = 0; i < 64; i++)
		if (!isxdigit((unsigned char)s[i])) return false;
	return true;
}

static void lowercase_hex(char *s)
{
	for (int i = 0; s[i]; i++)
		s[i] = (char)tolower((unsigned char)s[i]);
}

static bool has_kernel(const manifest_t *m)
{
	return m->kernel_size > 0 && valid_sha_hex(m->kernel_sha256) && m->kernel_url[0];
}

/* The Smart Pro S's ext4 ramdisk partition: the RG SP has none */
static bool has_p4(const manifest_t *m)
{
	(void)m;
	return false;
}

/* p4 is the boot partition (named "boot", 131072 sectors, on the SD card)
 * and does not hold the release's boot image: its first kernel_size bytes are
 * not kernel_sha256. Read here as the writer reads it back (rgsp-boot-update). */
static bool boot_differs(const manifest_t *m);
static bool parse_manifest(const char *text, const char *manifest_url, manifest_t *m)
{
	char hdr[64] = "";
	const char *p = text;
	bool saw_hdr = false;

	memset(m, 0, sizeof *m);
	while (p && *p) {
		const char *e = strchr(p, '\n');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		char line[1280];

		if (n >= sizeof line) n = sizeof line - 1;
		memcpy(line, p, n);
		line[n] = '\0';
		if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
		p = e ? e + 1 : NULL;

		if (!line[0] || line[0] == '#') continue;
		if (!saw_hdr) {
			copy_trunc(hdr, sizeof hdr, line);
			if (strcmp(hdr, "retronos-update 1") != 0) return false;
			saw_hdr = true;
			continue;
		}
		if (strncmp(line, "version ", 8) == 0) {
			copy_trunc(m->version, sizeof m->version, line + 8);
		} else if (strncmp(line, "size ", 5) == 0) {
			m->size = strtoull(line + 5, NULL, 10);
		} else if (strncmp(line, "sha256 ", 7) == 0) {
			copy_trunc(m->sha256, sizeof m->sha256, line + 7);
			lowercase_hex(m->sha256);
		} else if (strncmp(line, "url ", 4) == 0) {
			resolve_asset_url(manifest_url, line + 4, m->url, sizeof m->url);
		} else if (strncmp(line, "kernel_size ", 12) == 0) {
			m->kernel_size = strtoull(line + 12, NULL, 10);
		} else if (strncmp(line, "kernel_sha256 ", 14) == 0) {
			copy_trunc(m->kernel_sha256, sizeof m->kernel_sha256, line + 14);
			lowercase_hex(m->kernel_sha256);
		} else if (strncmp(line, "kernel_url ", 11) == 0) {
			resolve_asset_url(manifest_url, line + 11, m->kernel_url, sizeof m->kernel_url);
		} else if (strncmp(line, "p4_size ", 8) == 0) {
			m->p4_size = strtoull(line + 8, NULL, 10);
		} else if (strncmp(line, "p4_sha256 ", 10) == 0) {
			copy_trunc(m->p4_sha256, sizeof m->p4_sha256, line + 10);
			lowercase_hex(m->p4_sha256);
		} else if (strncmp(line, "p4_url ", 7) == 0) {
			resolve_asset_url(manifest_url, line + 7, m->p4_url, sizeof m->p4_url);
		} else if (strncmp(line, "note ", 5) == 0 && m->nnotes < 16) {
			copy_trunc(m->notes[m->nnotes++], sizeof m->notes[0], line + 5);
		}
	}
	return saw_hdr && m->version[0] && m->size > 0 && valid_sha_hex(m->sha256) && m->url[0];
}

static bool write_latest_system(const manifest_t *m)
{
	char path[UP_PATH_BUF], tmp[UP_PATH_BUF];
	FILE *f;

	snprintf(path, sizeof path, "%s/latest-system.txt", g_cfg.state_dir);
	snprintf(tmp, sizeof tmp, "%s/latest-system.txt.tmp", g_cfg.state_dir);
	f = fopen(tmp, "w");
	if (!f) return false;
	fprintf(f, "#version %s\n#size %llu\n#sha256 %s\n#url %s\n",
	        m->version, m->size, m->sha256, m->url);
	if (has_kernel(m))
		fprintf(f, "#kernel_size %llu\n#kernel_sha256 %s\n#kernel_url %s\n",
		        m->kernel_size, m->kernel_sha256, m->kernel_url);
	if (has_p4(m))
		fprintf(f, "#p4_size %llu\n#p4_sha256 %s\n#p4_url %s\n",
		        m->p4_size, m->p4_sha256, m->p4_url);
	for (int i = 0; i < m->nnotes; i++)
		fprintf(f, "note %s\n", m->notes[i]);
	fflush(f);
	fsync(fileno(f));
	fclose(f);
	return rename(tmp, path) == 0;
}

static bool load_cached_manifest(manifest_t *m)
{
	char path[UP_PATH_BUF], line[1280];
	FILE *f;

	memset(m, 0, sizeof *m);
	snprintf(path, sizeof path, "%s/latest-system.txt", g_cfg.state_dir);
	f = fopen(path, "r");
	if (!f) return false;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (strncmp(line, "#version ", 9) == 0)
			copy_trunc(m->version, sizeof m->version, line + 9);
		else if (strncmp(line, "#size ", 6) == 0)
			m->size = strtoull(line + 6, NULL, 10);
		else if (strncmp(line, "#sha256 ", 8) == 0)
			copy_trunc(m->sha256, sizeof m->sha256, line + 8);
		else if (strncmp(line, "#url ", 5) == 0)
			copy_trunc(m->url, sizeof m->url, line + 5);
		else if (strncmp(line, "#kernel_size ", 13) == 0)
			m->kernel_size = strtoull(line + 13, NULL, 10);
		else if (strncmp(line, "#kernel_sha256 ", 15) == 0)
			copy_trunc(m->kernel_sha256, sizeof m->kernel_sha256, line + 15);
		else if (strncmp(line, "#kernel_url ", 12) == 0)
			copy_trunc(m->kernel_url, sizeof m->kernel_url, line + 12);
		else if (strncmp(line, "#p4_size ", 9) == 0)
			m->p4_size = strtoull(line + 9, NULL, 10);
		else if (strncmp(line, "#p4_sha256 ", 11) == 0)
			copy_trunc(m->p4_sha256, sizeof m->p4_sha256, line + 11);
		else if (strncmp(line, "#p4_url ", 8) == 0)
			copy_trunc(m->p4_url, sizeof m->p4_url, line + 8);
		else if (strncmp(line, "note ", 5) == 0 && m->nnotes < 16)
			copy_trunc(m->notes[m->nnotes++], sizeof m->notes[0], line + 5);
	}
	fclose(f);
	return m->version[0] && m->size > 0 && valid_sha_hex(m->sha256) && m->url[0];
}

/* The last fetch_manifest was answered 404: the server is there and has
 * no manifest at that address, which on GitHub is a repository with no
 * release yet (releases/latest/download/... of none) or a release without
 * this channel's manifest. Not a failure of the network: nothing published. */
static bool g_none_published;

static bool fetch_manifest(manifest_t *m, char *err, size_t errn)
{
	char url[1280];
	CURL *curl;
	CURLcode rc;
	long code = 0;
	mem_buf buf = {0};

	resolve_manifest_url(url, sizeof url);
	curl = curl_easy_init();
	if (!curl) {
		snprintf(err, errn, "curl init failed");
		return false;
	}
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "Retronos-RGSP-OTA/1.0");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
	char eb[CURL_ERROR_SIZE] = "";
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, eb);
	configure_curl_tls(curl);

	rc = curl_easy_perform(curl);
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
	curl_easy_cleanup(curl);
	g_none_published = rc == CURLE_OK && strncmp(url, "http", 4) == 0 && code == 404;

	if (rc != CURLE_OK || (strncmp(url, "http", 4) == 0 && code != 200)) {
		snprintf(err, errn, "fetch failed (%s, rc=%d, http %ld)",
		         eb[0] ? eb : curl_easy_strerror(rc), (int)rc, code);
		free(buf.data);
		return false;
	}
	if (!buf.data || !parse_manifest(buf.data, url, m)) {
		snprintf(err, errn, "invalid manifest");
		free(buf.data);
		return false;
	}
	free(buf.data);
	write_latest_system(m);
	return true;
}

static bool meta_matches_file(const char *path, const char *meta_path, const char *version,
                              unsigned long long exp_size, const char *exp_sha)
{
	char line[256], ver[32] = "", sha[65] = "";
	struct stat st;
	unsigned long long sz = 0;

	if (stat(path, &st) != 0 || (unsigned long long)st.st_size != exp_size) return false;
	if (!read_first_line(meta_path, line, sizeof line)) return false;
	if (sscanf(line, "%31s %llu %64s", ver, &sz, sha) != 3) return false;
	return strcmp(ver, version) == 0 && sz == exp_size && strcmp(sha, exp_sha) == 0;
}

/* True when /sys/class/block/<name>/uevent carries PARTNAME=<want> (GPT name). */
static bool sd_part_named(const char *name, const char *want)
{
	char path[256], line[160];
	size_t wlen = strlen(want);
	bool found = false;
	FILE *f;

	snprintf(path, sizeof path, "/sys/class/block/%s/uevent", name);
	f = fopen(path, "r");
	if (!f) return false;
	while (fgets(line, sizeof line, f)) {
		if (strncmp(line, "PARTNAME=", 9) == 0 && strncmp(line + 9, want, wlen) == 0 &&
		    (line[9 + wlen] == '\n' || line[9 + wlen] == '\0')) {
			found = true;
			break;
		}
	}
	fclose(f);
	return found;
}

static bool find_verified_sd_p4(char *dev_out, size_t dev_n)
{
	DIR *d = opendir("/sys/class/block");
	struct dirent *de;

	if (!d) return false;
	while ((de = readdir(d)) != NULL) {
		const char *name = de->d_name;
		size_t nlen = strlen(name);
		char disk[128], pbuf[256], val[64];
		unsigned long long size = 0;

		if (strncmp(name, "mmcblk", 6) != 0 || nlen < 9 || strcmp(name + nlen - 2, "p4") != 0)
			continue;
		if (nlen - 2 >= sizeof disk) continue;
		memcpy(disk, name, nlen - 2);
		disk[nlen - 2] = '\0';

		snprintf(pbuf, sizeof pbuf, "/sys/class/block/%s/device/type", disk);
		if (!read_first_line(pbuf, val, sizeof val) || strcmp(val, "SD") != 0) continue;
		/* Identify p4 by its GPT name and size, not its start sector: the
		 * compact layout (128 MiB p1) and the legacy 5 GiB p1 layout place
		 * the ramdisk partition at different offsets. */
		if (!sd_part_named(name, "ramdisk")) continue;
		snprintf(pbuf, sizeof pbuf, "/sys/class/block/%s/size", name);
		if (!read_first_line(pbuf, val, sizeof val)) continue;
		size = strtoull(val, NULL, 10);
		if (size != 16384ULL) continue;

		snprintf(dev_out, dev_n, "/dev/%.*s", (int)(dev_n > 6 ? dev_n - 6 : 0), name);
		closedir(d);
		return true;
	}
	closedir(d);
	return false;
}

static bool dev_is_mounted(const char *dev_path)
{
	FILE *f = fopen("/proc/mounts", "r");
	char line[512];
	size_t dlen = strlen(dev_path);
	bool found = false;

	if (!f) return true;
	while (fgets(line, sizeof line, f)) {
		if (strncmp(line, dev_path, dlen) == 0 && line[dlen] == ' ') {
			found = true;
			break;
		}
	}
	fclose(f);
	return found;
}

static bool file_sha256_n(const char *path, unsigned long long exact_bytes, char hex_out[65],
                          char *err, size_t errn)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	unsigned char buf[65536], md[EVP_MAX_MD_SIZE];
	unsigned int md_len = 0;
	unsigned long long left = exact_bytes;
	EVP_MD_CTX *ctx;
	ssize_t n;

	if (fd < 0) {
		snprintf(err, errn, "cannot open %s", path);
		return false;
	}
	ctx = EVP_MD_CTX_new();
	if (!ctx || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
		if (ctx) EVP_MD_CTX_free(ctx);
		close(fd);
		snprintf(err, errn, "sha256 init failed");
		return false;
	}
	while (exact_bytes == 0 || left > 0) {
		size_t want = sizeof buf;
		if (exact_bytes > 0 && left < want) want = (size_t)left;
		n = read(fd, buf, want);
		if (n < 0) {
			if (errno == EINTR) continue;
			EVP_MD_CTX_free(ctx);
			close(fd);
			snprintf(err, errn, "read failed");
			return false;
		}
		if (n == 0) break;
		if (EVP_DigestUpdate(ctx, buf, (size_t)n) != 1) {
			EVP_MD_CTX_free(ctx);
			close(fd);
			snprintf(err, errn, "sha256 update failed");
			return false;
		}
		if (exact_bytes > 0) left -= (unsigned long long)n;
	}
	close(fd);
	if ((exact_bytes > 0 && left != 0) ||
	    EVP_DigestFinal_ex(ctx, md, &md_len) != 1 || md_len != 32) {
		EVP_MD_CTX_free(ctx);
		snprintf(err, errn, "sha256 read failed");
		return false;
	}
	EVP_MD_CTX_free(ctx);
	for (unsigned i = 0; i < 32; i++)
		snprintf(hex_out + i * 2, 3, "%02x", md[i]);
	return true;
}

/* p4 and its sysfs folder: the card's, or a stand-in's for
 * tools/rgsp-update-check.sh (RGSP_UPDATE_P4, RGSP_UPDATE_P4_SYS) */
static const char *p4_dev_path(void)
{
	const char *e = getenv("RGSP_UPDATE_P4");
	return e && e[0] ? e : "/dev/mmcblk0p4";
}

static const char *p4_sys_path(void)
{
	const char *e = getenv("RGSP_UPDATE_P4_SYS");
	return e && e[0] ? e : "/sys/class/block/mmcblk0p4";
}

static bool boot_differs(const manifest_t *m)
{
	const char *blk = p4_sys_path();
	char p[256], val[64], hex[65] = "", dummy[128] = "";
	FILE *f;
	bool named = false;

	snprintf(p, sizeof p, "%s/size", blk);
	if (!read_first_line(p, val, sizeof val) || strtoull(val, NULL, 10) != 131072ULL)
		return false;
	snprintf(p, sizeof p, "%s/uevent", blk);
	if ((f = fopen(p, "r")) != NULL) {
		char line[128];
		while (fgets(line, sizeof line, f))
			if (!strcmp(line, "PARTNAME=boot\n")) named = true;
		fclose(f);
	}
	if (!named || m->kernel_size > 131072ULL * 512ULL) return false;
	if (!file_sha256_n(p4_dev_path(), m->kernel_size, hex, dummy, sizeof dummy)) return true;
	return strcmp(hex, m->kernel_sha256) != 0;
}

static bool p4_needs_update(const manifest_t *m, char *dev_out, size_t dev_n)
{
	char dev[64] = "", hex[65] = "", dummy[128] = "";

	if (!has_p4(m)) return false;
	if (!find_verified_sd_p4(dev, sizeof dev)) return false;
	if (dev_out && dev_n) copy_trunc(dev_out, dev_n, dev);
	if (!file_sha256_n(dev, m->p4_size, hex, dummy, sizeof dummy)) return true;
	return strcmp(hex, m->p4_sha256) != 0;
}

static bool staged_matches(const manifest_t *m, bool need_rootfs, bool need_kernel)
{
	char p[UP_PATH_BUF], meta[UP_PATH_BUF];

	if (need_rootfs) {
		snprintf(p, sizeof p, "%s/.dev/root-update.squashfs", g_cfg.card);
		snprintf(meta, sizeof meta, "%s/.dev/root-update.meta", g_cfg.card);
		if (!meta_matches_file(p, meta, m->version, m->size, m->sha256))
			return false;
	}
	if (need_kernel) {
		snprintf(p, sizeof p, "%s/.dev/boot-update.img", g_cfg.card);
		snprintf(meta, sizeof meta, "%s/.dev/boot-update.meta", g_cfg.card);
		if (!meta_matches_file(p, meta, m->version, m->kernel_size, m->kernel_sha256))
			return false;
	}
	return !p4_needs_update(m, NULL, 0);
}

static void record_applied_result_if_done(void)
{
	char pend[UP_PATH_BUF], dev_upd[UP_PATH_BUF], res[UP_PATH_BUF], line[128];
	char old_v[32] = "", new_v[32] = "";
	FILE *f;

	snprintf(pend, sizeof pend, "%s/pending_version", g_cfg.state_dir);
	snprintf(dev_upd, sizeof dev_upd, "%s/.dev/root-update.squashfs", g_cfg.card);
	if (access(dev_upd, F_OK) == 0) return;
	if (!read_first_line(pend, line, sizeof line)) return;
	if (sscanf(line, "%31s %31s", old_v, new_v) == 2 && strcmp(new_v, g_cfg.installed) == 0) {
		snprintf(res, sizeof res, "%s/result", g_cfg.state_dir);
		f = fopen(res, "w");
		if (f) {
			fprintf(f, "updated %s %s\n", old_v, new_v);
			fclose(f);
		}
	}
	unlink(pend);
}

static unsigned long long calc_update_bytes(const manifest_t *m, bool need_rootfs,
                                            bool need_kernel, bool need_p4)
{
	unsigned long long tot = 0;

	if (need_p4) tot += m->p4_size;
	if (need_kernel) tot += m->kernel_size;
	if (need_rootfs) tot += m->size;
	return tot;
}

static int cmd_check(void)
{
	manifest_t m;
	char err[128] = "";
	bool need_rootfs, need_kernel, need_p4;
	unsigned long long total_sz;

	write_status("checking", "", 0, 0, 0, 0, "");
	if (!fetch_manifest(&m, err, sizeof err)) {
		/* Nothing published is nothing newer: up to date, said why */
		if (g_none_published) {
			write_status("uptodate", g_cfg.installed, 0, 0, 0, 0, "no release published yet");
			return 0;
		}
		write_status("error", "", 0, 0, 0, 0, err);
		return 1;
	}
	need_rootfs = su_version_cmp(m.version, g_cfg.installed) > 0;
	need_kernel = has_kernel(&m) && boot_differs(&m);
	if (!need_rootfs && !need_kernel) {
		write_status("uptodate", g_cfg.installed, 0, 0, 0, 0, "");
		return 0;
	}
	need_p4 = p4_needs_update(&m, NULL, 0);
	total_sz = calc_update_bytes(&m, need_rootfs, need_kernel, need_p4);
	if (staged_matches(&m, need_rootfs, need_kernel)) {
		write_status("ready", m.version, total_sz, total_sz, total_sz, 0, "");
		return 0;
	}
	write_status("available", m.version, total_sz, 0, total_sz, 0, "");
	return 0;
}

/* The charger in, or MIN_BATTERY_PCT: every supply read, as the RG SP's
 * names differ from the Smart Pro S's (axp2202-battery, and the charger's) */
static bool battery_ok(void)
{
	DIR *d = opendir("/sys/class/power_supply");
	struct dirent *de;
	char p[512], buf[32];
	int cap = -1, online = 0;

	if (!d) return true;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.') continue;
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/online", de->d_name);
		if (read_first_line(p, buf, sizeof buf) && atoi(buf) == 1) online = 1;
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", de->d_name);
		if (read_first_line(p, buf, sizeof buf)) cap = atoi(buf);
	}
	closedir(d);
	return online || cap < 0 || cap >= MIN_BATTERY_PCT;
}

typedef struct {
	const char *version;
	unsigned long long total_all;
	unsigned long long base_all;
	curl_off_t resume_off;
	long long last_ms;
} dl_prog_t;

static long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static int dl_progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                          curl_off_t ultotal, curl_off_t ulnow)
{
	dl_prog_t *p = clientp;
	long long t = now_ms();
	unsigned long long done = p->base_all + (unsigned long long)(p->resume_off + dlnow);
	unsigned long long tot = p->total_all;

	(void)dltotal;
	(void)ultotal;
	(void)ulnow;
	if (done > tot && tot > 0) done = tot;
	if (t - p->last_ms >= 250) {
		p->last_ms = t;
		write_status("downloading", p->version, tot, done, tot, 0, "");
	}
	return 0;
}

static bool verify_asset_file(const char *path, unsigned long long exp_size, const char *exp_sha,
                              const void *magic, size_t magic_off, size_t magic_len,
                              const char *label, char *err, size_t errn)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	unsigned char mbuf[16];
	char hex[65];

	if (fd < 0 || fstat(fd, &st) != 0) {
		if (fd >= 0) close(fd);
		snprintf(err, errn, "cannot open staged %s", label);
		return false;
	}
	if ((unsigned long long)st.st_size != exp_size) {
		close(fd);
		snprintf(err, errn, "%s size mismatch (%llu != %llu)", label,
		         (unsigned long long)st.st_size, exp_size);
		return false;
	}
	if (magic_len > 0 && magic_len <= sizeof mbuf &&
	    (pread(fd, mbuf, magic_len, (off_t)magic_off) != (ssize_t)magic_len ||
	     memcmp(mbuf, magic, magic_len) != 0)) {
		close(fd);
		snprintf(err, errn, "invalid %s header", label);
		return false;
	}
	close(fd);
	if (!file_sha256_n(path, exp_size, hex, err, errn)) return false;
	if (strcmp(hex, exp_sha) != 0) {
		snprintf(err, errn, "%s sha256 mismatch", label);
		return false;
	}
	return true;
}

static bool download_to_part(const char *url, unsigned long long exp_size, const char *exp_sha,
                             const char *part_path, const char *part_meta, const char *version,
                             unsigned long long base_all, unsigned long long total_all,
                             bool *space_err, unsigned long long *space_need,
                             bool *stopped_err, unsigned long long *stopped_done,
                             char *err, size_t errn)
{
	struct statvfs vfs;
	struct stat st;
	curl_off_t resume_from = 0;
	char prev_sha[128] = "";
	FILE *fp;
	CURL *curl;
	CURLcode rc;
	long code = 0;
	dl_prog_t prog;

	if (stat(part_path, &st) == 0 && read_first_line(part_meta, prev_sha, sizeof prev_sha) &&
	    strcmp(prev_sha, exp_sha) == 0 && (unsigned long long)st.st_size <= exp_size) {
		resume_from = (curl_off_t)st.st_size;
	} else {
		unlink(part_path);
		unlink(part_meta);
		fp = fopen(part_meta, "w");
		if (fp) {
			fprintf(fp, "%s\n", exp_sha);
			fclose(fp);
		}
	}

	if (statvfs(g_cfg.card, &vfs) == 0) {
		unsigned long long free_b = (unsigned long long)vfs.f_bavail * vfs.f_frsize;
		unsigned long long remain = exp_size > (unsigned long long)resume_from
		                          ? exp_size - (unsigned long long)resume_from : 0;
		unsigned long long need = remain + SPACE_MARGIN_BYTES;
		if (free_b < need) {
			*space_err = true;
			*space_need = need;
			*stopped_done = base_all + (unsigned long long)resume_from;
			return false;
		}
	}

	if ((unsigned long long)resume_from >= exp_size)
		return true;

	fp = fopen(part_path, resume_from > 0 ? "ab" : "wb");
	if (!fp) {
		snprintf(err, errn, "cannot write .part");
		return false;
	}
	curl = curl_easy_init();
	if (!curl) {
		fclose(fp);
		snprintf(err, errn, "curl init failed");
		return false;
	}
	prog.version = version;
	prog.total_all = total_all;
	prog.base_all = base_all;
	prog.resume_off = resume_from;
	prog.last_ms = 0;

	char eb[CURL_ERROR_SIZE] = "";
	write_status("downloading", version, total_all,
	             base_all + (unsigned long long)resume_from, total_all, 0, "");
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, eb);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "Retronos-RGSP-OTA/1.0");
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
	if (resume_from > 0) curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, resume_from);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, dl_progress_cb);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &prog);
	configure_curl_tls(curl);

	rc = curl_easy_perform(curl);
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
	curl_easy_cleanup(curl);
	fflush(fp);
	fsync(fileno(fp));
	fclose(fp);

	bool http_ok = (strncmp(url, "http", 4) != 0) || code == 200 || code == 206;
	if (rc != CURLE_OK || !http_ok) {
		unsigned long long got = 0;
		if (stat(part_path, &st) == 0) got = (unsigned long long)st.st_size;
		snprintf(err, errn, "download stopped (%s, rc=%d, http %ld)",
		         eb[0] ? eb : curl_easy_strerror(rc), (int)rc, code);
		*stopped_err = true;
		*stopped_done = base_all + got;
		return false;
	}
	return true;
}

static bool flash_verified_p4(const char *part_path, const char *dev_path, const manifest_t *m,
                              char *err, size_t errn)
{
	int sfd, dfd;
	unsigned char buf[65536];
	ssize_t n;
	char hex[65] = "";

	if (dev_is_mounted(dev_path)) {
		snprintf(err, errn, "p4 busy (mounted)");
		return false;
	}
	sfd = open(part_path, O_RDONLY | O_CLOEXEC);
	if (sfd < 0) {
		snprintf(err, errn, "cannot open staged p4");
		return false;
	}
	dfd = open(dev_path, O_WRONLY | O_SYNC | O_CLOEXEC);
	if (dfd < 0) {
		close(sfd);
		snprintf(err, errn, "cannot open %s", dev_path);
		return false;
	}
	while ((n = read(sfd, buf, sizeof buf)) > 0) {
		size_t off = 0;
		while (off < (size_t)n) {
			ssize_t w = write(dfd, buf + off, (size_t)n - off);
			if (w < 0) {
				if (errno == EINTR) continue;
				close(sfd);
				close(dfd);
				snprintf(err, errn, "p4 write failed");
				return false;
			}
			off += (size_t)w;
		}
	}
	close(sfd);
	if (n < 0 || fsync(dfd) != 0) {
		close(dfd);
		snprintf(err, errn, "p4 sync failed");
		return false;
	}
	close(dfd);

	if (!file_sha256_n(dev_path, m->p4_size, hex, err, errn) ||
	    strcmp(hex, m->p4_sha256) != 0) {
		snprintf(err, errn, "p4 readback sha256 mismatch");
		return false;
	}
	return true;
}

static bool fetch_and_stage_asset(const char *url, unsigned long long exp_size, const char *exp_sha,
                                  const char *stem, const void *magic, size_t magic_off,
                                  size_t magic_len, const char *label, const char *version,
                                  unsigned long long base_all, unsigned long long total_all,
                                  const char *final_path, const char *meta_path,
                                  char *err, size_t errn)
{
	char part_path[UP_PATH_BUF], part_meta[UP_PATH_BUF];
	bool space_err = false, stopped_err = false;
	unsigned long long need = 0, sdone = 0;
	FILE *fp;

	snprintf(part_path, sizeof part_path, "%s/.dev/%s.part", g_cfg.card, stem);
	snprintf(part_meta, sizeof part_meta, "%s/.dev/%s.part.meta", g_cfg.card, stem);

	if (!download_to_part(url, exp_size, exp_sha, part_path, part_meta, version,
	                      base_all, total_all, &space_err, &need,
	                      &stopped_err, &sdone, err, errn)) {
		if (space_err)
			write_status("space", version, total_all, sdone, total_all, need, "");
		else if (stopped_err)
			write_status("stopped", version, total_all, sdone, total_all, 0, err);
		else
			write_status("error", version, total_all, 0, total_all, 0, err);
		return false;
	}

	write_status("verifying", version, total_all, base_all + exp_size, total_all, 0, "");
	if (!verify_asset_file(part_path, exp_size, exp_sha, magic, magic_off, magic_len,
	                       label, err, errn)) {
		unlink(part_path);
		unlink(part_meta);
		write_status("error", version, total_all, 0, total_all, 0, err);
		return false;
	}
	/* The RG SP's writers take a file only with its SHA-256 beside it:
	 * written first, so the file is never in place without it */
	{
		char sum_path[UP_PATH_BUF + 8];
		snprintf(sum_path, sizeof sum_path, "%s.sha256", final_path);
		fp = fopen(sum_path, "w");
		if (!fp || fprintf(fp, "%s\n", exp_sha) < 0 || fflush(fp) != 0 || fsync(fileno(fp)) != 0) {
			if (fp) fclose(fp);
			write_status("error", version, total_all, 0, total_all, 0, "cannot write .sha256");
			return false;
		}
		fclose(fp);
	}
	if (rename(part_path, final_path) != 0) {
		write_status("error", version, total_all, 0, total_all, 0, "rename failed");
		return false;
	}
	unlink(part_meta);
	if (meta_path) {
		fp = fopen(meta_path, "w");
		if (fp) {
			fprintf(fp, "%s %llu %s\n", version, exp_size, exp_sha);
			fflush(fp);
			fsync(fileno(fp));
			fclose(fp);
		}
	}
	return true;
}

static int cmd_download(void)
{
	manifest_t m;
	char err[128] = "", dev_dir[UP_PATH_BUF];
	char final_path[UP_PATH_BUF], meta_path[UP_PATH_BUF], pend_path[UP_PATH_BUF];
	char next_path[UP_PATH_BUF], next_meta[UP_PATH_BUF], boot_path[UP_PATH_BUF];
	char p4_dev[64] = "";
	bool need_rootfs, need_kernel, need_p4;
	unsigned long long total_sz, done_base = 0;

	if (!load_cached_manifest(&m) && !fetch_manifest(&m, err, sizeof err)) {
		write_status("error", "", 0, 0, 0, 0, err[0] ? err : "manifest missing");
		return 1;
	}
	need_rootfs = su_version_cmp(m.version, g_cfg.installed) > 0;
	need_kernel = has_kernel(&m) && boot_differs(&m);
	if (!need_rootfs && !need_kernel) {
		write_status("uptodate", g_cfg.installed, 0, 0, 0, 0, "");
		return 0;
	}
	need_p4 = p4_needs_update(&m, p4_dev, sizeof p4_dev);
	total_sz = calc_update_bytes(&m, need_rootfs, need_kernel, need_p4);

	if (staged_matches(&m, need_rootfs, need_kernel)) {
		write_status("ready", m.version, total_sz, total_sz, total_sz, 0, "");
		return 0;
	}
	if (!battery_ok()) {
		write_status("battery", m.version, total_sz, 0, total_sz, 0, "");
		return 1;
	}

	snprintf(dev_dir, sizeof dev_dir, "%s/.dev", g_cfg.card);
	if (mkdir_p(dev_dir, 0755) != 0) {
		write_status("error", m.version, total_sz, 0, total_sz, 0, "cannot create .dev");
		return 1;
	}

	/* The boot image is downloaded and checked first, but kept as
	 * boot-update.img.next, a name nothing at boot reads, until the system
	 * of the same release is staged and checked too (below): the boot
	 * image's writer (rgsp-boot-update) takes boot-update.img at any start,
	 * so one staged alone went into p4 under a system it did not come with
	 * (a download of 1.0.2 cut short and the handheld restarted,
	 * 2026-12-11) */
	snprintf(boot_path, sizeof boot_path, "%s/.dev/boot-update.img", g_cfg.card);
	snprintf(next_path, sizeof next_path, "%s/.dev/boot-update.img.next", g_cfg.card);
	snprintf(next_meta, sizeof next_meta, "%s/.dev/boot-update.next.meta", g_cfg.card);
	if (need_kernel) {
		snprintf(meta_path, sizeof meta_path, "%s/.dev/boot-update.meta", g_cfg.card);
		if (!meta_matches_file(boot_path, meta_path, m.version, m.kernel_size, m.kernel_sha256) &&
		    !meta_matches_file(next_path, next_meta, m.version, m.kernel_size, m.kernel_sha256)) {
			if (!fetch_and_stage_asset(m.kernel_url, m.kernel_size, m.kernel_sha256,
			                           "boot-update.img", "ANDROID!", 0, 8, "boot",
			                           m.version, done_base, total_sz,
			                           next_path, next_meta, err, sizeof err))
				return 1;
		}
		done_base += m.kernel_size;
	}

	if (need_rootfs) {
		snprintf(final_path, sizeof final_path, "%s/.dev/root-update.squashfs", g_cfg.card);
		snprintf(meta_path, sizeof meta_path, "%s/.dev/root-update.meta", g_cfg.card);
		if (!meta_matches_file(final_path, meta_path, m.version, m.size, m.sha256)) {
			if (!fetch_and_stage_asset(m.url, m.size, m.sha256, "root-update.squashfs",
			                           "hsqs", 0, 4, "squashfs", m.version,
			                           done_base, total_sz, final_path, meta_path,
			                           err, sizeof err))
				return 1;
		}
		snprintf(pend_path, sizeof pend_path, "%s/pending_version", g_cfg.state_dir);
		FILE *fp = fopen(pend_path, "w");
		if (fp) {
			fprintf(fp, "%s %s\n", g_cfg.installed, m.version);
			fflush(fp);
			fsync(fileno(fp));
			fclose(fp);
		}
	}

	/* The system staged and checked: now the boot image of the same
	 * release beside it, its meta and SHA-256 first, the image last */
	if (need_kernel && access(next_path, F_OK) == 0) {
		char sum_next[UP_PATH_BUF + 8], sum_final[UP_PATH_BUF + 8];

		snprintf(meta_path, sizeof meta_path, "%s/.dev/boot-update.meta", g_cfg.card);
		snprintf(sum_next, sizeof sum_next, "%s.sha256", next_path);
		snprintf(sum_final, sizeof sum_final, "%s.sha256", boot_path);
		if (rename(next_meta, meta_path) != 0 || rename(sum_next, sum_final) != 0 ||
		    rename(next_path, boot_path) != 0) {
			write_status("error", m.version, total_sz, 0, total_sz, 0, "cannot stage the boot image");
			return 1;
		}
	}

	/* A boot partition image (the manifest's p4_*) is written to p4 here,
	 * at once, so only once its release's system is staged: never before */
	if (need_p4) {
		static const unsigned char ext4_magic[2] = {0x53, 0xef};
		snprintf(final_path, sizeof final_path, "%s/.dev/p4-update.ext4", g_cfg.card);
		if (!fetch_and_stage_asset(m.p4_url, m.p4_size, m.p4_sha256, "p4-update.ext4",
		                           ext4_magic, 1080, 2, "p4", m.version,
		                           done_base, total_sz, final_path, NULL, err, sizeof err))
			return 1;
		if (!flash_verified_p4(final_path, p4_dev, &m, err, sizeof err)) {
			unlink(final_path);
			write_status("error", m.version, total_sz, 0, total_sz, 0, err);
			return 1;
		}
		unlink(final_path);
		done_base += m.p4_size;
	}

	sync();
	write_status("ready", m.version, total_sz, total_sz, total_sz, 0, "");
	return 0;
}

/* Every file a download, or a download staged, leaves in .dev */
static const char *const STAGED_FILES[] = {
	"root-update.squashfs", "root-update.squashfs.sha256", "boot-update.img.sha256",
	"root-update.meta", "root-update.squashfs.part",
	"root-update.squashfs.part.meta", "root-update.part.meta",
	"boot-update.img", "boot-update.meta", "boot-update.img.part",
	"boot-update.img.part.meta", "boot-update.img.next", "boot-update.img.next.sha256",
	"boot-update.next.meta", "p4-update.ext4", "p4-update.ext4.part",
	"p4-update.ext4.part.meta"
};

static void remove_staged(void)
{
	char p[UP_PATH_BUF];

	for (size_t i = 0; i < sizeof STAGED_FILES / sizeof STAGED_FILES[0]; i++) {
		snprintf(p, sizeof p, "%s/.dev/%s", g_cfg.card, STAGED_FILES[i]);
		unlink(p);
	}
	snprintf(p, sizeof p, "%s/pending_version", g_cfg.state_dir);
	unlink(p);
	sync();
}

/* MENU > System Update's Cancel: the download at work stopped (main does
 * that first) and everything a download left gone, the part files and a
 * boot image or system staged and not yet in; then the release as a look
 * found it, still offered, nothing of it on the card */
static int cmd_cancel(void)
{
	manifest_t m;
	bool need_rootfs, need_kernel;
	unsigned long long total_sz;

	remove_staged();
	if (!load_cached_manifest(&m)) {
		write_status("idle", "", 0, 0, 0, 0, "");
		return 0;
	}
	need_rootfs = su_version_cmp(m.version, g_cfg.installed) > 0;
	need_kernel = has_kernel(&m) && boot_differs(&m);
	if (!need_rootfs && !need_kernel) {
		write_status("uptodate", g_cfg.installed, 0, 0, 0, 0, "");
		return 0;
	}
	total_sz = calc_update_bytes(&m, need_rootfs, need_kernel, p4_needs_update(&m, NULL, 0));
	write_status("available", m.version, total_sz, 0, total_sz, 0, "");
	return 0;
}

static int cmd_rollback(void)
{
	remove_staged();
	write_status("idle", "", 0, 0, 0, 0, "");
	return 0;
}

/* The pid of the program holding the lock, in the update folder, for
 * Cancel (stop_running) */
static void pid_write(bool on)
{
	char p[UP_PATH_BUF];
	FILE *f;

	snprintf(p, sizeof p, "%s/pid", g_cfg.state_dir);
	if (!on) { unlink(p); return; }
	if ((f = fopen(p, "w"))) {
		fprintf(f, "%ld\n", (long)getpid());
		fclose(f);
	}
}

/* SIGTERM to the program at work: the pid its file names, if that process
 * is this program (a pid file a power cut left may name another) */
static bool stop_running(void)
{
	char p[UP_PATH_BUF], line[64], self[PATH_MAX], other[PATH_MAX];
	long pid;
	ssize_t n;

	snprintf(p, sizeof p, "%s/pid", g_cfg.state_dir);
	if (!read_first_line(p, line, sizeof line) || (pid = strtol(line, NULL, 10)) <= 1 || pid == getpid())
		return false;
	n = readlink("/proc/self/exe", self, sizeof self - 1);
	if (n <= 0) return false;
	self[n] = 0;
	snprintf(p, sizeof p, "/proc/%ld/exe", pid);
	n = readlink(p, other, sizeof other - 1);
	if (n <= 0) return false;
	other[n] = 0;
	if (strcmp(self, other) != 0) return false;
	return kill((pid_t)pid, SIGTERM) == 0;
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : NULL;
	char lock_path[UP_PATH_BUF], ver_path[UP_PATH_BUF];
	int lock_fd = -1, rc = 0;

	if (!cmd || cmd[0] == '-') {
		fprintf(stderr, "usage: zyperos-update check|download|cancel|rollback|confirm|status "
		                "[--card DIR] [--device NAME] [--channel stable|test] [--source URL]\n");
		return 2;
	}

	copy_trunc(g_cfg.card, sizeof g_cfg.card, "/mnt/SDCARD");
	copy_trunc(g_cfg.device, sizeof g_cfg.device, "rgsp");
	copy_trunc(g_cfg.channel, sizeof g_cfg.channel, "stable");

	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--card") && i + 1 < argc)
			copy_trunc(g_cfg.card, sizeof g_cfg.card, argv[++i]);
		else if (!strcmp(argv[i], "--device") && i + 1 < argc)
			copy_trunc(g_cfg.device, sizeof g_cfg.device, argv[++i]);
		else if (!strcmp(argv[i], "--channel") && i + 1 < argc)
			copy_trunc(g_cfg.channel, sizeof g_cfg.channel, argv[++i]);
		else if (!strcmp(argv[i], "--source") && i + 1 < argc)
			copy_trunc(g_cfg.source_override, sizeof g_cfg.source_override, argv[++i]);
	}

	snprintf(g_cfg.state_dir, sizeof g_cfg.state_dir,
	         "%s/.userdata/%s/update", g_cfg.card, g_cfg.device);
	snprintf(g_cfg.root_dir, sizeof g_cfg.root_dir, "%s/ZyperOS", g_cfg.card);
	snprintf(ver_path, sizeof ver_path, "%s/VERSION", g_cfg.root_dir);
	if (!read_first_line(ver_path, g_cfg.installed, sizeof g_cfg.installed))
		copy_trunc(g_cfg.installed, sizeof g_cfg.installed, "1.0.0");

	if (!strcmp(cmd, "status")) {
		char sp[UP_PATH_BUF], buf[1024];
		FILE *f;
		snprintf(sp, sizeof sp, "%s/status", g_cfg.state_dir);
		f = fopen(sp, "r");
		if (f) {
			size_t r = fread(buf, 1, sizeof buf - 1, f);
			buf[r] = '\0';
			fclose(f);
			fputs(buf, stdout);
		}
		return 0;
	}

	if (mkdir_p(g_cfg.state_dir, 0755) != 0) return 2;
	snprintf(lock_path, sizeof lock_path, "%s/lock", g_cfg.state_dir);
	lock_fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (lock_fd < 0) return 3;
	if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
		/* Cancel stops the program at work (its pid file, and only if that
		 * pid is this program) and takes the lock once it has gone: the
		 * kernel lets the lock go as the process ends. Anything else finds
		 * it busy. */
		if (strcmp(cmd, "cancel") != 0 || !stop_running() || flock(lock_fd, LOCK_EX) != 0) {
			close(lock_fd);
			return 3;
		}
	}
	pid_write(true);

	record_applied_result_if_done();

	if (!strcmp(cmd, "confirm")) {
		/* p4 /init verifies SquashFS before rebooting into p5; nothing extra to flip. */
		rc = 0;
	} else if (!strcmp(cmd, "rollback")) {
		rc = cmd_rollback();
	} else {
		curl_global_init(CURL_GLOBAL_DEFAULT);
		if (!strcmp(cmd, "check")) rc = cmd_check();
		else if (!strcmp(cmd, "download")) rc = cmd_download();
		else if (!strcmp(cmd, "cancel")) rc = cmd_cancel();
		else rc = 2;
		curl_global_cleanup();
	}

	pid_write(false);
	close(lock_fd);
	return rc;
}
