# The local network: UDP between devices

Phones on the same Wi-Fi, computers on the same network, or several copies of a game on one computer can talk
to each other without a server: one UDP socket, small datagrams, sent to one device or to the whole network at
once. The calls are `lan_*` in [engine/tough.h](../engine/tough.h); [examples/lan.c](../examples/lan.c) is a whole
program.

- [A game that does not use it has none of it](#a-game-that-does-not-use-it-has-none-of-it)
- [The calls](#the-calls)
- [Finding each other](#finding-each-other)
- [What a datagram is](#what-a-datagram-is)
- [On each system](#on-each-system)
- [Trying it](#trying-it)

## A game that does not use it has none of it

The code is in the same archive as the store, the ads and the network: the linker takes it only into a game that
calls `lan_open`. Only then does the Android build ask for `INTERNET`, `ACCESS_WIFI_STATE` and
`CHANGE_WIFI_MULTICAST_STATE`.

## The calls

| Call | |
|---|---|
| `int lan_open(port)` | A socket on every address of this device, at `port` or the next free one of `LAN_PORTS` (12) from it, so several copies can run on one computer. Broadcasts allowed, nothing ever waits. The port it got; 0 when none. Called again while open: the same port |
| `int lan_send(addr, port, data, len)` | One datagram of 1..`LAN_MAX` (1472) bytes. `addr` is IPv4 in host order (192.168.1.20 is `0xC0A80114`); `LAN_BROADCAST` is every device on the network: it goes to 255.255.255.255 and to the broadcast address of each of the device's networks (a phone that is a hotspot, or a computer with a VPN, would send 255.255.255.255 the wrong way), `LAN_LOOPBACK` this computer. 1 sent, 0 not |
| `int lan_addresses(addr, mask, max)` | This device's IPv4 addresses and netmasks (not loopback), at most `max` (`LAN_NETWORKS`, 8, is plenty): how many. Show one so a player can type it on another device when a network lets no broadcast through, and send to it directly |
| `int lan_recv(buf, cap, &addr, &port)` | The next datagram waiting: its size (cut to `cap`), and who sent it. 0 nothing waiting, -1 no socket. Ask from `update()` until it says 0 |
| `void lan_close()` | The socket closed (and on Android the Wi-Fi lock given back) |

Call them from the game's own thread (init, update, draw).

## Finding each other

There is no server to ask, so a device that has something to offer (a room, a match) says so to the whole
network now and then, and the others listen:

```c
for (int p = PORT; p < PORT + LAN_PORTS; p++) {        /* every port a copy may have taken */
    lan_send(LAN_BROADCAST, p, beacon, len);
    lan_send(LAN_LOOPBACK, p, beacon, len);            /* copies on this computer, whatever its networks */
}
```

The answer goes back to the address and port `lan_recv` gave, and from then on the two talk directly.

## What a datagram is

- It may be lost, come twice, or come out of order. Send the state again and again (a few times a second)
  rather than counting on any one packet; a snapshot of the whole state is simplest.
- Up to 1472 bytes it travels in one piece on any ordinary network; `lan_send` refuses more.
- A broadcast reaches only the local network (the same router), never the internet.
- No `SO_REUSEADDR`: with it, a second copy on the same port would take some of the first one's datagrams.

## On each system

| System | What sends |
|---|---|
| Windows | Winsock (`ws2_32.dll`, loaded at `lan_open`); the firewall may ask the first time the program listens |
| Android | bionic's sockets; while open, a `WifiManager.MulticastLock` is held (many phones drop broadcasts without one) |
| macOS | libSystem's sockets |
| Linux, Raspberry Pi | the kernel's own system calls |

## Trying it

```powershell
.\build.ps1 examples\lan.c -Run
```

Start it two or three times: each lists the others; a click pings them all and counts the answers. On phones:

```bash
./build.sh examples/lan.c --target android --install
```
