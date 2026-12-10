#!/bin/sh
# USB File Transfer on the TrimUI Brick and the Smart Pro (which runs the
# Brick's system). A tester's logs (1.1.1-rc.9 on a Brick, a computer on the
# cable) had File Transfer opened 3 s after "a computer is on the cable", as
# Wi-Fi File Transfer: its page named Wi-Fi's, no box art (the cable's
# alone), retronosflip.local on Wi-Fi, and no word about the cable. Two causes,
# each checked here:
#  1. the way was the link: xs_open, MENU's row (xfer_link_up) and the empty
#     home's USB tile asked plat_cable_link, which on the Brick is usb0's
#     carrier. NCM's carrier comes on only when the computer's driver
#     selects its data interface (f_ncm.c's ncm_set_alt), a while after the
#     computer took the Brick, and never while usb0 is down. The way is
#     plat_cable_way, a computer on the cable on the Brick (plat_usb_peer);
#     the screen's link steps still follow the link, and so does its
#     address, the cable's shown (not "Cable unplugged") while the link comes;
#  2. usb0 was never up on a release image: usbgadget sets it up and starts
#     udhcpd at boot, before the gadget's first bind registers usb0 (a
#     release binds nothing at boot), and nothing did after the launcher's
#     bind. So the carrier could not be read (EINVAL on a netdev that is
#     down), and the computer had no address and was told the network was
#     disconnected. brick.c brings usb0 up when the launcher asks for the
#     link (after_bind, plat_usb_link(1)), never for the probe's bind, and
#     takes it down when it lets the link go; brick_cablenet.c's bring-up is
#     run here on fake files and programs.
# The address, the computer's, the MACs and udhcpd's file are the unit's own
# (src/cableid.h): usbgadget takes them from the boot helper
# (tools/cableid.c, built and run here on a test serial) before anything can
# bind the gadget, and the launcher from plat_cable_id, the same code.
# No Docker, no kernel, no device.
set -u
cd "$(dirname "$0")/.."
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails + 1)); }
sh_code() { sed -e 's/^[[:space:]]*#.*//' "$1"; }
# A C function's lines, from the line that starts with its head to its end
cfn() { awk -v f="$2" 'index($0, f) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$1"; }

X=src/xfer_screen.c
B=src/device/brick.c
N=src/device/brick_cablenet.c
G=plastron/buildroot/board/brick/rootfs-overlay/etc/init.d/usbgadget
I=src/cableid.h
T=build-native/cableway-check
rm -rf $T && mkdir -p $T
# A C header's string #define
hdef() { sed -n "s/^#define $2 *\"\(.*\)\"\$/\1/p" "$1"; }
# brick.c's Linux half, the device's (the rest is the host build's)
sed '/^#else   \/\* not __linux__ \*\//,$d' $B > $T/brick-linux.c
L=$T/brick-linux.c

# 1. The way: a computer on the cable, its link up or not yet
grep -q '^bool plat_cable_way(char \*addr, size_t n);   /\* optional: plat_cable_link(addr, n) \*/$' src/platform.h &&
	grep -q '^PLAT_DEFAULT bool plat_cable_way(char \*addr, size_t n) { return plat_cable_link(addr, n); }$' src/platform_default.c &&
	ok "plat_cable_way, File Transfer's way, is a hook of its own, and its default is the link (no cable network: Wi-Fi)" ||
	bad "src/platform.h and src/platform_default.c have no plat_cable_way whose default is plat_cable_link"
OPEN=$(cfn $X 'static bool xs_open(app *a, int way)')
echo "$OPEN" | grep -q 'const bool  phone = way == 2 || (way < 0 && !plat_cable_way(NULL, 0) &&' &&
	echo "$OPEN" | grep -q 'const bool  cable = !phone && (way < 0 ? plat_cable_way(NULL, 0) : way == 1);' &&
	! echo "$OPEN" | grep -q 'plat_cable_link(' &&
	ok "File Transfer from MENU and from Computer Connected (xfer_screen, way -1) is USB File Transfer while the cable is the way, its link up or not yet" ||
	bad "xs_open picks the cable by its link (plat_cable_link): with a computer on a Brick's cable and usb0's carrier not up, File Transfer opens as Wi-Fi File Transfer, its page Wi-Fi's, with no box art"
cfn src/main.c 'bool xfer_link_up(void)' | grep -q 'return plat_cable_way(NULL, 0) || (plat_phone_link(' &&
	ok "MENU's row says USB File Transfer by the same way (xfer_link_up)" ||
	bad "MENU's row (xfer_link_up) names File Transfer by the cable's link, not its way"
grep -q '^		s.ok\[EH_USB\] = plat_cable_way(addr, sizeof addr);$' src/shelf_draw.c &&
	ok "the empty home's USB tile opens by the same way" ||
	bad "the empty home's USB tile (eh_poll) is offered by the cable's link, not its way"
TICK=$(cfn $X 'void xs_tick(app *a)')
echo "$TICK" | grep -q 'bool up = g_xs.cable ? plat_cable_link(ip, sizeof ip)' &&
	ok "the screen's address and its link lost still follow the link itself (plat_cable_link)" ||
	bad "xs_tick no longer takes the cable's address from plat_cable_link"
echo "$TICK" | grep -q 'bool coming = g_xs.cable && !up && plat_cable_way(ip, sizeof ip) && ip\[0\];' &&
	echo "$TICK" | grep -q 'if (up || coming) {' &&
	ok "while the link comes, a computer on the cable, the screen shows the cable's address, not \"Cable unplugged\"" ||
	bad "xs_tick says \"Cable unplugged\" over the steps while a computer is on the cable and its link is on its way"
! grep -q 'plat_cable_way' src/device/pixel2.c src/device/r36s.c &&
	ok "the Pixel 2 and the R36S keep their way as it was: their link (the port's role), the default" ||
	bad "pixel2.c or r36s.c defines plat_cable_way: their way changed"
WAY=$(cfn $L 'bool plat_cable_way(char *addr, size_t n)')
echo "$WAY" | grep -q 'if (plat_usb_peer() != USB_PEER_COMPUTER) return false;' &&
	! echo "$WAY" | grep -q 'carrier' &&
	ok "the Brick's way is the computer its probe found on the cable (plat_usb_peer), not usb0's carrier" ||
	bad "brick.c's plat_cable_way is not a computer on the cable (plat_usb_peer)"
SENSE=$(cfn $L 'bool plat_cable_sense(link_sense *o)')
echo "$SENSE" | grep -q 'o->computer = plat_usb_peer() == USB_PEER_COMPUTER;' &&
	echo "$SENSE" | grep -q 'o->carrier = o->configured && file_starts("/sys/class/net/usb0/carrier", "1");' &&
	echo "$SENSE" | grep -q 'o->address = cablenet_peer_known();' &&
	! echo "$SENSE" | grep -q 'return false;' &&
	ok "the Brick says its link's steps (plat_cable_sense): the loading bar while the link comes, a hint where it stalls" ||
	bad "brick.c's plat_cable_sense says nothing (false): its cable shows no loading bar and no steps while the link comes"

# 2. usb0 up on the launcher's link, down when it is let go
grep -q '^#include "brick_cablenet.c"$' $L &&
	cfn $L 'static void link_setup(void)' | grep -q 'after_bind, plat_now_ms });' &&
	cfn $L 'static void after_bind(void)' | grep -q 'if (link_on) cablenet_ask(CN_UP);' &&
	ok "a bind the launcher asked for brings usb0 up (after_bind), and the probe's does not (link_on is usblink's answer)" ||
	bad "brick.c gives the gadget no after_bind that brings usb0 up for the launcher's link: usb0 stays down, with no address and no DHCP, after File Transfer binds it"
[ "$(grep -c 'link_on = ' $L)" = 1 ] && grep -q '	link_on = gadget_link(op);' $L &&
	! cfn $L 'static bool gadget_bind(bool on)' | grep -q 'link_on' &&
	ok "link_on is set by plat_usb_link alone (usblink's answers), never by the probe's binds" ||
	bad "link_on is set outside plat_usb_link: the probe's bind could bring usb0 up before the player answered"
LINK=$(cfn $L 'bool plat_usb_link(int op)')
echo "$LINK" | grep -q 'if (op == 1 && link_on && cablenet_missing()) cablenet_ask(CN_UP);' &&
	ok "File Transfer over a gadget the probe left bound brings usb0 up (plat_usb_link(1), no bind of its own)" ||
	bad "brick.c's plat_usb_link(1) over a bound gadget leaves usb0 down: the tester's case, the probe's bind kept for the question"
echo "$LINK" | grep -q 'if (op == 0) cablenet_ask(CN_DOWN);' &&
	cfn $N 'static void cn_net_down(void)' | grep -q '{ CABLENET_IFCONFIG, "usb0", "down", NULL }' &&
	cfn $N 'static void cn_net_down(void)' | grep -q 'if ((pid = cn_dhcpd_pid()) > 0 && kill(pid, SIGTERM) == 0)' &&
	ok "the link let go takes usb0 down and stops the cable's udhcpd, so the next plug's probe finds no network of a past answer" ||
	bad "brick.c's plat_usb_link(0) leaves usb0 up and udhcpd answering"
# brick_cablenet.c's address, netmask and udhcpd are usbgadget's: both the
# unit's own (cableid.h), the launcher's from plat_cable_id and usbgadget's
# from the boot helper, here run on the test serial as usbgadget runs it
grep -q '^#define CABLE_ADDR (plat_cable_id()->addr)$' $B &&
	grep -q '^#define CABLE_PEER (plat_cable_id()->peer)' $B &&
	ok "brick.c's CABLE_ADDR and CABLE_PEER are the unit's own (plat_cable_id)" ||
	bad "brick.c's CABLE_ADDR or CABLE_PEER is not plat_cable_id's: a fixed address, the same on every Brick"
MASK=$(hdef $I CABLEID_MASK)
CONF=$(hdef $I CABLEID_UDHCPD_CONF)
grep -q '^#define CABLENET_MASK *CABLEID_MASK$' $N && grep -q '^#define CABLENET_CONF *CABLEID_UDHCPD_CONF$' $N &&
	ok "brick_cablenet.c's netmask and udhcpd file are cableid.h's ($MASK, $CONF)" ||
	bad "brick_cablenet.c's CABLENET_MASK or CABLENET_CONF is not cableid.h's"
ADDR= PEER=
if ${CC:-cc} -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Werror -o $T/cableid tools/cableid.c src/cableid.c 2> $T/cableid.log; then
	SERIAL=$(sed -n 's/^#define CABLEID_TEST_SERIAL "\(.*\)"$/\1/p' $I)
	echo "$SERIAL" > $T/serial-number
	eval "$(CABLEID_DT=$T/serial-number $T/cableid brick $T/card/.userdata/brick $T/udhcpd-cable.conf)"
	ADDR=${CABLE_ADDR:-} PEER=${CABLE_PEER:-}
fi
H=$(sh_code $G | grep -n 'eval "$(/usr/lib/zyperos/cableid "$id" "/mnt/SDCARD/.userdata/$id" "$conf")"' | cut -d: -f1)
M=$(sh_code $G | grep -n 'echo "$CABLE_DEV_MAC" > $g/functions/ncm.usb0/dev_addr' | cut -d: -f1)
W=$(sh_code $G | grep -n 'echo "$CABLE_HOST_MAC" > $g/functions/ncm.usb0/host_addr' | cut -d: -f1)
UB=$(sh_code $G | grep -n '> $g/UDC' | head -n 1 | cut -d: -f1)
[ -n "$H" ] && [ -n "$M" ] && [ -n "$W" ] && [ -n "$UB" ] && [ "$H" -lt "$M" ] && [ "$M" -lt "$UB" ] &&
	[ "$W" -lt "$UB" ] && [ -n "$ADDR" ] &&
	grep -q '^usr/lib/zyperos/cableid[[:space:]]' plastron/buildroot/board/brick/squashfs-sort.txt &&
	grep -q '$(TARGET_DIR)/usr/lib/zyperos/cableid' plastron/buildroot/package/zyperos/zyperos.mk &&
	ok "usbgadget gives usb0 the unit's own MACs from the boot helper the image carries, before its bind ($CABLE_DEV_MAC, $CABLE_HOST_MAC on the test serial)" ||
	bad "usbgadget does not set dev_addr and host_addr from /usr/lib/zyperos/cableid before the gadget can bind, or the image does not carry it: $(cat $T/cableid.log 2>/dev/null)"
[ -n "$ADDR" ] && [ -n "$MASK" ] && sh_code $G | grep -q "ifconfig usb0 \"\$CABLE_ADDR\" netmask $MASK up" &&
	ok "usb0's address as the launcher sets it (the unit's own, $ADDR on the test serial, $MASK) is usbgadget's" ||
	bad "usbgadget's ifconfig of usb0 is not the boot helper's CABLE_ADDR with cableid.h's netmask '$MASK'"
[ -n "$CONF" ] && sh_code $G | grep -q "^	conf=$CONF\$" && sh_code $G | grep -q '^	udhcpd "$conf"$' &&
	[ -r $T/udhcpd-cable.conf ] && grep -q '^interface usb0$' $T/udhcpd-cable.conf &&
	grep -q "^start $PEER\$" $T/udhcpd-cable.conf && grep -q "^end $PEER\$" $T/udhcpd-cable.conf &&
	! [ -e plastron/buildroot/board/brick/rootfs-overlay/etc/udhcpd.conf ] &&
	ok "the cable's udhcpd, as the launcher starts and stops it, is usbgadget's ($CONF, which the boot helper writes: usb0, the computer at $PEER)" ||
	bad "usbgadget's udhcpd file is not cableid.h's '$CONF' written by the boot helper, or it does not give the computer CABLE_PEER '$PEER' on usb0"

# 3. brick_cablenet.c run: fake usb0 files, a fake ifconfig and udhcpd
if [ ! -r $N ]; then
	bad "no $N: nothing brings usb0 up after the launcher binds the gadget"
else
	R=$(pwd)/$T
	mkdir -p $R/net $R/proc
	: > $R/udhcpd.conf
	cat > $R/ifconfig <<EOF
#!/bin/sh
echo "\$*" >> "$R/ifconfig.log"
case "\$2" in
up) echo 0x1003 > "$R/net/usb0/flags" ;;
down) echo 0x1002 > "$R/net/usb0/flags" ;;
*) echo "\$2" > "$R/addr" ;;
esac
EOF
	cat > $R/udhcpd <<EOF
#!/bin/sh
echo "\$*" >> "$R/udhcpd.log"
sleep 60 < /dev/null > /dev/null 2>&1 &
p=\$!
mkdir -p "$R/proc/\$p"
printf 'udhcpd\n' > "$R/proc/\$p/comm"
printf 'udhcpd\000%s\000' "\$1" > "$R/proc/\$p/cmdline"
echo \$p > "$R/pid-\$(basename "\$1")"
EOF
	chmod +x $R/ifconfig $R/udhcpd
	cat > $T/run.c <<'EOF'
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "device/brick_cablenet.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void put(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");

	if (f) { fputs(text, f); fclose(f); }
}
static void slurp(const char *path, char *buf, size_t n)
{
	FILE *f = fopen(path, "r");
	size_t got = 0;

	buf[0] = '\0';
	if (f) { got = fread(buf, 1, n - 1, f); fclose(f); }
	buf[got] = '\0';
}
static bool has_addr(void)
{
	char buf[64];

	slurp(CHECK_DIR "/addr", buf, sizeof buf);
	return buf[0] != '\0';
}
static void settle(void)
{
	for (int i = 0; i < 400 && !cablenet_idle(); i++) usleep(5000);
}
static void logs(char *ifc, size_t in, char *dh, size_t dn)
{
	slurp(CHECK_DIR "/ifconfig.log", ifc, in);
	slurp(CHECK_DIR "/udhcpd.log", dh, dn);
}
static void reset_logs(void)
{
	unlink(CHECK_DIR "/ifconfig.log");
	unlink(CHECK_DIR "/udhcpd.log");
}
static long pid_of(const char *conf_name)
{
	char path[600], buf[32];

	snprintf(path, sizeof path, "%s/pid-%s", CHECK_DIR, conf_name);
	slurp(path, buf, sizeof buf);
	return atol(buf);
}
static bool gone(long pid)
{
	for (int i = 0; i < 200; i++) {
		if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) return true;
		usleep(10000);
	}
	return false;
}

int main(void)
{
	char ifc[1024], dh[1024], line[256];
	long cable, other;

	cablenet_test_addr(has_addr);

	/* the gadget never bound since the start: no usb0, nothing to do (its
	 * first bind's end, after_bind, brings it up) */
	CHECK(!cablenet_missing(), "no usb0 yet, and the network reads as missing");
	cablenet_ask(CN_UP);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	CHECK(!ifc[0] && !dh[0], "with no usb0, ifconfig or udhcpd ran: '%s' '%s'", ifc, dh);

	/* bound (by the probe, then File Transfer's link): usb0 down, no
	 * address, no udhcpd of the cable's, as on a release image; the
	 * hotspot's udhcpd, on its own file, is not the cable's */
	{
		char *argv[] = { CABLENET_UDHCPD, CHECK_DIR "/hotspot.conf", NULL };

		spawn_capture(argv, NULL, 0, 3);
		unlink(CHECK_DIR "/udhcpd.log");
	}
	other = pid_of("hotspot.conf");
	mkdir(CHECK_DIR "/net/usb0", 0755);
	put(CHECK_DIR "/net/usb0/flags", "0x1002\n");
	CHECK(cablenet_missing(), "usb0 down with no address reads as there");
	cablenet_ask(CN_UP);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	snprintf(line, sizeof line, "usb0 up\nusb0 %s netmask %s\n", CABLE_ADDR, CABLENET_MASK);
	CHECK(!strcmp(ifc, line), "usb0 was not brought up and given %s: ifconfig ran '%s'", CABLE_ADDR, ifc);
	snprintf(line, sizeof line, "%s\n", CABLENET_CONF);
	CHECK(!strcmp(dh, line), "the computer's udhcpd was not started on %s: '%s'", CABLENET_CONF, dh);
	CHECK(!cablenet_missing(), "usb0 up with its address still reads as missing");
	cable = pid_of("udhcpd.conf");
	CHECK(cable > 0 && kill((pid_t)cable, 0) == 0, "the cable's udhcpd is not running");

	/* all there: nothing done again */
	reset_logs();
	cablenet_ask(CN_UP);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	CHECK(!ifc[0] && !dh[0], "a network already up was done again: '%s' '%s'", ifc, dh);

	/* up with its address gone: only the address */
	unlink(CHECK_DIR "/addr");
	CHECK(cablenet_missing(), "usb0 up with no address reads as whole");
	cablenet_ask(CN_UP);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	snprintf(line, sizeof line, "usb0 %s netmask %s\n", CABLE_ADDR, CABLENET_MASK);
	CHECK(!strcmp(ifc, line) && !dh[0], "an address alone missing: ifconfig '%s', udhcpd '%s'", ifc, dh);

	/* let go: usb0 down, the cable's udhcpd stopped, the hotspot's left
	 * alone */
	reset_logs();
	cablenet_ask(CN_DOWN);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	CHECK(!strcmp(ifc, "usb0 down\n"), "the link let go: ifconfig ran '%s', not usb0 down", ifc);
	CHECK(gone(cable), "the link let go left the cable's udhcpd (%ld) running", cable);
	CHECK(other > 0 && kill((pid_t)other, 0) == 0, "the link let go stopped the hotspot's udhcpd");
	if (other > 0) kill((pid_t)other, SIGTERM);

	/* let go again, nothing up: nothing run */
	snprintf(line, sizeof line, "%s/proc/%ld", CHECK_DIR, cable);
	{
		char comm[600];

		snprintf(comm, sizeof comm, "%s/comm", line);
		unlink(comm);
	}
	reset_logs();
	cablenet_ask(CN_DOWN);
	settle();
	logs(ifc, sizeof ifc, dh, sizeof dh);
	CHECK(!ifc[0], "a network already down was taken down again: '%s'", ifc);

	/* the computer's address: a complete entry on usb0 only */
	put(CHECK_DIR "/proc/net/arp",
	    "IP address       HW type     Flags       HW address            Mask     Device\n"
	    "10.42.99.46    0x1         0x0         00:00:00:00:00:00     *        usb0\n");
	CHECK(!cablenet_peer_known(), "an incomplete entry reads as the computer's address");
	put(CHECK_DIR "/proc/net/arp",
	    "IP address       HW type     Flags       HW address            Mask     Device\n"
	    "10.0.0.1         0x1         0x2         02:62:72:69:63:09     *        wlan0\n");
	CHECK(!cablenet_peer_known(), "an entry on wlan0 reads as the computer's on the cable");
	put(CHECK_DIR "/proc/net/arp",
	    "IP address       HW type     Flags       HW address            Mask     Device\n"
	    "10.42.99.46    0x1         0x2         02:e5:65:03:35:02     *        usb0\n");
	CHECK(cablenet_peer_known(), "a complete entry on usb0 does not read as the computer's address");
	cablenet_nudge();                    /* the ARP request's datagram: Linux's alone */

	if (!fails)
		printf("  ok   brick_cablenet.c: no usb0, nothing; usb0 down with no address: up, %s/%s and the computer's udhcpd; "
		       "only what is missing after; let go: usb0 down and the cable's udhcpd stopped, the hotspot's kept; "
		       "the computer's address from a complete entry on usb0\n", CABLE_ADDR, CABLENET_MASK);
	return fails != 0;
}
EOF
	mkdir -p $R/proc/net
	if ${CC:-cc} -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Werror -Isrc -DCABLENET_CHECK \
		-DCHECK_DIR="\"$R\"" -DCABLENET_NET="\"$R/net\"" -DCABLENET_PROC="\"$R/proc\"" \
		-DCABLENET_IFCONFIG="\"$R/ifconfig\"" -DCABLENET_UDHCPD="\"$R/udhcpd\"" -DCABLENET_CONF="\"$R/udhcpd.conf\"" \
		-DCABLE_ADDR="\"$ADDR\"" -DCABLE_PEER="\"$PEER\"" \
		-o $T/run $T/run.c src/spawn.c src/linksteps.c -lpthread 2> $T/cc.log; then
		$T/run 2> $T/run.log || fails=$((fails + 1))
	else
		cat $T/cc.log
		bad "brick_cablenet.c and its run did not build"
	fi
fi

if [ "$fails" -gt 0 ]; then
	echo "cableway-check: $fails failed"
	exit 1
fi
echo "cableway-check: all passed"
