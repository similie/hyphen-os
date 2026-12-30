# Bluetooth link

Lets a phone next to the device read its data, follow its log and change settings,
with or without network. This is the reference for the mobile app and Command Center.

Status: pairing, reading values and following the data work between one board (0.1.4 and
0.1.5) and an iPhone. **Remembering a phone is not yet tried on a board, and no Android
phone was.**

## Using it

1. Hold the button on GPIO 34 (`B_SW`) for 3 seconds. Bluetooth is off until then. The console
   says when the button is pressed and when it was let go too early. Before a new press, let go
   for a second.
2. The device advertises as `Hyphen xxxxxx` (last six characters of its device ID).
3. Connect and enter the six-digit code. The app works it out (below); on the bench it
   is printed on the USB console. A phone that did this once needs no code the next time.
4. Hold the button again, send `bye`, or wait: it switches itself off.

| Limit | Value |
|---|---|
| No phone paired | off 5 minutes after the button press |
| Connected but no code entered | Bluetooth itself gives up after 30 seconds |
| Wrong codes | off after 3 |
| Paired but silent | off after 10 minutes; send `ping` to stay connected |

The device remembers up to 10 phones, also after a restart or an update; one more takes the
place of another. They still need the button. The function `forgetPhones` makes every phone
need the code again, for example after one was lost. A phone keeps its own half: when the
device forgot it, remove `Hyphen xxxxxx` in the Bluetooth settings of the phone first.

For a phone that isn't known, every connection has a new code, also within one window: the
app must scan again before it reconnects. A firmware update closes the link, because it
needs the memory, and so does the device when memory runs low.

Restarting a device right after a firmware update, before it has been online, returns it
to the previous firmware.

## Radio

| | UUID | Access |
|---|---|---|
| Service (advertised) | `0b66ce74-8b25-4738-bd70-74ba043a632b` | |
| Phone to device | `0b66ce75-8b25-4738-bd70-74ba043a632b` | write with response |
| Device to phone | `0b66ce76-8b25-4738-bd70-74ba043a632b` | notify |

Both characteristics need an encrypted link paired with the code (LE Secure Connections,
passkey entry). The phone's own pairing dialog appears after connecting. Subscribe to the
notifications before sending the first request.

The scan response has manufacturer data: company `0xFFFF`, then an 8-byte nonce that is
new for each connection.

## Pairing code

Command Center already stores each device's private key, so both sides can compute it:

```
secret = base64 body of the private key PEM, without header lines and white space
bleKey = HMAC-SHA256(key = secret, message = "hyphen-ble-v1:" + deviceId)
digest = HMAC-SHA256(key = bleKey, message = the 8 nonce bytes)
code   = first 8 bytes of digest as a big-endian number, modulo 1000000, six digits
```

Command Center should give a signed-in user the `bleKey` of their own devices, never the
private key. An app that saved the `bleKey` can also pair where there is no signal.
`tools/ble/pairing.py code` is a working reference.

## Frames

Messages are UTF-8 JSON, cut into frames of at most MTU - 3 bytes (244 at most). One
frame is one write or one notification. Long writes are ignored. Byte 0 is a header:

| Bit | Meaning |
|---|---|
| 7 | first frame of a message |
| 6 | last frame of a message |
| 5-0 | frame counter, from 0 for each message, wrapping at 64 |

So a short message is `0xC0` followed by the JSON. Requests can be 2048 bytes long. After
a missing frame, drop the message and wait for the next first frame. To try it with a
generic app such as nRF Connect, `tools/ble/pairing.py frame '<json>'` prints the bytes.

## Requests

Every request has an `id` chosen by the app and an `op`. Replies repeat the `id`:

```
-> {"id":1,"op":"status"}
<- {"id":1,"ok":true,"data":{...}}
<- {"id":2,"ok":false,"error":"not_found"}
```

Answered at once, even while the device is searching for a network:

| `op` | Result |
|---|---|
| `ping` | nothing |
| `info` | device ID, firmware version, protocol version, last reset reason, boot count, `phones` it remembers |
| `status` | network, signal, battery, solar, stored readings, SD card, free memory |
| `last` | the latest payload and whether it was sent |
| `watch` | `"on":true` streams payloads, plus `"logs":true` for the log |
| `bye` | closes the link |

In `status`, `loop_age_ms` is how long the main loop has been busy and `status_age_ms`
how old the network and battery values are.

Run by the main loop. The device answers `{"id":3,"pending":true}` first, and the result
can take minutes when the signal is bad:

| `op` | Fields | Result |
|---|---|---|
| `catalog` | | all variables and functions the device offers |
| `devices` | | the configured sensors |
| `get` | `name` | one variable |
| `call` | `name`, `arg` | calls a function, the same ones the cloud can call |

Configuration therefore needs no commands of its own. Adding a sensor is
`{"id":4,"op":"call","name":"addDevice","arg":"..."}`.

Errors: `bad_json`, `unknown_op`, `bad_name`, `bad_frame`, `busy` (4 requests are already
waiting), `not_found`.

## Events

```
{"ev":"payload","topic":"...","sent":true,"data":{...}}
{"ev":"log","line":"..."}
```

`sent` is false when the payload was not delivered. Events are skipped when the phone
can't keep up; replies are not.

## Build flags

| Flag | Default | |
|---|---|---|
| `HYPHEN_BLE_BUTTON_PIN` | 34 | |
| `HYPHEN_BLE_HOLD_MS` | 3000 | |
| `HYPHEN_BLE_MIN_FREE_HEAP` | 100000 | won't start with less free internal memory |
| `HYPHEN_BLE_MIN_FREE_BLOCK` | 24576 | closes when no piece this large is free after starting, or half of it later |
| `HYPHEN_BLE_PRINT_CODE` | same as `HYPHEN_DEBUG` | prints the code on the console |
| `HYPHEN_BLE_FIXED_CODE` | not set | same code every time, bench only |

## Check it from a Mac

`tools/ble/mac/check.sh` finds the device, pairs, asks everything that only reads, and follows a few
payloads. Hold the button when it says so, and type the code from the USB console into the window
of macOS. It changes no settings and calls no functions.

## First test on a board

1. Hold the button. The console prints the name, the free memory before and after, and
   the code. If it refuses for lack of memory, note the figure.
2. Pair from an iPhone and an Android phone, once with a wrong code.
3. Send `status`, `catalog` and `watch`, and leave it on for a few publish intervals:
   publishing must continue.
4. Open and close it ten times. Free memory after closing must not keep falling.
5. Pull the antenna and check that `status` still answers while the device reconnects.
