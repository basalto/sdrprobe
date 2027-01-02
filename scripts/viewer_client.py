#!/usr/bin/env python3
"""Emulate a Viewer, from the command line -- for testing the Viewer link
(ADR-0027, src/server/viewer_link.c) without a browser.

sdrprobe's own WebSocket handshake and frame codec (src/server/websocket.c) were
proved correct against a from-scratch client once already, in the ticket
that built them; this is that same client made permanent and reusable
rather than retyped into a heredoc every time the link needs exercising.
It implements RFC 6455 itself -- nothing here imports a websocket library
or shares code with src/server/websocket.c -- so it stays an independent check on
the wire format, not a client built from the same assumptions as the
server.

Usage:

    ./sdrprobe web --no-browser --file testfiles/gsm_arfcn_69.bin &

    # Print messages as they arrive, forever:
    python3 scripts/viewer_client.py

    # A fixed number of messages, then exit:
    python3 scripts/viewer_client.py --count 20

    # A timed run with a bytes/sec, message-rate and end-to-end age summary
    # -- what ticket 05's "Measured" acceptance criterion asks for:
    python3 scripts/viewer_client.py --stats 5

    # Only some streams:
    python3 scripts/viewer_client.py --subscribe spectrum,receiver_state

    # Link health only -- sent/dropped/high-water and server CPU (ticket 08):
    python3 scripts/viewer_client.py --subscribe link_health --count 5

    # Retune the receiver and watch the command_result (ticket 06) --
    # needs a live receiver; a capture refuses every retune:
    python3 scripts/viewer_client.py --send "tune 948400000" --count 5

    # Against a server bound beyond loopback (ADR-0027's 2026-09-17
    # amendment, e.g. `server --serve-bind any --serve-token XXXXXXXX`):
    python3 scripts/viewer_client.py --host 192.168.1.5 --token XXXXXXXX \
        --count 5

    # A deliberately slow client: read nothing for N seconds, then resume
    # and report what came back -- the one behaviour ADR-0027's whole
    # transport design exists to prove (a Viewer stays current, never
    # replays a backlog):
    python3 scripts/viewer_client.py --slow 3 --stats 2

    # Run two of these at once, one plain and one --slow, against the same
    # server, to see the fast one accumulate sent counts with no drops
    # while the slow one's dropped count rises on the SERVER's side (read
    # from the server's own stderr, which this script does not see).

End-to-end age assumes the client and server share a machine and hence a
CLOCK_MONOTONIC epoch (true on Linux, where Python's time.monotonic() is
that same clock) -- it is not a claim about a network path and would need
rework to measure one.
"""
import argparse
import base64
import hashlib
import json
import os
import socket
import struct
import sys
import time

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

OPCODE_TEXT = 0x1
OPCODE_BINARY = 0x2
OPCODE_CLOSE = 0x8
OPCODE_PING = 0x9
OPCODE_PONG = 0xA

MESSAGE_TYPE_NAMES = {1: "spectrum", 2: "waterfall", 3: "survey_spectrum",
                      4: "fm_spectrum", 5: "fm_audio",
                      6: "fm_audio_spectrum", 7: "fm_scatter",
                      8: "tetra_scatter", 9: "tetra_profile",
                      10: "srd_envelope", 11: "srd_chips",
                      12: "adsb_landscape", 13: "adsb_confidence",
                      14: "adsb_envelope", 15: "adsb_scatter",
                      16: "gsm_corr", 17: "gsm_soft", 18: "gsm_phase",
                      19: "gsm_scatter",
                      20: "lte_pss", 21: "lte_sss", 22: "lte_channel",
                      23: "lte_ports", 24: "lte_scatter",
                      25: "magnitude", 26: "scatter", 27: "fm_sound",
                      28: "nr_pss", 29: "nr_sss", 30: "nr_channel",
                      31: "nr_index", 32: "nr_scatter",
                      33: "wifi_scatter", 34: "wifi_channel"}

# The message types carrying VIEWER_RANGE_HEADER_BYTES rather than the
# plain 20-byte one: an array whose frequencies are its own, not the
# receiver's. Named rather than written as `mtype == 3` in two places,
# which is how the second of those two places came to be missed when the
# first was added. The FM audio spectrum (6) rides it too; the waveform (5)
# and the constellation (7) are on the plain header.
RANGE_HEADER_TYPES = (3, 4, 6)

# survey_spectrum and survey_state (ticket 07) were missing here until
# ticket 14 needed to subscribe to them for a bench-serve comparison and
# found `--subscribe survey_spectrum` refused as an "unknown stream" --
# this script's own copy of the stream list had not been touched since
# before those two existed. `decode_binary()`'s header offsets below
# needed the same catch-up (viewer_message.h's own comment
# is what they are transcribed from).
ALL_STREAMS = ("spectrum", "waterfall", "receiver_state", "link_health",
               "survey_spectrum", "survey_state", "fm_spectrum",
               "fm_state", "fm_audio", "fm_audio_spectrum", "fm_scatter",
               "gsm_state",
               "gsm_corr", "gsm_soft", "gsm_phase", "gsm_scatter",
               "adsb_state",
               "adsb_landscape", "adsb_confidence", "adsb_envelope",
               "adsb_scatter",
               "tetra_state", "tetra_scatter", "tetra_profile",
               "srd_state", "srd_envelope", "srd_chips",
               "lte_state",
               "nr_state",
               "lte_pss", "lte_sss", "lte_channel", "lte_ports", "lte_scatter",
               "nr_pss", "nr_sss", "nr_channel", "nr_index", "nr_scatter",
               "wifi_state", "wifi_log", "wifi_scatter", "wifi_channel",
               "magnitude", "scatter", "fm_sound",
               "settings_state", "cal_state", "gps_state", "gps_position")

# Where the receiver is, so only when it is asked for by name (ADR-0033).
# WiFi's two name other people's networks and devices, so likewise.
DEFAULT_STREAMS = tuple(s for s in ALL_STREAMS
                        if s not in ("gps_position", "wifi_state", "wifi_log"))


class ViewerClient:
    """A minimal RFC 6455 client: enough to subscribe and read what a
    Viewer link sends, nothing about sdrprobe's own frame layout baked in
    beyond the header this script deliberately knows how to decode."""

    def __init__(self, host, port, timeout=10, token=None):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self._buf = b""
        self._handshake(host, port, token)

    def _handshake(self, host, port, token=None):
        # ADR-0027's amendment (2026-09-17): --serve-bind beyond loopback
        # requires --serve-token, and every request -- this handshake
        # included -- must then carry it back as `?token=...`, exactly
        # (viewer_link.c's token_authorized() does not URL-decode it, so
        # neither does this).
        path = f"/viewer?token={token}" if token else "/viewer"
        key = base64.b64encode(os.urandom(16)).decode()
        request = (
            f"GET {path} HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            f"Upgrade: websocket\r\n"
            f"Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n\r\n"
        ).encode()
        self.sock.sendall(request)
        response = self.sock.recv(4096)
        status = response.split(b"\r\n", 1)[0]
        if b"101" not in status:
            raise RuntimeError(f"handshake refused: {status!r}")
        expected = base64.b64encode(
            hashlib.sha1((key + GUID).encode()).digest()
        ).decode()
        if expected.encode() not in response:
            raise RuntimeError("Sec-WebSocket-Accept did not match -- "
                              "server and client disagree about the "
                              "handshake")

    def subscribe(self, streams):
        self._send_text("subscribe " + " ".join(streams))

    def send(self, line):
        """A raw command line (ticket 06) -- `tune <hz>`, whitespace-
        delimited, exactly what a Viewer sends. No parsing here; the
        server's own viewer_command.h owns what a line means."""
        self._send_text(line)

    def _send_text(self, text):
        self._send_frame(OPCODE_TEXT, text.encode())

    def _send_frame(self, opcode, payload):
        mask = os.urandom(4)
        length = len(payload)
        first = 0x80 | opcode
        if length <= 125:
            header = bytes([first, 0x80 | length])
        elif length <= 0xFFFF:
            header = bytes([first, 0x80 | 126]) + struct.pack(">H", length)
        else:
            header = bytes([first, 0x80 | 127]) + struct.pack(">Q", length)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(header + mask + masked)

    def recv_message(self, timeout=None):
        """One complete WebSocket message: (opcode, payload). Answers pings
        with pongs itself, transparently -- a Viewer link does not need a
        caller of this to know about keepalives. Never called while
        deliberately simulating a slow client -- that is done by simply
        not calling this for a while, which is the whole point."""
        if timeout is not None:
            self.sock.settimeout(timeout)
        while True:
            frame = self._recv_frame()
            if frame is None:
                raise ConnectionError("the Viewer link closed the connection")
            opcode, payload = frame
            if opcode == OPCODE_PING:
                self._send_frame(OPCODE_PONG, payload)
                continue
            if opcode == OPCODE_PONG:
                continue
            if opcode == OPCODE_CLOSE:
                raise ConnectionError("the Viewer link sent a close frame")
            return opcode, payload

    def _recv_frame(self):
        while True:
            parsed = self._try_parse_one_frame()
            if parsed is not None:
                return parsed
            chunk = self.sock.recv(1 << 16)
            if not chunk:
                return None
            self._buf += chunk

    def _try_parse_one_frame(self):
        buf = self._buf
        if len(buf) < 2:
            return None
        b0, b1 = buf[0], buf[1]
        opcode = b0 & 0x0F
        masked = bool(b1 & 0x80)
        length = b1 & 0x7F
        offset = 2
        if length == 126:
            if len(buf) < offset + 2:
                return None
            length = struct.unpack(">H", buf[offset:offset + 2])[0]
            offset += 2
        elif length == 127:
            if len(buf) < offset + 8:
                return None
            length = struct.unpack(">Q", buf[offset:offset + 8])[0]
            offset += 8
        mask_key = None
        if masked:
            if len(buf) < offset + 4:
                return None
            mask_key = buf[offset:offset + 4]
            offset += 4
        if len(buf) < offset + length:
            return None
        payload = buf[offset:offset + length]
        if mask_key:
            payload = bytes(c ^ mask_key[i % 4] for i, c in enumerate(payload))
        self._buf = buf[offset + length:]
        return opcode, payload

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def decode_binary(payload):
    """The wire format viewer_message.h documents: version, type, reserved,
    tuning_generation, timestamp_ms, bins, then the type's own arrays, all
    little-endian. Returns a dict; raises on a payload too short for its
    own declared header, which a version mismatch would produce.

    Types 3, 4 and 6 (survey_spectrum, ticket 07; fm_spectrum, ticket 14's
    Phase 4; fm_audio_spectrum, the FM analysis charts) share a wider header
    than the base types -- `lower_hz`/`upper_hz` at offsets 20/24 before the
    one float32 array, rather than starting the array at 20 -- because neither
    array sits on the receiver's own frequency grid, so a bin index means
    nothing without the range beside it (viewer_message.h's own comment on
    VIEWER_RANGE_HEADER_BYTES). The FM waveform (5) is one plain array on the
    base header; the FM constellation (7) is two, i then q, like a spectrum's
    average/peak."""
    if len(payload) < 20:
        raise ValueError(f"binary message too short: {len(payload)} bytes")
    version, mtype = payload[0], payload[1]
    generation, timestamp_ms, bins = struct.unpack_from("<IQI", payload, 4)
    lower_hz = upper_hz = None
    if mtype == 27:
        # Sound: its rate, then frames of left and right as 16-bit samples.
        rate, = struct.unpack_from("<f", payload, 20)
        if len(payload) != 24 + bins * 4:
            raise ValueError(f"sound message of {len(payload)} bytes does not "
                             f"hold {bins} frames")
        return {"stream": "fm_sound", "version": version,
                "tuning_generation": generation, "timestamp_ms": timestamp_ms,
                "bins": bins, "rate_hz": rate}
    if mtype in RANGE_HEADER_TYPES:
        header_len = 28
        array_count = 1
        if len(payload) < header_len:
            raise ValueError(f"binary message too short: {len(payload)} bytes")
        lower_hz, upper_hz = struct.unpack_from("<II", payload, 20)
    else:
        header_len = 20
        # Two arrays for the spectrum (average then peak) and for the
        # constellations (i/x then q/y: FM's RDS and TETRA's phase steps); one
        # for everything else on the base header (the waterfall row, the FM
        # audio waveform, the TETRA profile).
        array_count = 2 if mtype in (1, 7, 8, 15, 19, 24, 26, 32, 33) else 1
    arrays_bytes = len(payload) - header_len
    expected = bins * 4 * array_count
    if arrays_bytes != expected:
        raise ValueError(
            f"type {mtype} declares {bins} bins ({expected} bytes) but "
            f"carries {arrays_bytes}")
    arrays = []
    offset = header_len
    for _ in range(array_count):
        arrays.append(struct.unpack_from(f"<{bins}f", payload, offset))
        offset += bins * 4
    result = {
        "stream": MESSAGE_TYPE_NAMES.get(mtype, f"type{mtype}"),
        "version": version,
        "tuning_generation": generation,
        "timestamp_ms": timestamp_ms,
        "bins": bins,
        "arrays": arrays,
    }
    if mtype in RANGE_HEADER_TYPES:
        result["lower_hz"] = lower_hz
        result["upper_hz"] = upper_hz
    return result


def run_print(client, count):
    n = 0
    while count is None or n < count:
        opcode, payload = client.recv_message()
        now_ms = time.monotonic() * 1000.0
        if opcode == OPCODE_TEXT:
            state = json.loads(payload)
            if state.get("type") == "link_health":
                # Only the streams that have carried something: link_health
                # names every stream in the enum now, and nine entries of
                # which six read 0/0 is a line nobody reads.
                busy = " ".join(
                    f"{name}={c['sent']}/{c['dropped']}"
                    for name, c in state.get("streams", {}).items()
                    if c["sent"] or c["dropped"])
                print(f"link_health     server_cpu={state['server_cpu_percent']:.1f}% "
                     f"sent/dropped {busy or '(nothing yet)'} "
                     f"high_water={format_bytes(state['send_queue_high_water'])} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "command_result":
                print(f"command_result  command={state['command']!r} "
                     f"ok={state['ok']} error={state['error']}")
            elif state.get("type") == "survey_state":
                print(f"survey_state    status={state['status']!r} "
                     f"candidates={state['candidate_count']} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "fm_state":
                # The funnel's sentence, not its five counts: it arrives
                # already decided (fm_view_model.h), and re-deriving a
                # verdict here would be the second presentation the whole
                # view-model seam exists to prevent.
                print(f"fm_state        pilot="
                     f"{'locked' if state['pilot_locked'] else 'no lock'} "
                     f"pi={state['pi']:#06x} ps={state['ps']!r} "
                     f"reading={state['reading']!r} "
                     f"scanning={state.get('scanning')} "
                     f"stations={len(state.get('stations', []))} "
                     f"scan_status={state.get('scan_status')!r} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "gsm_state":
                # Both readouts arrive already decided (gsm_view_model.h) and
                # as names, so this prints the verdict rather than inferring
                # one from the fields under it.
                print(f"gsm_state       arfcn={state['arfcn']} "
                     f"sch={state['sch']} bsic={state['bsic']} "
                     f"bcch={state['bcch']} "
                     f"mcc={state['mcc']} mnc={state['mnc']} "
                     f"lac={state['lac']} cell={state['cell_id']} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "adsb_state":
                print(f"adsb_state      ready={state['ready']} "
                     f"frames={state['frames']} pos={state['positions']} "
                     f"funnel={state['preambles']}/{state['shaped']}/"
                     f"{state['crc_failed']}/{state['decoded']} "
                     f"log={len(state['log'])} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "tetra_state":
                print(f"tetra_state     rate_ok={state['rate_supported']} "
                     f"lock={state['lock']:.2f} "
                     f"id={state['mcc']}-{state['mnc']} "
                     f"colour={state['colour']} la={state['la']} "
                     f"funnel={state['bursts_total']}/"
                     f"{state['blocks_total']}/{state['blocks_failed']}/"
                     f"{state['broadcast_total']} log={len(state['log'])} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "srd_state":
                print(f"srd_state       ready={state['ready']} "
                     f"tx={state['transmissions']} "
                     f"frames={state['frames']} "
                     f"carrier={state['carrier_offset_hz'] / 1e3:+.1f} kHz "
                     f"log={len(state['log'])} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "lte_state":
                print(f"lte_state       earfcn={state['earfcn']} "
                     f"band={state['band']} "
                     f"pci={state['pci'] if state['cell_valid'] else '-'} "
                     f"ppm={state['crystal_ppm']:+.1f} "
                     f"funnel={state['blocks_seen']}/{state['cells_found']}/"
                     f"{state['mibs_decoded']}/{state['mibs_confirmed']} "
                     f"mib={state['bandwidth_rb']}rb/"
                     f"{state['antenna_ports']}port "
                     f"findings={len(state['findings'])} "
                     f"found={len(state['found'])} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "wifi_state":
                # Counts, and no name or address: this goes to a terminal.
                print(f"wifi_state      channel={state['channel']} "
                     f"scanning={state['scanning']} "
                     f"networks={state['network_count']} "
                     f"devices={state['device_count']} "
                     f"{state['use']!r} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "wifi_log":
                print(f"wifi_log        frames={len(state['frames'])} "
                     f"{state['log_note']!r} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "nr_state":
                print(f"nr_state        scanning={state['scanning']} "
                     f"note={state['note']!r} "
                     f"cells={[(c['pci'], c['operators']) for c in state['cells']]} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "settings_state":
                st, ap = state["staged"], state["applied"]
                print(f"settings_state  open={state['open']} "
                     f"dirty={state['dirty']} "
                     f"ppm={st['ppm']!r}/{ap['ppm']} "
                     f"gain={st['gain']!r}/{ap['gain']!r} "
                     f"fft={st['fft_size']}/{ap['fft_size']} "
                     f"dc={st['remove_dc']}/{ap['remove_dc']} "
                     f"note={st['ppm_note']!r} "
                     f"notice={state['notice']!r} "
                     f"err={state['error']!r} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "cal_state":
                print(f"cal_state       open={state['open']} "
                     f"running={state['running']} "
                     f"src={state['source']} "
                     f"obs={state['observed_ppm']:+.2f} "
                     f"centre={state['centre_ppm']:+.2f} "
                     f"sem={state['sem_ppm']:.2f} "
                     f"n={state['residuals']} "
                     f"locked={state['locked']} "
                     f"unmet={state['unmet']!r} "
                     f"health={state['health']} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            elif state.get("type") == "receiver_state":
                print(f"receiver_state  center={state['center_hz'] / 1e6:.6f} MHz "
                     f"rate={state['sample_rate_hz'] / 1e6:.3f} MS/s "
                     f"ppm={state['ppm']:+g} generation={state['tuning_generation']} "
                     f"screen={state['screen']} "
                     f"fft={state.get('fft_size', 0)} "
                     f"clock={state.get('clock', '')!r} "
                     f"age={now_ms - state['timestamp_ms']:.1f} ms")
            else:
                # Named rather than assumed. This branch used to *be* the
                # receiver_state one, so the first JSON message of a shape
                # it had never seen crashed with a KeyError on `center_hz`
                # -- which is what a real `survey_state` did the day ticket
                # 07 added it. A reader that does not recognise a message
                # should say so, not guess.
                print(f"{state.get('type', 'unknown'):<15} "
                     f"(no printer here) {state}")
        else:
            msg = decode_binary(payload)
            print(f"{msg['stream']:<14}  bins={msg['bins']:<6} "
                 f"bytes={len(payload):<7} generation={msg['tuning_generation']} "
                 f"age={now_ms - msg['timestamp_ms']:.1f} ms")
        n += 1


def format_bytes(n):
    """Decimal SI, matching AGENTS.md's units convention: a byte count
    (storage, a buffer size) as KB at 1000 / MB at 1e6 -- never KiB/MiB."""
    if n >= 1e6:
        return f"{n / 1e6:.2f} MB"
    return f"{n / 1e3:.1f} KB"


def format_bps(bytes_per_second):
    """Decimal SI, matching AGENTS.md's units convention: throughput as
    bits/sec (a network figure), Kbps at 1000, Mbps at 1e6 -- never a
    byte count wearing a bits-per-second label, never binary."""
    bits = bytes_per_second * 8
    if bits >= 1e6:
        return f"{bits / 1e6:.2f} Mbps"
    return f"{bits / 1e3:.1f} Kbps"


def run_stats(client, seconds):
    """What ticket 05's 'Measured' criterion asks for: throughput per
    stream, message rate, and end-to-end age (min/mean/max) -- printed as
    one summary rather than a message per line, since that is what a
    number to write into a ticket looks like."""
    per_stream = {}
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        try:
            opcode, payload = client.recv_message(timeout=remaining)
        except socket.timeout:
            break
        now_ms = time.monotonic() * 1000.0
        if opcode == OPCODE_TEXT:
            state = json.loads(payload)
            stream = state.get("type", "receiver_state")
            # command_result is a reply (on-demand), not a paced stream, and
            # carries no timestamp to age against -- it arrives whenever a
            # --send line is answered, so a stats run that read its own `view`
            # reply used to crash here on the missing key. Nothing to measure.
            if "timestamp_ms" not in state:
                continue
            ts_ms = state["timestamp_ms"]
        else:
            msg = decode_binary(payload)
            stream = msg["stream"]
            ts_ms = msg["timestamp_ms"]
        s = per_stream.setdefault(stream, {"count": 0, "bytes": 0, "ages": []})
        s["count"] += 1
        s["bytes"] += len(payload)
        s["ages"].append(now_ms - ts_ms)

    print(f"{seconds:.1f} s window:")
    for stream in ALL_STREAMS:
        s = per_stream.get(stream)
        if not s:
            print(f"  {stream:<14} nothing received (not subscribed, or "
                 f"the server never had it ready)")
            continue
        ages = s["ages"]
        print(f"  {stream:<14} {s['count']:>4} messages, "
             f"{format_bps(s['bytes'] / seconds):>12}, "
             f"age min/mean/max = {min(ages):.1f}/"
             f"{sum(ages) / len(ages):.1f}/{max(ages):.1f} ms")


def run_slow(client, sleep_seconds, then_seconds):
    """Simulates a slow Viewer by simply not reading for `sleep_seconds` --
    the server's own send buffer and this link's one-pending-per-stream
    rule do the rest (ADR-0027). Prints what arrives once reading resumes;
    a healthy link shows recent data, not a queue of everything missed."""
    print(f"not reading for {sleep_seconds:.1f} s (simulating a slow "
         f"Viewer)...")
    time.sleep(sleep_seconds)
    print("resuming reads:")
    run_stats(client, then_seconds)


def main():
    parser = argparse.ArgumentParser(
        description="Emulate a Viewer against sdrprobe's Viewer link, "
                   "for testing without a browser.")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--token", default=None,
                       help="the --serve-token value, required once the "
                            "server was started with --serve-bind beyond "
                            "loopback (ADR-0027's 2026-09-17 amendment)")
    parser.add_argument("--subscribe", default=",".join(DEFAULT_STREAMS),
                       help="comma-separated streams: spectrum,waterfall,"
                            "receiver_state,link_health... (default: all but "
                            "gps_position, which says where the receiver is)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--count", type=int, metavar="N",
                     help="print N messages, then exit")
    mode.add_argument("--stats", type=float, metavar="SECONDS",
                     help="run for SECONDS, then print a rate/age summary")
    parser.add_argument("--slow", type=float, metavar="SECONDS",
                       help="do not read for SECONDS before starting "
                            "(pairs with --stats to show what a resumed "
                            "slow client receives)")
    parser.add_argument("--send", action="append", metavar="LINE",
                       help="a raw command line to send after subscribing "
                            "(ticket 06), e.g. --send 'tune 948400000'; "
                            "repeatable, sent in order")
    args = parser.parse_args()

    streams = [s.strip() for s in args.subscribe.split(",") if s.strip()]
    unknown = set(streams) - set(ALL_STREAMS)
    if unknown:
        parser.error(f"unknown stream(s): {', '.join(sorted(unknown))}")

    client = ViewerClient(args.host, args.port, token=args.token)
    client.subscribe(streams)
    print(f"subscribed to {', '.join(streams)} at "
         f"{args.host}:{args.port}", file=sys.stderr)
    for line in args.send or []:
        client.send(line)
        print(f"sent: {line}", file=sys.stderr)

    try:
        if args.slow is not None:
            run_slow(client, args.slow, args.stats or 2.0)
        elif args.stats is not None:
            run_stats(client, args.stats)
        else:
            run_print(client, args.count)
    except (ConnectionError, KeyboardInterrupt) as exc:
        print(f"stopped: {exc}", file=sys.stderr)
    finally:
        client.close()


if __name__ == "__main__":
    main()
