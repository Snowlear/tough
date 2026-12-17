/*
 * Tough local network, the part every lan_*.c shares (included by each, after its own send_one and find_addresses).
 *
 * A datagram to 255.255.255.255 leaves by one way only: the one the system's routes pick. That is not always the
 * Wi-Fi: a phone that is a hotspot sends it to the mobile network, a phone whose Wi-Fi has no internet may too, a
 * computer with a VPN to the VPN. So LAN_BROADCAST also goes to the broadcast address of every network this device
 * is on (192.168.1.255 for 192.168.1.20/24), which the system sends out of that network's own interface.
 * The list of networks is read again every 32 broadcasts: a phone that joins a Wi-Fi while the game runs is heard.
 */

static u32 wide_addr[LAN_NETWORKS], wide_mask[LAN_NETWORKS];
static int wide_n, wide_age;

int lan_addresses(u32 *addr, u32 *mask, int max) {
    u32 a[LAN_NETWORKS], m[LAN_NETWORKS];
    int n = find_addresses(a, m, LAN_NETWORKS), k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if ((a[i] >> 24) == 127 || a[i] == 0) continue;                 /* loopback, or not yet given one */
        if (addr) addr[k] = a[i];
        if (mask) mask[k] = m[i];
        k++;
    }
    return k;
}

int lan_send(u32 addr, int port, const void *data, int len) {
    if (len <= 0 || len > LAN_MAX || port <= 0 || port > 65535) return 0;
    if (addr != LAN_BROADCAST) return send_one(addr, port, data, len);
    if (wide_age-- <= 0) {
        wide_n = lan_addresses(wide_addr, wide_mask, LAN_NETWORKS);
        wide_age = 32;
    }
    int sent = send_one(LAN_BROADCAST, port, data, len);
    for (int i = 0; i < wide_n; i++) {
        u32 m = wide_mask[i];
        if (m == 0xFFFFFFFFu || m == 0) continue;                       /* a VPN's point to point: no one else there */
        u32 b = wide_addr[i] | ~m;
        int seen = 0;
        for (int j = 0; j < i; j++) seen |= (wide_addr[j] | ~wide_mask[j]) == b;
        if (!seen) sent |= send_one(b, port, data, len);
    }
    return sent;
}
