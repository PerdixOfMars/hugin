# Telnet Hugin Automation Option

**Status** Experimental project draft, version 1. This document proposes
a wire protocol. It does not describe a released Hugin capability or an
Internet Standard.

## Abstract

A Telnet automation client needs to distinguish a complete presentation
from an intermediate screen and to determine when the application has
processed preceding input. This option marks completed presentations in
the terminal output stream. A client may also request an ordered input
acknowledgement and inspect the corresponding Munin component tree.
Ordinary terminal data continues to carry the user's interactions.

## 1. Command name and code

| Name | Decimal | Hexadecimal |
| --- | ---: | ---: |
| HUGIN-AUTOMATION | 198 | C6 |

The [IANA Telnet Options registry](https://www.iana.org/assignments/telnet-options/)
lists 198 in an unassigned range. This experimental use confers no
registration or exclusive right. Enable it only by agreement between peers.

The capitalised requirements in this document follow
[BCP 14](https://www.rfc-editor.org/rfc/rfc8174). Telnet commands and option
negotiation follow [RFC 854](https://www.rfc-editor.org/rfc/rfc854) and
[RFC 855](https://www.rfc-editor.org/rfc/rfc855).

## 2. Command meanings and default

The server presents one application interface to the client on one Telnet
connection. The server performs the option. Once negotiation succeeds,
both peers may send subnegotiations under that single agreement.

| Command | Sender | Meaning |
| --- | --- | --- |
| IAC DO 198 | Client | Request or accept automation on this connection. |
| IAC WILL 198 | Server | Offer or accept automation on this connection. |
| IAC DONT 198 | Client | Decline or discontinue automation. |
| IAC WONT 198 | Server | Decline or discontinue automation. |

The default is WONT and DONT. The client SHOULD initiate with DO. The
server MUST refuse unless the application permits automation for this
connection. The reverse direction MUST be refused. A peer MUST NOT send
automation data before agreement. Disabled peers MUST discard option 198
subnegotiations and MUST NOT deliver them as keyboard input.

On activation the server MUST send one `presented` message for the latest
completed presentation. If a paint is in progress or none has completed,
it MUST wait for that paint or the first paint to finish. This establishes
the baseline even when the initial paint preceded negotiation. The client
MUST decode terminal data from connection start and MUST wait for the
baseline before issuing requests. A baseline does not replay terminal data.

Disabling the option ends the automation session and cancels outstanding
requests. Re-enabling requires a new baseline. A reconnect starts a new
session. Clients MUST discard observations and pending requests from earlier
sessions. An automation test requiring the option MUST report refusal.

## 3. Motivation and scope

A TCP read can contain part of a repaint, several repaints, or both. A screen
can temporarily contain controls from two pages. Conversely, an unrelated
animation can produce a complete frame while an input decoder is still
deciding whether Escape begins a longer sequence.

This option distinguishes three facts.

* **Presentation** — the application has finished presenting a coherent
  interface, including layout, focus, drawing and cursor placement.
* **Input completion** — the application has resolved preceding input and
  presented its immediate effects, including the case of no visible effect.
* **Outcome** — a client-defined condition holds on a completed observation.
  A later timer, another participant or an asynchronous service may determine
  when this becomes true.

No message promises that the application is idle or that a physical
terminal has displayed the bytes. The protocol has no application-specific
page names, widget activation commands or simulation controls.

## 4. Subnegotiation format

Each message is one `IAC SB 198 <payload> IAC SE`. The payload is one
[RFC 8259](https://www.rfc-editor.org/rfc/rfc8259) UTF-8 JSON object without
a byte order mark. Its length MUST NOT exceed 1,048,576 octets before Telnet
escaping. Senders MUST double any IAC in subnegotiation data. Receivers MUST
undo Telnet escaping and assemble the complete subnegotiation before decoding
JSON. They MUST preserve the order of data and commands across read boundaries.

All messages require `v` (integer 1) and `type` (case-sensitive string).
The table gives all other required members. Duplicate member names are
invalid. Receivers MUST ignore unknown members within version 1.

| Type | Sender | Required members |
| --- | --- | --- |
| `presented` | Server | `revision` |
| `sync` | Client | `id`, `inspect` (boolean) |
| `synced` | Server | `id`, `revision`, and `content` exactly when requested |
| `error` | Server | `id`, `code` (string) |

IDs and revisions are positive JSON integers up to 9007199254740991.
They MUST NOT wrap. The client chooses strictly increasing IDs and permits
only one outstanding request. Each response echoes the request ID.
No messages from another connection can satisfy a request.

## 5. Presentation and input ordering

### 5.1. Completed presentations

After the baseline, the server MUST emit one `presented` per completed
presentation with a strictly increasing revision. The application MAY
coalesce invalidations before presenting. A change to observable component
state, including focus or bounds, MUST be covered by a presentation even
when it produces no changed terminal cells. A timer tick alone requires
no presentation.

The marker MUST follow all terminal data for that presentation and precede
any data for the next one on the same ordered output stream. The client
MUST commit its reconstructed screen at the marker, before applying later
bytes even if they arrived in the same read. It MUST NOT evaluate screen
conditions against an unfinished repaint.

### 5.2. Synchronisation

The client sends ordinary input followed by `sync`. The request occupies
its exact position in the incoming Telnet stream. The server MUST process
all preceding terminal input and relevant option changes, including window
size, before acknowledging. It MUST preserve this order even when input
and subnegotiation arrive in one socket read.

The client MUST finish a logical input sequence before sending `sync` and
MUST withhold subsequent input and size changes until the reply. The server
MUST allow deferred decoding, including the normal standalone Escape decision,
to resolve. A request MUST NOT supply a synthetic key, force a timeout or
overtake work queued by the input handler. An incomplete sequence that
cannot resolve without further bytes fails with `incomplete-input`.

The server MUST finish immediately resulting presentation work, then send
`synced` for the latest completed revision. It MUST serialize the response
with presentation so that no later presentation bytes intervene between
that revision's marker and the response. Multiple requests can refer to
the same revision. An ignored key needs an acknowledgement and does not
require an artificial repaint.

The server MUST NOT wait for future game ticks, completion of an asynchronous
operation, or a quiet interval. Acknowledging submission of a walk does
not imply arrival. Unrelated presentations MAY occur while a request is
pending and MUST NOT by themselves satisfy it.

### 5.3. Inspection

With `inspect: true`, `synced.content` MUST contain the JSON object exposed
by the inspected Munin window's `to_json()["content"]` for the identified
presentation. Capture it while that presentation is coherent. If newer
changes are already being applied, complete their presentation before
sampling. Never label a live, partially updated tree with the previous
revision. The client can request inspection without sending input.

With `inspect: false`, the server MUST omit `content`. There is no automatic
tree transfer, snapshot history or request for an old revision. Nodes
remain bound to the returned snapshot. Bounds describe that revision only.
Version 1 does not guarantee atomic click targeting across layout changes.

### 5.4. Waiting and closure

For a post-input assertion the client MUST first obtain the matching
acknowledgement. Evaluate the condition against that revision or a later
complete observation. For a pending outcome, check already received newer
revisions before waiting for another marker. Request fresh inspection when
needed. Use a bounded deadline for failure, never elapsed time as evidence
of success. A claim about a future tick requires evidence of that tick.

For an action that closes the connection, the server MUST order the final
presentation marker before orderly closure. A client expecting termination
checks the final marked screen and EOF without requiring a request after
the closing action. Unexpected EOF fails pending waits. EOF alone never
commits a partial frame or acknowledges input.

## 6. Errors and exposure

For a valid request the server sends exactly one `synced` or `error` unless
the session ends. Error codes are `incomplete-input`, `inspection-unavailable`
and `snapshot-too-large`. Never truncate a snapshot. An error fails the
request and carries no synchronisation guarantee. On invalid framing,
oversized incoming data, unsupported version, unknown message type, wrong
direction, invalid fields or unexpected ID, terminate automation negotiation
with DONT or WONT and discard the offending message. Bound buffering while
scanning for the subnegotiation terminator.

Negotiation is not authentication. Restrict automation to authorised test
connections. An inspection MUST expose only the connection's automation
surface. Passwords and other secrets MUST remain masked or absent in
snapshots, errors, traces and diagnostics. Ordinary Telnet provides no
confidentiality. Refusing automation MUST leave ordinary terminal use intact.

## 7. Example exchange

Arrows show direction. Each JSON line stands for a complete subnegotiation.
Terminal data in brackets is illustrative.

```text
C → S  IAC DO 198
S → C  IAC WILL 198
S → C  [initial terminal output]
S → C  {"v":1,"type":"presented","revision":8}
C → S  [Escape]
C → S  {"v":1,"type":"sync","id":1,"inspect":true}
S → C  [unrelated animation]
S → C  {"v":1,"type":"presented","revision":9}
S → C  [detail closes and focus returns]
S → C  {"v":1,"type":"presented","revision":10}
S → C  {"v":1,"type":"synced","id":1,"revision":10,"content":{"type":"container","children":[]}}
C → S  [ignored key]
C → S  {"v":1,"type":"sync","id":2,"inspect":false}
S → C  {"v":1,"type":"synced","id":2,"revision":10}
```

The example uses a minimal illustrative content object. Revision 9 cannot
acknowledge Escape. Revision 10 can satisfy both requests for different
reasons.
