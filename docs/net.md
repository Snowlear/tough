# The network: sending to a server

A game can send a small piece of data to its own server: anonymous play counts in a JSON batch, a score,
a report. It is one HTTPS POST, done in the background; the game asks now and then how it ended. The calls are
`net_*` in [engine/tough.h](../engine/tough.h); [examples/send.c](../examples/send.c) is a whole program.

- [A game that sends nothing has none of it](#a-game-that-sends-nothing-has-none-of-it)
- [A first send](#a-first-send)
- [The calls](#the-calls)
- [What a send is](#what-a-send-is)
- [On each system](#on-each-system)
- [Trying it](#trying-it)

## A game that sends nothing has none of it

The network's code is an archive the linker takes only when the game calls `net_post`. Only then does the
Android build ask for the `INTERNET` permission. Nothing else is added: no library, no Java class. The send is
made by the system's own HTTPS, the one its apps use.

## A first send

```c
#include "tough.h"

static int sending;                          /* the id of the batch going out, or 0 */

static void update(void) {
    if (!sending && stats_waiting() && tough_ticks % 600 == 0) {        /* now and then, not each frame */
        const char *json = stats_json();
        sending = net_post("https://stats.example.com/v1/batch", "application/json", json, (int)str_len(json));
    }
    if (sending) {
        int r = net_result(sending);
        if (r >= 200 && r < 300) { stats_clear(); sending = 0; }          /* the server has it */
        else if (r != 0) sending = 0;                                     /* kept: tried again later */
    }
}
```

`net_post` copies the body, so the game may change or free its own at once.

## The calls

| Call | |
|---|---|
| `int net_post(url, content_type, body, len)` | Starts a POST. Its id, above 0; 0 when it cannot: no network here (Linux), not an `https://` address, 8 sends already under way, a body over 1 MB. `content_type` 0 is `application/octet-stream` |
| `int net_result(id)` | 0 still going. The HTTP status when done (200 to 599). -1 it failed: no network, the server's name not found, TLS (a certificate the system does not trust), no answer in time; also for an id not known |

The answer is said once: after `net_result` has said something other than 0, the id is forgotten and asking
again gives -1. Call them from the game's own thread (init, update, draw).

## What a send is

- HTTPS only, through the system's certificates and the machine's proxy.
- A POST with the body and its `Content-Type`. No cookies are sent or kept.
- A redirect is not followed: the 3xx is the answer.
- About 15 seconds without a word from the server and the system gives up. 30 seconds after `net_post` it
  counts as failed (-1) whatever the system is still doing.
- The answer's body is not kept: only its status.
- Sends go out one after another, oldest first, from a thread of the engine's own. A send under way goes on
  while the game is put aside (the home button on a phone).

## On each system

| System | What sends |
|---|---|
| Android | `java.net.HttpURLConnection`, the system's, called from C; the manifest asks for `INTERNET` |
| Windows | WinHTTP (`winhttp.dll`, loaded at the first send) |
| macOS | `NSURLSession`, an ephemeral session (no cookies, no cache) |
| Linux | None: `net_post` is 0 |

## Trying it

```powershell
.\build.ps1 examples\send.c -Run
.\build.ps1 examples\send.c -Run -RunArgs "--url=https://your.server/path"
```

```bash
./build.sh examples/send.c --run -- --url=https://your.server/path
./build.sh examples/send.c --target android --install
```

Each click sends `{"game":"tough","n":N}` and lists the answer as it comes. Without `--url=` it sends to
`https://httpbin.org/post`, a public service that answers 200.
