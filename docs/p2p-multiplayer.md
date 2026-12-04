# Peer-to-peer multiplayer with WebRTC data channels

A guide to building peer-to-peer (P2P) multiplayer for a game on WebRTC data channels, using the C++ library
[libdatachannel](https://libdatachannel.org) as the primary implementation. It is written for an experienced C++
programmer who has not worked with network protocols before: every protocol step, object and API call is explained,
including why it exists.

## Read this first: what is verified and what is not

- **Every libdatachannel name, signature, default value and behaviour in this guide is written from memory of the
  library's public API and documentation (roughly the 0.19 to 0.22 releases), not checked against a copy.** The library
  was not available when this was written. Where I am less sure of a detail it is marked **(unsure)**. Before relying
  on any of it, open the library's `rtc/*.hpp` headers (they are short and readable) and its `examples/` directory,
  and treat those as authoritative. The library is pre-1.0 and has changed its API between releases; expect small
  differences (return types, defaults, added overloads).
- The sketches that do **not** use libdatachannel (queue, serialisation, clock estimation, lockstep, rollback,
  snapshot interpolation) were syntax-checked with MSVC (`/std:c++latest /W4 /WX /Zs`, with and without exceptions).
  They were **not** run or unit-tested: they illustrate structure, and a real implementation needs tests (see
  [Testing](#10-testing)).
- Sketches that use libdatachannel (`PeerConnection` setup, signalling, channels) are **not compiled**.
- Throughout, **[Requirement]** marks something the protocols or the library demand, and **[Design choice]** marks
  something that is just a sensible default you may change.
- The Skye integration chapter is a **design proposal**. Nothing in it exists in the engine today.

## Contents

1. [Conceptual model](#1-conceptual-model)
   - [Why peer-to-peer](#11-why-peer-to-peer-versus-client-server-versus-relay)
   - [Topologies](#12-topologies)
   - [NATs and why direct connections are hard](#13-nats-and-why-direct-connections-are-hard)
   - [What WebRTC is, and the data channel stack](#14-what-webrtc-is-and-the-data-channel-stack)
   - [Reliable, unreliable, ordered, unordered](#15-reliability-modes)
   - [Message sizes, MTU, congestion control](#16-message-size-mtu-and-congestion-control)
   - [Browser and native interoperability](#17-why-browsers-and-native-programs-interoperate)
2. [Connection establishment, step by step](#2-connection-establishment-step-by-step)
3. [The libdatachannel objects, one by one](#3-the-libdatachannel-objects-one-by-one)
   - [3.1 Logging](#31-logging-rtcinitlogger)
   - [3.2 `rtc::Configuration` and `rtc::IceServer`](#32-rtcconfiguration-and-rtciceserver)
   - [3.3 STUN and TURN servers](#33-stun-and-turn-servers-as-an-object-you-depend-on)
   - [3.4 `rtc::PeerConnection`](#34-rtcpeerconnection)
   - [3.5 `rtc::Description`](#35-rtcdescription)
   - [3.6 `rtc::Candidate`](#36-rtccandidate)
   - [3.7 `rtc::DataChannel` and its options](#37-rtcdatachannel-rtcdatachannelinit-and-rtcreliability)
   - [3.8 The signalling channel](#38-the-signalling-channel-rtcwebsocket-and-rtcwebsocketserver)
   - [3.9 Global cleanup](#39-global-cleanup-rtccleanup)
   - [3.10 Putting it together](#310-putting-it-together-a-complete-connection-sketch)
4. [Threading and exceptions](#4-threading-and-exceptions)
5. [Game netcode on top](#5-game-netcode-on-top)
6. [Alternatives compared](#6-alternatives-compared)
7. [Skye integration proposal](#7-skye-integration-proposal)
8. [Debugging](#8-debugging)
9. [Security](#9-security)
10. [Testing](#10-testing)
11. [Glossary](#11-glossary)
12. [Further reading](#12-further-reading)

---

## 1. Conceptual model

### 1.1 Why peer-to-peer versus client-server versus relay

A multiplayer game must get each player's actions to the other players and agree on what happened. There are three
shapes for the network paths.

| | Client-server (dedicated) | Peer-to-peer (direct) | Relayed |
|---|---|---|---|
| Path | player to your server to player | player to player | player to relay to player |
| You run | a game server per match (CPU and bandwidth) | only a small signalling server | a relay (bandwidth only) |
| Cost scales with | players online | almost nothing | traffic of relayed players |
| Latency | two legs via the server | one direct leg (best) | two legs via the relay |
| Authority | the server, so cheating is hard | nobody, or one player | same as P2P |
| NAT problem | none for players (server has a public address) | the central difficulty | solved: both sides connect outwards |
| Fits | competitive games, large worlds | co-op, small matches, fighting games, turn-based | the fallback when direct fails |

Peer-to-peer is attractive for a small engine and small games for four reasons: no game servers to run, lowest
possible latency between two players, simple scaling, and (with WebRTC) the same code path can reach browsers. Its
costs are equally real: connections can fail because of NATs, there is no trusted authority (cheating, see
[section 9](#9-security)), the weakest link's connection affects everybody, and a player's IP address is visible to
peers (a privacy point; a relay hides it).

"Relayed" is not a separate product in WebRTC: it is what ICE falls back to when a direct path cannot be found, using
a **TURN** server (section 2.5). A well-engineered P2P game therefore is "direct when possible, relayed when not",
and your design must tolerate the relayed path's extra latency.

### 1.2 Topologies

```
Full mesh (N players, N(N-1)/2 links)     Host-authoritative star          Relayed
     A ---- B                                    A                         A --\
     | \  / |                                   /|\                           R -- B   (R = TURN relay)
     |  \/  |                              B - H - C                      C --/
     |  /\  |                                   \|                         (each arrow really goes through R)
     D ---- C                                    D
```

- **Full mesh.** Every peer connects to every other. 4 players need 6 connections, 8 need 28; each peer sends each
  message N-1 times, so upstream bandwidth grows linearly per peer and total links grow quadratically. Every peer must
  be able to reach every other, so one bad NAT pairing breaks the match. This is the natural topology for
  **deterministic lockstep and rollback** (everybody needs everybody's inputs), up to about 4 to 6 players.
- **Host-authoritative star.** One peer (the **host**) is the server; the others connect only to it. N-1 links, host
  upload scales linearly with players. The host runs the authoritative simulation and sends state; clients send
  inputs. This is the natural topology for **snapshot-based state sync** and larger player counts, and it permits a
  simple anti-cheat story (clients cannot change the rules, though the host can). Its weakness is that the host's
  connection quality is everyone's quality, and that when the host leaves, the match ends unless you implement host
  migration (section 5.9).
- **Relayed.** Not a topology on its own, but any link in either topology may be relayed individually by TURN.

[Design choice] pick the topology from the netcode model (section 5), not the reverse.

### 1.3 NATs and why direct connections are hard

IPv4 addresses ran out, so most home and mobile networks use **network address translation (NAT)**: many devices share
one public address. The NAT device (your router, or your carrier's) rewrites outgoing packets: a packet from private
`192.168.1.20:54321` to `203.0.113.9:3478` leaves with source `198.51.100.7:40000` (the **mapping**), and the NAT
remembers that mapping so replies to `198.51.100.7:40000` are forwarded back. **Unsolicited inbound packets are
dropped**, because no mapping exists. That is why you cannot simply "connect to your friend's IP": their NAT has no
mapping for you.

Two properties of a NAT decide whether peers can reach each other (RFC 4787 gives the precise vocabulary):

- **Mapping behaviour**: does the NAT reuse the same public `ip:port` for a given private `ip:port` regardless of
  destination (endpoint-independent mapping), or does it allocate a new public port per destination (address- or
  port-dependent mapping)?
- **Filtering behaviour**: which inbound packets does it let through an existing mapping: from anyone
  (endpoint-independent), only from addresses you have sent to (address-dependent), or only from the exact `ip:port`
  you sent to (address-and-port-dependent)?

The older, informal names (still widely used) combine these:

| Name | Mapping | Filtering | Direct P2P |
|---|---|---|---|
| Full cone | same port for all destinations | anyone may send | works |
| Restricted cone | same port | only addresses you contacted | works with hole punching |
| Port-restricted cone | same port | only exact `ip:port` you contacted | works with hole punching |
| Symmetric | **new port per destination** | only exact `ip:port` | fails against another symmetric or port-restricted NAT; usually needs a relay |

**UDP hole punching** is how direct connections happen: peers A and B each learn their own public address (via a STUN
server), exchange those addresses through a third party (signalling), and then **send packets to each other at the same
time**. A's outgoing packet creates a mapping in A's NAT that permits B's reply; B's does the same for A. Once each
side has sent one packet, both NATs let the other's packets through. For this to work the mapping A's NAT made when
talking to the STUN server must be the same one used when talking to B, that is, mapping must be endpoint-independent.
A **symmetric NAT** breaks the premise: the port it showed the STUN server is not the port it uses towards B. Carrier
grade NAT (CGNAT, used by many mobile and some home ISPs) stacks a second NAT and is frequently symmetric. Some NATs
also lack **hairpinning** (two devices behind the *same* NAT reaching each other via the public address), which is why
peers also try their private ("host") addresses.

Firewalls add another failure: networks (corporate, school, some hotels) that block outbound UDP altogether. A
relay over TCP or TLS on port 443 is the only way through.

Everything in section 2 is, in essence, an automated way to try all of those possibilities in the best order and
report which worked.

### 1.4 What WebRTC is, and the data channel stack

**WebRTC** is a set of standards (IETF protocols plus a W3C browser API) for real-time peer-to-peer communication,
designed for audio and video calls but including **data channels** for arbitrary messages. It is not one protocol; it
is a stack, and understanding each layer tells you what the library does for you:

```
 your game messages (bytes)
 â”Œâ”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”
 â”‚ Data channels: labelled message streams  â”‚  RFC 8831 (channels), RFC 8832 (DCEP: opening/negotiating them)
 â”œâ”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”¤
 â”‚ SCTP  (message framing, streams,         â”‚  RFC 9260 (SCTP), RFC 3758 (partial reliability),
 â”‚        reliability options, congestion   â”‚  RFC 8261 (SCTP encapsulated in DTLS)
 â”‚        control, fragmentation)           â”‚
 â”œâ”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”¤
 â”‚ DTLS  (encryption, authentication of     â”‚  RFC 6347 (DTLS 1.2), RFC 8842 (SDP for DTLS)
 â”‚        the peer by certificate)          â”‚
 â”œâ”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”¤
 â”‚ ICE   (find a working path; keep alive)  â”‚  RFC 8445 (ICE), RFC 8489 (STUN), RFC 8656 (TURN)
 â”œâ”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”¤
 â”‚ UDP                                      â”‚
 â””â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”˜
 Out of band: signalling carries SDP (RFC 8866, JSEP RFC 8829) between the peers; WebRTC does not define it.
```

What each layer provides, bottom to top:

1. **UDP** is the carrier. It sends independent datagrams with no connection, no ordering, no retransmission, and a
   practical size limit of about one network packet (section 1.6).
2. **ICE** (Interactive Connectivity Establishment) finds out which pairs of addresses actually work between two
   peers, using STUN to discover public addresses and TURN to relay if nothing else works, and keeps the path alive
   afterwards ("consent freshness" checks). Output: a **selected candidate pair**, a working UDP path.
3. **DTLS** (Datagram TLS, "TLS over UDP") runs on top of that path: a handshake agrees on keys and **encrypts and
   authenticates every packet**. Each peer has a self-signed certificate; the certificate's **fingerprint** is sent in
   the SDP during signalling, and the DTLS handshake is only accepted if the certificate presented matches it. That
   is how you know the endpoint you reached is the one the signalling announced (provided signalling is trustworthy,
   section 9). **WebRTC mandates DTLS: there is no unencrypted data channel.**
4. **SCTP** (Stream Control Transmission Protocol) runs inside DTLS. Plain SCTP is a transport protocol like TCP, but
   message-oriented. It gives: **message boundaries** (you send a message, the peer receives that whole message, never
   a fragment or a merge), multiple independent **streams** in one **association** (the SCTP connection), per-message
   **reliability and ordering choices**, **fragmentation and reassembly**, and **congestion control** (TCP-like).
   WebRTC uses SCTP over DTLS "port 5000" with no real IP layer under it (RFC 8261) - it is purely a framing and
   reliability layer carried in DTLS records.
5. **Data channels (DCEP)**: each channel is one SCTP stream pair (one in each direction) with a **label** (a name you
   choose), an optional **protocol** string, and the reliability settings. Channels are opened by a small message
   (DATA_CHANNEL_OPEN) on the stream, or are pre-agreed ("negotiated"), see section 2.8.

What WebRTC deliberately does *not* give you: signalling (how peers find each other and exchange the descriptions),
authentication of *who* the peer is (only that it is the one that the signalling server named), any game logic, and
any lobby or matchmaking.

### 1.5 Reliability modes

A data channel has two independent settings, chosen when it is created and fixed for its lifetime:

- **Ordered or unordered** delivery.
- **Reliability**: fully reliable, or partially reliable with either a **maximum number of retransmissions**
  (`maxRetransmits`) or a **maximum lifetime** in milliseconds (`maxPacketLifeTime`). The two limits are mutually
  exclusive.

| Settings | Behaviour | Like | Use for |
|---|---|---|---|
| ordered, reliable (default) | every message arrives, in order; a lost packet delays everything behind it on that channel (**head-of-line blocking**) | TCP | lobby, chat, joining, rules, events that must not be lost, final scores |
| unordered, reliable | every message arrives, order not guaranteed; no head-of-line blocking | - | independent bulk messages |
| unordered, `maxRetransmits = 0` | each message is sent once, loss is final, order not guaranteed | UDP (but congestion-controlled) | frequently resent state: inputs sent redundantly, snapshots, positions, pings |
| ordered, `maxRetransmits = 0` | sent once; late/reordered messages are dropped rather than delivered out of order (SCTP skips them with FORWARD-TSN) | "latest wins" | continuous state where an old value is useless |
| `maxPacketLifeTime = T` | retransmitted until `T` ms have elapsed, then abandoned | - | time-limited data, e.g. input valid for 100 ms |

[Design choice] Use **one reliable ordered channel** for control traffic and **one unordered, zero-retransmit channel**
for the per-tick stream. Do not mix message types with different needs on one channel. A reliable channel's
retransmissions will delay later reliable messages, and a "lossy" channel is exactly right for data you will replace
in 16 ms anyway.

Two subtleties experienced UDP programmers should know:

- "Unreliable" channels are still **congestion-controlled and still fragment** messages. A message larger than one
  packet is split into several SCTP chunks; with `maxRetransmits = 0` **losing any one fragment loses the whole
  message**. Keep unreliable messages below the single-packet size (section 1.6).
- Chrome and Firefox define `maxRetransmits` and `maxPacketLifeTime` per channel, and the SCTP implementation treats
  the limits as best-effort: a message *may* still be retransmitted a bit or delivered late. Do not build correctness
  on "never delivered late"; put a tick number in every message and discard stale data yourself.

### 1.6 Message size, MTU and congestion control

- **MTU** (maximum transmission unit) is the largest IP packet a network path carries without fragmentation; the
  Internet minimum for IPv6 is 1280 bytes, and the common Ethernet value is 1500. After subtracting IP (20 or 40
  bytes), UDP (8), DTLS record overhead (about 13 header bytes plus a 16 byte authentication tag with AES-GCM), and
  the SCTP common header (12) and DATA chunk header (16), the application payload that fits in **one** packet is
  roughly **1100 to 1200 bytes**. [Design choice] Keep gameplay messages at or below about **1000 bytes** unless you
  have measured otherwise.
- libdatachannel's `Configuration::mtu` sets the MTU it assumes; I believe the default corresponds to the 1280-byte
  floor so that it works anywhere **(unsure of the exact default)**.
- **Maximum message size** is a separate, larger limit: it is how big a *reassembled* message may be. It is
  announced in the SDP as `a=max-message-size`. The older default is 65536 bytes (64 KiB) when the attribute is
  absent. Chrome announces 262144 (256 KiB); Firefox announces a much larger value. Real cross-browser interop: stay at or
  below **16 KiB** for large messages (a long-standing guideline), and send big blobs (a map, a save) in your own
  chunks over the reliable channel. libdatachannel exposes the negotiated limit as `DataChannel::maxMessageSize()` and
  `PeerConnection::remoteMaxMessageSize()` and throws if you exceed it **(unsure of the exact exception type)**.
- **Congestion control.** SCTP implements TCP-like congestion control for the whole association, not per channel. If
  your send rate exceeds what the path can carry, SCTP queues data in its send buffer instead of dropping it
  (even on partially reliable channels the *queued* data waits). Symptom: latency grows without bound while the
  program "sends" fine. Remedy: **watch the send buffer**: `DataChannel::bufferedAmount()` reports bytes queued but
  not yet sent, and `setBufferedAmountLowThreshold` plus `onBufferedAmountLow` give you a callback when it drains.
  For a game: if `bufferedAmount()` for your state channel is above a small threshold (a couple of packets), **skip
  sending this tick's update** instead of queueing it; a stale queued update is worse than none.
- The SCTP implementation libdatachannel uses (usrsctp) does not by default implement message interleaving of large
  messages (RFC 8260), so a big message on one channel can delay small messages on another. Another reason to keep
  messages small and to chunk bulk transfers **(unsure whether newer versions or settings change this)**.
- The send/receive buffer sizes and congestion window are tunable through a global settings call
  (`rtc::SetSctpSettings`, **unsure of the exact fields**).

### 1.7 Why browsers and native programs interoperate

Because everything above is specified by open standards, a native libdatachannel peer and a browser's
`RTCPeerConnection` implement the same protocols at every layer: they exchange SDP, run ICE against each other, accept
each other's DTLS certificate by fingerprint, and speak SCTP/DCEP. The browser's JavaScript API is just a different
front-end for the same wire protocol. The wire-level details that matter for interop:

- Both must use **DTLS 1.2** (or 1.3 as browsers adopt it) with SHA-256 fingerprints, **SCTP port 5000**, and the
  `UDP/DTLS/SCTP webrtc-datachannel` media-section type. libdatachannel emits and accepts that.
- Messages are either **binary** or **UTF-8 strings** (distinguished by the SCTP payload protocol identifier). Browsers
  send `ArrayBuffer` or `string`; use binary for games.
- The browser's `RTCPeerConnection` has more behaviours than a native library need support (media, `RTCRtpTransceiver`s,
  perfect negotiation), none of which you need for data only.

---

## 2. Connection establishment, step by step

Take two peers, **Alice** (who will make the *offer*) and **Bob** (who will *answer*), and a signalling server both can
reach. Here is the whole choreography, then each step.

```
Alice                         Signalling server                     Bob
  | create PeerConnection                                              | create PeerConnection
  | createDataChannel("control") --- triggers offer                    |
  | onLocalDescription(offer) --------------> forward ---------------> | setRemoteDescription(offer)
  |                                                                    | (library) creates answer
  | <-------------- forward <------------- onLocalDescription(answer) |
  | setRemoteDescription(answer)                                       |
  | onLocalCandidate(c) ---------------------> forward --------------> | addRemoteCandidate(c)
  | addRemoteCandidate(c') <---------------- forward <---------------- | onLocalCandidate(c')    (trickle, many)
  |<========= ICE connectivity checks (STUN packets, direct UDP, simultaneous) =========>|
  |<========= DTLS handshake over the chosen path (fingerprints verified) ============>|
  |<========= SCTP association established ============================================>|
  |<========= DCEP: DATA_CHANNEL_OPEN / ACK for each in-band channel ==================>|
  | onOpen                                                             | onDataChannel, onOpen
  |             (signalling connection is no longer needed for this pair)
```

### 2.1 Signalling

WebRTC peers must exchange some information **before** they can talk to each other: what they each support, the
credentials for ICE and the certificate fingerprint for DTLS, and the candidate addresses to try. That has a
chicken-and-egg shape (they have no connection yet), so it travels over some other channel. **WebRTC does not define
that channel**; the standard deliberately leaves it to the application. It is called **signalling**.

Signalling carries only small text messages:

1. The **session description** (SDP) from each side: an *offer* and an *answer*.
2. **ICE candidates**, as they are gathered (trickle ICE).
3. Your own application messages: "join room X", "peer P has joined", "peer P left", lobby state, a "ready" flag,
   perhaps a matchmaking ticket.

It must be reasonably reliable and ordered, and the two peers must find each other: a **WebSocket** to a small server
is the usual choice (persistent, bidirectional, works through firewalls and from browsers). Signalling is only needed
while connecting (and again when reconnecting or for a new peer joining); game traffic never touches it.

**A minimal signalling server design.** [Design choice] (all of this is yours to change):

- Transport: WebSocket (TLS in production, `wss://`). Text frames containing JSON, one message per frame.
- State: a map `roomID -> { peerID -> connection }`. Peers get server-assigned random IDs (128-bit, hex) on join; they
  never choose their own, so one peer cannot impersonate another.
- The server **routes opaque payloads**; it does not parse SDP.

Message format (all messages have a `type`):

```jsonc
// client -> server
{ "type": "join",   "room": "k7Q2xA", "token": "<auth token>", "name": "optional display name" }
{ "type": "leave" }
{ "type": "signal", "to": "<peerID>", "kind": "offer" | "answer" | "candidate",
  "sdp": "...", "mid": "0" }              // sdp holds the SDP text or the candidate line

// server -> client
{ "type": "joined", "you": "<peerID>", "peers": ["<peerID>", ...], "host": "<peerID>" }
{ "type": "peer-joined", "peer": "<peerID>" }
{ "type": "peer-left",   "peer": "<peerID>" }
{ "type": "signal", "from": "<peerID>", "kind": "...", "sdp": "...", "mid": "..." }   // the server fills "from"
{ "type": "error", "code": "room-full" | "bad-token" | "rate-limited", "message": "..." }
```

Rules the server should enforce: the `from` field is stamped by the server from the authenticated connection (never
trusted from the client); `to` must be a peer in the *same room*; limits on room size, message size (a few KiB), and
message rate per connection; idle connections are pinged and dropped. Who makes offers is decided by a rule both sides
can compute, to avoid **glare** (both sides offering at once): [Design choice] "the peer that joined **later** sends
offers to everyone already present", or in a star topology "clients offer to the host".

Because signalling is a few hundred bytes per connection, a single small process serves thousands of players.

### 2.2 SDP offer and answer

**SDP** (Session Description Protocol, RFC 8866) is a line-based text format. For WebRTC it describes, per
"media section" (`m=` line), what is to be exchanged and how to reach and authenticate it. The offer/answer exchange
(JSEP, RFC 8829, built on RFC 3264) works like this: the **offerer** states what it proposes; the **answerer** replies
with what it accepts (a subset). For a data-channel-only connection there is one media section. A typical offer from
libdatachannel looks like this (abridged; values invented):

```
v=0
o=rtc 3205432194 0 IN IP4 127.0.0.1
s=-
t=0 0
a=group:BUNDLE 0
a=msid-semantic:WMS *
a=setup:actpass
a=ice-ufrag:Zq8F
a=ice-pwd:9m2uK1xXJp0cQy3dZ5tVbRwL
a=ice-options:ice2,trickle
a=fingerprint:sha-256 4F:1A:...:C3
m=application 9 UDP/DTLS/SCTP webrtc-datachannel
c=IN IP4 0.0.0.0
a=mid:0
a=sendrecv
a=sctp-port:5000
a=max-message-size:262144
```

Line by line:

| Line | Meaning |
|---|---|
| `v=0`, `o=`, `s=-`, `t=0 0` | SDP boilerplate: version, origin (session ID and version), session name, timing. Required by the format, otherwise meaningless here. |
| `a=group:BUNDLE 0` | All media sections share one transport. With one section, trivial. |
| `a=setup:actpass` | **DTLS role** offer. `actpass` in an offer means "I can be DTLS client (active) or server (passive); you choose". The answer says `active` (answerer is the DTLS client) or `passive`. [Requirement] The DTLS handshake needs exactly one client. |
| `a=ice-ufrag` / `a=ice-pwd` | ICE username fragment and password. Every ICE STUN check carries them, so a peer only answers checks that prove the sender saw this SDP. |
| `a=ice-options:trickle` | "I accept candidates after this description" (trickle ICE, 2.4). |
| `a=fingerprint:sha-256 ...` | Hash of this peer's DTLS certificate. The DTLS handshake is accepted only if the certificate matches. **This is the link between signalling and the encrypted channel.** |
| `m=application 9 UDP/DTLS/SCTP webrtc-datachannel` | The media section: an "application" section carrying SCTP over DTLS over UDP for data channels. The `9` is a placeholder port. |
| `c=IN IP4 0.0.0.0` | Placeholder connection address; real addresses come from ICE candidates. |
| `a=mid:0` | The section's identifier ("media id"); candidates refer to it. |
| `a=sctp-port:5000` | The SCTP port inside DTLS (virtual; no OS port). |
| `a=max-message-size:262144` | The largest message this side accepts (section 1.6). |

Candidates may also appear inside the SDP as `a=candidate:` lines when they were already gathered at the time
the description was created; with trickle ICE they mostly do not.

The answer has the same shape with `a=setup:active` (typically) and its own `ice-ufrag`, `ice-pwd` and
`fingerprint`.

### 2.3 ICE candidates

An **ICE candidate** is one transport address a peer might be reachable on. A candidate line:

```
candidate:2 1 UDP 1686052607 203.0.113.9 54400 typ srflx raddr 192.168.1.20 rport 54321
          |  | |   |          |            |         |        '- related address (the base)
          |  | |   |          |            |         '- candidate type
          |  | |   |          |            '- port
          |  | |   |          '- IP address
          |  | |   '- priority
          |  | '- transport (UDP)
          |  '- component (1; RTP would use 2 as well, data channels only use 1)
          '- foundation (groups candidates that share the same origin)
```

Three types you must know:

| Type | `typ` | Where it comes from | Works when |
|---|---|---|---|
| **Host** | `host` | A local network interface address, e.g. `192.168.1.20:54321` | both peers are on the same LAN, or have public addresses |
| **Server-reflexive** | `srflx` | The public address and port the NAT assigned, as reported by a STUN server | direct hole punching works (non-symmetric NATs) |
| **Relayed** | `relay` | An address on a TURN server that forwards traffic | always (the fallback), at the cost of latency and server bandwidth |

A fourth, **peer-reflexive** (`prflx`), is discovered *during* connectivity checks (the source address of a check
differs from every known candidate); you will see it in logs but never create it. Candidate **priority** is a 32-bit
number: `(2^24 * typePref) + (2^8 * localPref) + (256 - component)`, with type preference 126 host, 110 peer-reflexive,
100 server-reflexive, 0 relayed, so direct paths are tried and preferred before relay.

`host` candidates may be hidden: browsers replace local IP addresses with random `xxxx.local` **mDNS names** to avoid
leaking the LAN address to websites. A native peer must be able to resolve `.local` names for LAN connections to a
browser peer; if it cannot, LAN pairs fail and the srflx path (through the router, needing hairpinning) or relay is used
**(libdatachannel's handling of mDNS candidates: unsure)**.

### 2.4 Trickle ICE

Gathering can take seconds (STUN round trips, TURN allocation). **Trickle ICE** (RFC 8838) sends the description
immediately and each candidate as soon as found, as a separate signalling message, so the other side can start
checking early. Without it you wait for gathering to complete, then send one description that contains all candidates
("vanilla ICE"). libdatachannel supports both: with trickle you forward every candidate from `onLocalCandidate`; without
trickle you wait for `GatheringState::Complete` and then send `localDescription()`.

Rule [Requirement]: a remote candidate can only be added after the remote description has been set. Candidates that
arrive earlier (a reordering race on signalling) must be **queued** and applied after `setRemoteDescription`. Your
signalling layer should deliver per-pair messages in order, which makes this rare, but write the queue anyway.

A candidate with an empty string signals end of candidates; libdatachannel handles gathering completion via
`onGatheringStateChange`.

### 2.5 STUN and TURN

**STUN** (Session Traversal Utilities for NAT, RFC 8489) is a tiny request/response protocol over UDP. A client
sends a *Binding Request* to a STUN server on the public Internet; the server replies with the source `ip:port` it saw:
"this is how the outside world sees you" (the server-reflexive address). That's all; a STUN server keeps no state per
client, uses almost no bandwidth, and is free to run or to use (public ones exist; for a shipped game run your own, since
a public server can vanish). STUN messages are also what ICE uses for its **connectivity checks** between peers.

**TURN** (Traversal Using Relays around NAT, RFC 8656) is a relay. The client asks a TURN server to **allocate** a relay
address on the server; the client then sends data to the server (wrapped), and the server forwards it from the relay
address to the peer, and vice versa. Both peers only make outbound connections, so it works through any NAT that
allows outbound UDP, and (TURN over TCP/TLS on port 443) through UDP-blocking firewalls. A TURN allocation must
be **refreshed** periodically (default lifetime 10 minutes) and requires authentication.

When is TURN required? When no direct pair works: **symmetric NAT on both sides, or symmetric versus port-restricted**,
many CGNAT and mobile combinations, corporate/university networks that block UDP or peer traffic. Widely cited figures
are that a low double-digit percentage of connections need a relay (this varies a lot by audience; measure yours).
You cannot know in advance, so a shipped P2P game **must** offer TURN or accept a double-digit failure rate.

**TURN credentials.** TURN servers use the long-term credential mechanism (a username and password in every
request), because an open relay would let anyone move arbitrary traffic through your server. A static password
shipped in the game is extractable and abusable. [Design choice, widely used] Use **time-limited credentials**
(coturn's "TURN REST API" or `use-auth-secret` mode): the TURN server and your backend share a secret. Your backend
hands each authenticated player a username `"<expiry unix time>:<userid>"` and a password `base64(HMAC-SHA1(secret,
username))`; the TURN server can verify these without a database and rejects them once expired. Hand them out over the
(authenticated) signalling connection, with an expiry of hours, and never put the shared secret in the game.

**Cost.** Relayed traffic passes through your server in both directions, so you pay (bandwidth) roughly twice the
traffic of each relayed pair. A fighting-game stream is small (kilobytes per second per player), so TURN for a few
percent of connections is cheap; a state-heavy game could be significant. coturn is the standard open-source
implementation; commercial TURN services exist. Limit allocations per user and bandwidth per allocation.

### 2.6 ICE connectivity checks and nomination

Once each side has the other's candidates, ICE (RFC 8445) forms **candidate pairs** (every local candidate with every
remote candidate of the same IP family), sorts them by combined priority, and sends **STUN Binding Requests** on each
pair, in order, at a fixed pacing (about 50 ms per check, to avoid flooding NATs). Each request carries the
credentials from the SDP (`ice-ufrag` and `ice-pwd`); the receiver answers with a Binding Response. A pair whose
request got a response (and whose peer's request reached us too) is **valid**.

Both peers send checks at about the same time, which is what punches holes through NATs in both directions.

One peer is the **controlling** agent (conventionally the offerer) and the other **controlled**; a random
**tie-breaker** number resolves conflicts if both claim the same role. The controlling agent **nominates** a valid pair
by sending a check with the `USE-CANDIDATE` attribute. After nomination, both use that pair for all data, and keep
it alive with periodic checks ("consent freshness", RFC 7675: if checks fail for about 30 seconds the connection is
declared dead). Pairs are nominated by quality, not first-come: the first valid pair may be relayed, and a later direct pair may replace it
(libdatachannel/libjuice does this selection; you can read the final choice with
`PeerConnection::getSelectedCandidatePair`, **unsure of exact signature**, and use it to display "relayed" in the UI).

### 2.7 DTLS handshake and fingerprints

When ICE gets a working pair, DTLS starts over it. The peer with role `active` (from `a=setup`) is the DTLS client and
sends ClientHello; the other responds as server. Each presents its self-signed certificate; each side hashes the
received certificate and compares with the `a=fingerprint` value from the other's SDP. **Match: continue; mismatch:
abort** (this is exactly what detects an attacker sitting between the peers, provided the SDP itself arrived
intact). Keys derived here encrypt everything after. Failure modes: a fingerprint mismatch (SDP from a different
session, or a tampered one), version/cipher mismatch, or UDP packets blocked after ICE succeeded.

[Requirement] Each `PeerConnection` generates a fresh certificate by default. Cost: a few milliseconds of key
generation (ECDSA) at construction. You can supply a persistent PEM certificate through the configuration; there
is rarely a reason to.

### 2.8 SCTP association and data channel negotiation

After DTLS, the SCTP association is set up inside it (four-way handshake: INIT, INIT-ACK, COOKIE-ECHO, COOKIE-ACK),
using SCTP port 5000 on both sides. Then channels.

Each data channel occupies one SCTP **stream ID** (0 to 65534). Two ways to create channels:

1. **In-band negotiation (DCEP, RFC 8832) [default].** One peer calls `createDataChannel("label", init)`. When the
   association is up, the library sends a **DATA_CHANNEL_OPEN** message on a chosen stream, carrying the label,
   protocol string, channel type (reliable/partial, ordered/unordered) and reliability parameter. The other peer
   creates its channel object and `onDataChannel` fires there; it replies **DATA_CHANNEL_ACK**. Stream IDs are
   allocated by role to avoid collisions: the DTLS client uses even IDs, the DTLS server odd ones. The label need not be
   unique, but you should make it a stable identifier you can switch on, such as `"control"` and `"state"`.
2. **Pre-negotiated ("negotiated: true").** Both peers agree out of band (your game's code) on the stream **ID** and
   options, and both call `createDataChannel` with the same `negotiated = true` and `id`. No DCEP messages are sent; both
   sides simply start using the stream once the association is up. Advantages: no `onDataChannel` callback logic,
   channels symmetric in code, no round trip. Disadvantage: nothing checks that both sides configured them identically;
   a mismatch (e.g. one side reliable, one not) silently misbehaves. [Design choice] I recommend negotiated channels
   for a game: a fixed list `{ id 0: "control" reliable, id 1: "state" unreliable }` defined in one shared header.

An **empty** message is permitted, with its own payload protocol identifiers (56/57), and strings use 51, binary 53
(52 and 54 were the deprecated fragmentary forms).

### 2.9 Connection states, and what each transition means

libdatachannel's `PeerConnection::State` (values as I remember them):

| State | Meaning | What to do |
|---|---|---|
| `New` | Constructed; nothing started. | - |
| `Connecting` | ICE or DTLS or SCTP in progress (starts at the first `setLocalDescription` or equivalent). | Show "connecting"; start a timeout (e.g. 15 to 30 seconds), because the library may sit in this state a long time when no pair works. |
| `Connected` | ICE selected a pair, DTLS completed, SCTP association up. Data channels can open. | Hold your "player joined" until the channel `onOpen`, not this. |
| `Disconnected` | ICE lost connectivity (consent checks failing, network change). **May recover** if the path returns. | Treat as a stall; start a grace timer (a few seconds), then give up. |
| `Failed` | ICE or DTLS failed (no pair worked; handshake failed). **Terminal.** | Report; offer retry, possibly with TURN forced; create a *new* `PeerConnection`. |
| `Closed` | `close()` was called or the remote closed. Terminal. | Release objects. |

There are separate state machines: `GatheringState` (`New`, `InProgress`, `Complete`), `SignalingState` (the
offer/answer state), and the per-channel `onOpen` / `onClosed`. The two you must act on are connection state and
channel open/closed. Note: `Connected` does not mean your channels are open; and `Failed`/`Closed` arrives
asynchronously, from a library thread.

### 2.10 ICE restarts and reconnection

If a player's network changes (Wi-Fi to cellular, DHCP renewal) the selected pair may die. WebRTC's remedy is an
**ICE restart**: the offerer sends a new offer with fresh `ice-ufrag`/`ice-pwd`, ICE reruns on the same DTLS/SCTP
session (so channels survive), and pairs are renegotiated. Browsers implement it (`restartIce()`).

**libdatachannel, to my knowledge, does not support ICE restart on an existing `PeerConnection` (unsure; verify against
the current release).** The practical approach, which also works across browser and native peers: on
`Disconnected`/`Failed`, **close that `PeerConnection` and create a new one**, running the whole offer/answer exchange
again, then **resynchronise at the game level** (the new channels start empty). Section 5.9 describes how to make
a game survive that: sequence numbers, a "resume" handshake with the last acknowledged tick, and a full-state resend.

---

## 3. The libdatachannel objects, one by one

All of libdatachannel's C++ API is in namespace `rtc` and reachable through the umbrella header `<rtc/rtc.hpp>`. (There
is also a plain C API in `<rtc/rtc.h>`, discussed in [section 4.4](#44-exceptions-and-a-no-exceptions-build).) It
builds with CMake or vcpkg (`libdatachannel`); under the hood it uses **libjuice** (ICE, STUN and TURN client),
**usrsctp** (SCTP), and a TLS library (OpenSSL by default; GnuTLS or mbedTLS optionally), plus plog for logging,
**(unsure whether these are still the exact choices)**. It is licensed MPL-2.0 (**unsure; check**), which is
file-level copyleft and compatible with a statically linked closed-source game as long as you publish changes to
its own files.

Each object below gets the same six headings. Order here is the order you create things.

### 3.1 Logging: `rtc::InitLogger`

**What it is.** The library logs its internals (candidate gathering, ICE state, DTLS and SCTP events, errors) through
an internal logging library. By default it logs nothing useful; `InitLogger` turns it on and sets the level. Because
WebRTC failures are mostly silent ("it never connected"), this is the single most useful debugging tool, so it comes
first.

**How it's created / acquired.** A free function, not an object:

```cpp
rtc::InitLogger( rtc::LogLevel::Debug );                               // to stderr
rtc::InitLogger( rtc::LogLevel::Info, []( rtc::LogLevel level, std::string message ) {
  // Called from any thread. Forward to your own logger; do not block.
} );
```

`rtc::LogLevel` values: `None`, `Fatal`, `Error`, `Warning`, `Info`, `Debug`, `Verbose` (increasing detail). The second
parameter is an optional callback `void( LogLevel, std::string )` **(unsure whether the message is `std::string` or
`std::string_view` in your version)**. It does not fail. Typical values: `Warning` in shipping builds, `Debug` while
developing connection problems, `Verbose` to see every packet-level event (very noisy).

**How it's used.** Call once, early, before creating any `PeerConnection`. Calling it again changes the level
and callback.

**What it depends on.** Nothing. If you pass a callback, the callback (and anything it captures) must outlive every
library thread that might log, which in practice means until after `rtc::Cleanup()`.

**How it's debugged.** It *is* the debugging aid. Things to look for at `Debug` level: "Gathering state: complete",
each local candidate, "ICE state: connected/failed", "DTLS handshake failed", "SCTP connected". A log with candidates
but no "connected" means checks failed (firewall, NAT, wrong candidates forwarded). No candidates at all means
gathering failed (no network, bad ICE server URL). The same logging can also be forwarded into Skye's own logging via
the callback.

**How it's cleaned up.** Nothing to release. If the callback captures game objects, flush the library first
(`rtc::Cleanup()`) and then destroy them. A callback invoked after the object it logs to is destroyed is a classic
shutdown crash.

### 3.2 `rtc::Configuration` and `rtc::IceServer`

**What it is.** `rtc::Configuration` is a plain struct of settings passed to a `PeerConnection` constructor (the
equivalent of the browser's `RTCConfiguration`). The most important member is the list of ICE servers: the STUN and
TURN servers the peer uses to find and relay addresses. `rtc::IceServer` describes one such server.

**How it's created / acquired.** Both are value types you construct on the stack:

```cpp
rtc::Configuration config;

// Server given as a URL (throws std::invalid_argument if the string cannot be parsed).
config.iceServers.emplace_back( "stun:stun.example.com:3478" );
// TURN as a URL with credentials embedded: "turn:user:password@host:port?transport=udp".
config.iceServers.emplace_back( "turn:1700000000:alice:Zm9vYmFy@turn.example.com:3478?transport=udp" );

// Or field by field (the constructor taking host, port, username, password, relay type; unsure of the exact form).
config.iceServers.emplace_back( "turn.example.com", 443, "1700000000:alice", "Zm9vYmFy",
                                rtc::IceServer::RelayType::TurnTls );
```

Fields of `Configuration` that matter (**names from memory; check `rtc/configuration.hpp`**):

| Member | Meaning | Typical |
|---|---|---|
| `iceServers` | `std::vector<IceServer>`; each is STUN or TURN | one STUN, one TURN |
| `iceTransportPolicy` | `All` (default) or `Relay` (only relayed candidates; forces TURN, hides your IP, useful for testing the relay path) | `All` |
| `portRangeBegin`, `portRangeEnd` | local UDP port range ICE may bind; default is 1024-65535 | narrow it only if a firewall needs a fixed range, e.g. 50000-50100 |
| `mtu` | `std::optional<size_t>`, the MTU to assume (section 1.6) | leave unset; lower (e.g. 1200) if connections work but big packets vanish |
| `maxMessageSize` | `std::optional<size_t>`, the largest message we accept; advertised in SDP | leave unset, or e.g. 65536 |
| `enableIceTcp` | also gather TCP candidates | `false` for games |
| `enableIceUdpMux` | multiplex all connections on one UDP port (server-side convenience) | `false` on clients |
| `bindAddress` | bind to one local address | unset |
| `disableAutoNegotiation` | stop the library creating offers/answers by itself (section 3.4) | `false`; `true` if you want manual control |
| `disableFingerprintVerification` | skip certificate fingerprint check | **never** set in production |
| `certificateType`, `certificatePemFile`, `keyPemFile` | certificate algorithm or a persistent certificate | defaults |
| `proxyServer` | HTTP or SOCKS5 proxy for TURN/TCP | unset |

`IceServer` has `hostname`, `port`, `type` (`Stun` or `Turn`), `username`, `password` and `relayType`
(`TurnUdp`, `TurnTcp`, `TurnTls`). **Failure handling:** a malformed URL throws `std::invalid_argument` from the
constructor. A server that is unreachable does **not** fail at construction: it just contributes no candidates (and
shows in the logs).

**How it's used.** Build it, pass it by value or const reference to `PeerConnection`'s constructor (it is copied), and
you are done; changing a `Configuration` afterwards does not affect an existing connection. In a game you build it once
from your settings and credentials fetched from your backend (section 9), then reuse it for every peer.

**What it depends on.** Nothing at the C++ level. Operationally it depends on the servers named in it being reachable
and, for TURN, on valid, non-expired credentials. Use IP addresses or well-resolved hostnames; hostname resolution
happens inside the library at gathering time.

**How it's debugged.** Log at `Debug`: each ICE server resolution and each gathered candidate type is printed. No `srflx`
candidate means the STUN server was unreachable or blocked; no `relay` candidate means TURN allocation failed
(wrong credentials, expired credentials, wrong transport, TURN port blocked). To prove TURN works, set
`iceTransportPolicy = rtc::TransportPolicy::Relay` **(enum name unsure)** and confirm the connection still comes up
with only relay candidates.

**How it's cleaned up.** It is a value; nothing to do. Do not keep credentials in it longer than needed
(section 9).

### 3.3 STUN and TURN servers (as an object you depend on)

**What it is.** Not C++ objects but external services your peers use: a STUN server (section 2.5) and optionally a TURN
relay. They exist because a peer behind a NAT cannot know its public address by itself, and some NAT pairings cannot be
traversed at all.

**How it's created / acquired.** You run or rent them.

- STUN: any public server works for development (the `stun.l.google.com:19302` server is widely used, **but it is not a
  service you are entitled to depend on for a shipped game**). For production run **coturn**, which is both a STUN and TURN
  server.
- TURN with coturn (typical `turnserver.conf`, **check against the coturn docs; names from memory**):

```
listening-port=3478
tls-listening-port=5349        # TURN over TLS; also consider 443 for firewall traversal
fingerprint
use-auth-secret
static-auth-secret=<long random secret, shared only with your backend>
realm=turn.example.com
total-quota=100
max-bps=500000                 # per-allocation bandwidth cap
no-multicast-peers
denied-peer-ip=10.0.0.0-10.255.255.255   # do not relay into your private networks
denied-peer-ip=192.168.0.0-192.168.255.255
denied-peer-ip=172.16.0.0-172.31.255.255
cert=/etc/ssl/turn.pem
pkey=/etc/ssl/turn.key
```

- Credentials: generated by your backend as described in section 2.5 and passed in `IceServer`.

**How it's used.** Entirely inside the library: libjuice sends the STUN Binding Requests and TURN Allocate requests when you
set a description. You do nothing per frame.

**What it depends on.** Network reachability on UDP 3478 (STUN/TURN), TCP/TLS 5349 or 443 (TURN over TLS), and the
relay port range (coturn's `min-port`/`max-port`, default 49152-65535 UDP) being open on the TURN host.

**How it's debugged.** Test the server independently of your game: from a browser use the "Trickle ICE" sample page
(search for it: it lists the candidates a given STUN/TURN URL yields), or with command line tools (`turnutils_uclient`
from coturn, `stunclient`). In the game's log look for `typ relay` candidates. Common failures: wrong realm or secret
(authentication error 401 in the logs); credentials expired (system clock skew between backend and TURN server: keep
both on NTP); relay port range closed by a firewall; `denied-peer-ip` too strict for your tests.

**How it's cleaned up.** TURN allocations are released when the peer connection closes (the library sends a
refresh with lifetime 0, best effort) or expire on their own after the allocation lifetime.

### 3.4 `rtc::PeerConnection`

**What it is.** The central object: **one connection to one remote peer**. It owns the ICE agent, the DTLS transport,
the SCTP association and the data channels created on it, and runs the whole state machine of section 2. It is the
C++ counterpart of the browser's `RTCPeerConnection`. A full mesh of N players has N-1 of them per player. It exists
because ICE, DTLS and SCTP together are one inseparable session with one set of keys and one selected network path.

**How it's created / acquired.** A `std::shared_ptr`, because library callbacks keep it alive:

```cpp
auto pc = std::make_shared<rtc::PeerConnection>( config );   // may throw std::exception (see section 4.4)
```

The constructor allocates the certificate and ICE agent and starts the library's worker threads on first use. It
throws if the configuration is invalid (e.g. a bad ICE server) or the library lacks a required feature
**(exact exceptions unsure)**.

**How it's used.** The sequence for every connection:

1. **Register callbacks first.** (Callbacks registered late can miss events.)
   - `pc->onStateChange( std::function<void( rtc::PeerConnection::State )> )`: section 2.9.
   - `pc->onGatheringStateChange( std::function<void( rtc::PeerConnection::GatheringState )> )`.
   - `pc->onLocalDescription( std::function<void( rtc::Description )> )`: the library has produced an offer or answer;
     send it via signalling.
   - `pc->onLocalCandidate( std::function<void( rtc::Candidate )> )`: a new local candidate; send it via signalling
     (trickle).
   - `pc->onDataChannel( std::function<void( std::shared_ptr<rtc::DataChannel> )> )`: the **remote** peer opened an
     in-band channel; you receive its object.
   - `pc->onSignalingStateChange(...)`: offer/answer progress; rarely needed.
2. **Start negotiation** (offerer): `pc->createDataChannel( ... )` (which, with the default auto-negotiation, makes
   the library generate an offer and call `onLocalDescription`), or explicitly `pc->setLocalDescription()`
   (type `Unspec` lets the library decide, defaulting to an offer if there is no remote description yet). If
   `disableAutoNegotiation` is set, you must call `setLocalDescription` yourself.
3. **Answerer**: when the offer arrives call `pc->setRemoteDescription( rtc::Description( sdp, "offer" ) )`; the
   library then generates an answer automatically and calls `onLocalDescription` with type `answer`
   (in older releases you had to call `setLocalDescription()` yourself; **unsure which versions**).
4. **Offerer**: when the answer arrives call `pc->setRemoteDescription( rtc::Description( sdp, "answer" ) )`.
5. **Both**: for each remote candidate arriving, `pc->addRemoteCandidate( rtc::Candidate( line, mid ) )`
   (only after the remote description is set).
6. Wait for channel `onOpen`. After that the signalling connection is free.

Useful queries: `pc->state()`, `pc->gatheringState()`, `pc->localDescription()` and `pc->remoteDescription()` (both
`std::optional<rtc::Description>`), `pc->remoteAddress()` (the selected remote address as a string, `std::optional`),
`pc->getSelectedCandidatePair( rtc::Candidate * local, rtc::Candidate * remote )` returning `bool`
**(unsure of the signature)**, `pc->remoteMaxMessageSize()`, `pc->maxDataChannelId()`.

**Glare and roles.** If both peers call `createDataChannel` at once, both generate offers. Avoid it by rule (section
2.1): only one side creates channels (or negotiates), the other only answers. With negotiated channels both sides call
`createDataChannel`; with auto-negotiation on, that triggers an offer from both sides. Set
`disableAutoNegotiation = true` and have only the designated offerer call `setLocalDescription()` after creating its
channels **(unsure whether this combination behaves exactly this way in your version: test it)**.

**What it depends on.** The `Configuration` copy it holds. A running signalling path while negotiating. It must be
alive for its channels to work. Its callbacks capture whatever you capture; those objects must outlive the connection
**including callbacks in flight on other threads** (see cleanup).

**How it's debugged.** (1) Log every `State` and `GatheringState` change with a timestamp. (2) Dump the SDP you send and
receive (never log TURN passwords). (3) `pc->localDescription()->generateSdp()` shows exactly what you offered.
(4) For connection failure analyse in this order: did gathering produce candidates of the expected types? Were the
remote candidates added (and after the remote description)? Did state reach `Connecting`? If it stalls there, checks are
failing: compare the two peers' candidate lists and test with TURN forced. If it goes `Failed` immediately after
`Connecting`, suspect DTLS: fingerprint mismatch, or the SDP was modified in transit. (5) When one peer is a browser open
`chrome://webrtc-internals` (section 8).

**How it's cleaned up.** `pc->close()` closes the transport and its channels and leads to `State::Closed`; it blocks for
internal teardown, so **do not call it from inside one of the connection's own callbacks** (deadlock; marshal it to the
game thread and close there). Then `pc.reset()`. Destroying the last `shared_ptr` also closes it. Order: close
channels (optional), `close()` the connection, clear your callbacks (`pc->onStateChange( nullptr )` and so on) to drop
captured references, destroy the connection, *then* destroy whatever the callbacks referenced. A callback may still be
running on a library thread while you call `close()`; closing waits for it, but a callback that was already
dequeued-and-running when you destroy *your own state* is not covered, hence the rule: callbacks must only touch
objects that outlive the connection, ideally a single heap-allocated shared state (section 4.2). At process exit,
call `rtc::Cleanup()` (section 3.9).

### 3.5 `rtc::Description`

**What it is.** A parsed SDP session description (section 2.2) with a type. It exists so you can pass descriptions
between the library and your signalling layer without parsing SDP yourself.

**How it's created / acquired.** Two ways. The library creates them and hands them to `onLocalDescription`. You create
one from text that arrived over signalling:

```cpp
rtc::Description remote( sdpString, "offer" );   // type as a string: "offer", "answer", "pranswer", "rollback"
// or: rtc::Description remote( sdpString, rtc::Description::Type::Offer );
```

Types: `rtc::Description::Type::{ Unspec, Offer, Answer, Pranswer, Rollback }`. The constructor throws
`std::invalid_argument` on malformed SDP **(unsure of the exception type)**; this is data from the network, so catch it
(section 4.4).

**How it's used.** To send: `std::string sdp = std::string( description );` (conversion operator to string; or
`description.generateSdp()`) and `description.typeString()` ("offer"/"answer"), put both in your signalling message.
To receive: construct as above and give it to `pc->setRemoteDescription( ... )`. Other members: `type()`, `mid()`,
`candidates()` / `hasCandidates()`, `iceUfrag()`, `icePwd()`, `fingerprint()`, `role()` (`Description::Role::{ ActPass,
Passive, Active }`) **(names unsure)**. A description belongs to one direction in time: a local description is final once
sent; do not re-use an old offer for a new connection (the `ice-ufrag` and fingerprint are per connection).

**What it depends on.** Nothing at runtime; it is a value. Semantically an answer depends on the offer it answers.

**How it's debugged.** Print the SDP. Check: `m=application ... UDP/DTLS/SCTP webrtc-datachannel` (a browser's older
offers use `DTLS/SCTP` with `sctpmap`, which libdatachannel also accepts **(unsure)**), `a=setup` roles complementary
(`actpass` answered by `active` or `passive`, never both `active`), non-empty `a=fingerprint`, and the same
`a=mid`. Mismatched fingerprints between what was sent and what the other side received mean something altered the
SDP (proxy, a JSON encoding bug turning `\r\n` into `\n`: libdatachannel tolerates `\n` but verify, or double
encoding).

**How it's cleaned up.** Value type; nothing.

### 3.6 `rtc::Candidate`

**What it is.** One ICE candidate (section 2.3) as a value: the line text plus the media-section ID (`mid`) it belongs
to. It exists as the unit exchanged while trickling.

**How it's created / acquired.** The library hands you them in `onLocalCandidate`. For remote ones:

```cpp
rtc::Candidate remote( candidateLine, mid );   // candidateLine e.g. "candidate:1 1 UDP 2122317823 192.168.1.20 54321 typ host"
```

The "a=candidate:" prefix is accepted or not depending on version **(unsure; strip `a=` to be safe, keep `candidate:`)**.
It may throw `std::invalid_argument` on malformed text; catch it, because it is peer-supplied.

**How it's used.** Send `std::string( candidate )` and `candidate.mid()` through signalling; on the other side
`pc->addRemoteCandidate( candidate )` once the remote description is set. Accessors: `candidate()`, `mid()`,
`type()`, `transportType()`, `address()`, `port()`, `priority()` **(accessor names from memory)**; use them
for logging and to detect `relay` candidates.

**What it depends on.** A remote description must already be set on the connection before `addRemoteCandidate`.
Queue earlier arrivals (section 2.4).

**How it's debugged.** Log each local and remote candidate with its type. Questions it answers: do both sides have
`srflx` candidates (direct punching is possible)? Is there a `relay` one (fallback is possible)? Do the `mid`s match
the SDP's? If the remote side is a browser and all its `host` candidates are `*.local` mDNS names, LAN
connections require mDNS resolution on your side. Candidates with IPv6 addresses on one side only are fine, just unused.

**How it's cleaned up.** Value type; nothing.

### 3.7 `rtc::DataChannel`, `rtc::DataChannelInit` and `rtc::Reliability`

**What it is.** One data channel (section 2.8): a labelled, bidirectional stream of **messages** over the connection, with
fixed reliability settings. Each channel is a separate SCTP stream, so a stalled reliable channel does not block an
unreliable one (apart from shared congestion control). `DataChannelInit` carries the options at creation, and
`rtc::Reliability` describes the delivery guarantee.

**How it's created / acquired.** Two sources: you create it with `pc->createDataChannel( label, init )`, or the library
gives it to you in `onDataChannel` (when the *remote* created it in-band). Both are `std::shared_ptr<rtc::DataChannel>`.

```cpp
rtc::DataChannelInit init;      // defaults: reliable, ordered, in-band negotiated

// Reliable and ordered (the default): control and lobby traffic.
auto control = pc->createDataChannel( "control" );

// Unreliable and unordered: UDP-like, for per-tick data.
rtc::DataChannelInit stateInit;
stateInit.reliability.unordered = true;
stateInit.reliability.type      = rtc::Reliability::Type::Rexmit;
stateInit.reliability.rexmit    = 0;             // zero retransmissions
auto state = pc->createDataChannel( "state", stateInit );

// Lifetime-limited instead: retransmit for up to 100 ms
// stateInit.reliability.type   = rtc::Reliability::Type::Timed;
// stateInit.reliability.rexmit = std::chrono::milliseconds( 100 );

// Pre-negotiated: both peers must make the same call with the same id.
rtc::DataChannelInit fixed;
fixed.negotiated = true;
fixed.id         = 1;                // std::optional<uint16_t>; 0..65534; must match on both sides
auto negotiated  = pc->createDataChannel( "state", fixed );
```

`rtc::Reliability` has `type` (`Reliable`, `Rexmit`, `Timed`), `unordered` (bool) and `rexmit` (a `std::variant<int,
std::chrono::milliseconds>`: a count for `Rexmit`, a duration for `Timed`) **(this is from memory and has changed
between versions: check `rtc/reliability.hpp`; older versions had the field named `unordered` and `maxRetransmits`
spelled differently)**. `DataChannelInit::protocol` is a free-form string, sent in DCEP; use it for a protocol version
tag if you want one. `createDataChannel` throws if the connection is closed or the ID is invalid or already used
**(unsure)**.

**How it's used.**

- Callbacks (set them *before* the channel can open; for channels from `onDataChannel`, set them immediately inside
  that callback):
  - `ch->onOpen( std::function<void()> )`: ready to send. [Requirement] Do not send before this.
  - `ch->onClosed( std::function<void()> )`.
  - `ch->onError( std::function<void( std::string )> )`.
  - `ch->onMessage( std::function<void( std::variant<rtc::binary, std::string> )> )`, or the two-callback overload
    `ch->onMessage( std::function<void( rtc::binary )> binaryCb, std::function<void( std::string )> stringCb )`.
    `rtc::binary` is `std::vector<std::byte>`. Messages that arrive before you set `onMessage` are buffered by the
    library and delivered when you set it **(unsure)**; do not rely on that, set it first.
  - `ch->onBufferedAmountLow( std::function<void()> )` with `ch->setBufferedAmountLowThreshold( size_t )`.
- Sending: `ch->send( rtc::binary )`, `ch->send( std::string )`, `ch->send( const std::byte * data, size_t size )`, or
  `ch->send( rtc::message_variant )`. **Message boundaries are preserved.** In some versions `send` returns `bool`
  (false = could not queue) and in others `void`; it **throws `std::runtime_error` if the channel is closed or the
  message exceeds `maxMessageSize()`** **(unsure; assume it can throw and wrap it, section 4.4)**.
- Queries: `label()`, `protocol()`, `id()` (`std::optional<uint16_t>`), `isOpen()`, `isClosed()`,
  `maxMessageSize()`, `bufferedAmount()`, `reliability()`.

**What it depends on.** Its `PeerConnection` being alive and `Connected`: the channel object holds a weak link to the
connection, and closes when the connection does. The channel must be **kept alive by you** (store the `shared_ptr`):
if the last reference is dropped the channel can be closed or destroyed even though the remote peer has it. Callbacks
capture what you give them.

**How it's debugged.** Log `onOpen`, `onClosed`, `onError`, plus a counter of bytes and messages in and out per channel,
shown in a debug overlay. Failures: *channel never opens* (the connection never reached `Connected`; or mismatched
negotiated IDs: one side `negotiated`, the other not; or the label created after connection on a peer that never signals
the other side); *messages missing on the unreliable channel* (loss is expected; measure the loss rate, section 10);
*send throws* (closed, or oversized); *latency grows* (`bufferedAmount()` rising: you send more than the path can carry).
In `chrome://webrtc-internals`, the **dataChannel** graph and "bytesSent/bytesReceived/messagesSent" for each channel
confirm what the browser side sees.

**How it's cleaned up.** `ch->close()` (sends the SCTP stream reset; the remote sees `onClosed`) then drop the
`shared_ptr`. Closing the `PeerConnection` closes all of its channels. After `close()` callbacks may still fire once
(`onClosed`); clear message callbacks first (`ch->onMessage( nullptr )` is **not guaranteed to be accepted by every
version: unsure**; the robust way is a shared state flag, section 4.2).

### 3.8 The signalling channel: `rtc::WebSocket` and `rtc::WebSocketServer`

**What it is.** libdatachannel includes a small WebSocket client (`rtc::WebSocket`) and server
(`rtc::WebSocketServer`), mainly so its examples can talk to a signalling server. You may use them or any other
WebSocket library, or even plain HTTP polling: **the choice is yours** (section 2.1). They are only compiled in
when the library was built with WebSocket support (the `NO_WEBSOCKET` CMake option is off, **unsure of the exact option
name**), and `rtc::WebSocketServer` appeared in later releases than the client **(unsure which)**.

**How it's created / acquired.**

```cpp
rtc::WebSocket::Configuration wsConfig;
wsConfig.disableTlsVerification = false;            // keep verification on
wsConfig.pingInterval           = std::chrono::seconds( 15 );  // keep NATs and proxies from dropping the socket (name unsure)
wsConfig.connectionTimeout      = std::chrono::seconds( 10 );  // (name unsure)
auto ws = std::make_shared<rtc::WebSocket>( wsConfig );
ws->open( "wss://signal.example.com/room" );        // asynchronous; returns immediately
```

Server option (only if you want a C++ signalling server; **verify it exists in your version**):

```cpp
rtc::WebSocketServer::Configuration serverConfig;
serverConfig.port                = 8000;
serverConfig.enableTls           = false;           // put it behind a TLS-terminating reverse proxy instead
rtc::WebSocketServer server( serverConfig );
server.onClient( []( std::shared_ptr<rtc::WebSocket> client ) {
  client->onOpen( [] { /* ... */ } );
  client->onMessage( []( std::variant<rtc::binary, std::string> message ) { /* route */ } );
  client->onClosed( [] { /* remove from room */ } );
  // Keep `client` alive: store it, or the connection closes when the last reference goes.
} );
```

A production signalling server is more likely a small program in a language and framework with mature WebSocket and
authentication support; the protocol in section 2.1 is language independent.

**How it's used.** Register `onOpen`, `onMessage`, `onClosed`, `onError` **before** `open()`, then `send( std::string )`
for text. Messages are `std::variant<rtc::binary, std::string>`; the signalling protocol above uses strings, so check
`std::holds_alternative<std::string>`. Parse JSON (the library's examples use `nlohmann::json`; any parser works).
Messages arrive on library threads: queue them for the game thread (section 4.2) exactly like data channel traffic;
the signalling layer must never call into game state directly. Methods: `isOpen()`, `close()`, `forceClose()`.

**What it depends on.** The signalling server being reachable and, for `wss://`, the TLS library (the same one the
library uses) being able to validate its certificate: system CA certificates or a bundle you configure
(`caCertificatePemFile`, **name unsure**). Needs to outlive all signalling for every connection that is still
negotiating.

**How it's debugged.** Test the server with any WebSocket client first (browser devtools, `websocat`). At `Debug`
level the library logs the connection and handshake. Common failures: TLS validation fails on a self-signed development
certificate (use `ws://` on localhost for development, or disable verification for dev builds only); proxy or corporate
firewall kills idle connections (ping interval); `open()` never completes (DNS, port), which the connection timeout
turns into `onError`; messages dropped because the server enforces a size limit lower than a long SDP (keep to a few KiB).

**How it's cleaned up.** `ws->close()`; wait for `onClosed` or drop the shared pointer; clear callbacks that
captured game state. Order: close signalling *after* every peer connection that still needs it has finished negotiating
(you may keep it open for reconnection and for later joiners), and before `rtc::Cleanup()`.

### 3.9 Global cleanup: `rtc::Cleanup`

**What it is.** The library keeps process-global state: the worker thread pool, the ICE and SCTP library
initialisation, the logger. `rtc::Cleanup()` tears it down so that the process can exit without threads still running
(and so that leak checkers and sanitizers see a clean shutdown). `rtc::Preload()` is its counterpart: it initialises
the global state early to avoid a hitch on first use **(unsure if it exists in your version)**.

**How it's created / acquired.** Free functions:

```cpp
rtc::Preload();                          // optional: pay the start-up cost at load time instead of first connection
// ... game runs ...
std::shared_future<void> done = rtc::Cleanup();   // returns a future in recent versions; void in older (unsure)
done.wait();                             // wait if you have it; block until threads have been joined
```

**How it's used.** Call once, at program exit, after **all** `PeerConnection`, `DataChannel` and `WebSocket` objects have been
destroyed (it waits for them to be destroyed, so calling it with live objects can block forever: this is a
common hang at shutdown). If your program may be restarted in-process (a hot reload in a test), it can be called
repeatedly, each cycle re-initialising on next use.

**What it depends on.** Every library object you created being released: stored `shared_ptr`s in your game, in
callbacks' captures, in queues. A `shared_ptr<PeerConnection>` captured by one of its own callbacks is a **reference
cycle** that keeps the connection alive forever and makes `Cleanup()` hang; capture a `weak_ptr` instead.

**How it's debugged.** If it hangs, find which objects are still alive: log a counter of live connections in your own
wrapper's constructor and destructor. In a debugger, look at what the main thread is waiting on and which library
threads exist. With sanitizers, expect reports about unjoined threads if you skip it.

**How it's cleaned up.** It *is* the cleanup. After it returns, do not touch any `rtc` object, and do not set up logging
callbacks that reference destroyed state.

### 3.10 Putting it together: a complete connection sketch

The sketch below is deliberately plain: a `Peer` wraps one `PeerConnection`, hands everything the callbacks produce to
a thread-safe sink, and exposes thread-safe calls to the game thread. Nothing in a callback touches game state. It is
**not compiled** (libdatachannel is not available here) and, for readability, uses exceptions. Section 4 shows how to
confine them.

```cpp
// P2PPeer.cpp: built WITH exceptions; the only file that includes <rtc/rtc.hpp> (see section 4.4).
#include "net/EventQueue.hpp"  // the EventQueue of section 4.2
#include <rtc/rtc.hpp>

#include <atomic>
#include <memory>
#include <string>

namespace net {

/// Everything callbacks need lives here, behind a shared_ptr that callbacks capture by value. It outlives the Peer if
/// a callback is still running while the Peer is destroyed, so callbacks never touch a dangling Peer.
struct PeerShared {
  EventQueue &      queue;
  uint32_t          peerID;
  std::atomic<bool> alive{ true };  // callbacks check this and do nothing once the Peer has been closed
};

class Peer {
private:
  std::shared_ptr<PeerShared>             shared_;
  std::shared_ptr<rtc::PeerConnection>    pc_;
  std::shared_ptr<rtc::DataChannel>       control_; // reliable, ordered
  std::shared_ptr<rtc::DataChannel>       state_;   // unreliable, unordered
  std::function<void( std::string )>      sendSignal_; // forwards JSON strings to the signalling socket (thread-safe)

public:
  /// `isOfferer` decides who creates the channels; see the glare discussion in section 3.4.
  Peer( EventQueue & queue, uint32_t peerID, const rtc::Configuration & config, bool isOfferer,
        std::function<void( std::string )> sendSignal )
    : shared_{ std::make_shared<PeerShared>( queue, peerID ) }
    , pc_{ std::make_shared<rtc::PeerConnection>( config ) }
    , sendSignal_{ std::move( sendSignal ) } {
    // Callbacks capture `shared` (a shared_ptr copy) and a weak_ptr to pc; never `this`, never the game.
    auto shared = shared_;

    pc_->onStateChange( [shared]( rtc::PeerConnection::State state ) {
      if ( !shared->alive ) return;
      using S = rtc::PeerConnection::State;
      if ( state == S::Failed || state == S::Closed || state == S::Disconnected )
        shared->queue.Push( NetworkEvent{ .kind = NetworkEvent::Kind::PeerDisconnected, .peerID = shared->peerID } );
    } );

    pc_->onGatheringStateChange( []( rtc::PeerConnection::GatheringState ) { /* log if desired */ } );

    pc_->onLocalDescription( [send = sendSignal_, id = peerID]( rtc::Description description ) {
      // JSON building elided: { "type":"signal", "to":id, "kind":description.typeString(), "sdp":std::string(description) }
    } );

    pc_->onLocalCandidate( [send = sendSignal_, id = peerID]( rtc::Candidate candidate ) {
      // { "type":"signal", "to":id, "kind":"candidate", "sdp":std::string(candidate), "mid":candidate.mid() }
    } );

    pc_->onDataChannel( [shared, this]( std::shared_ptr<rtc::DataChannel> channel ) {
      // Only reached when the remote created an in-band channel (not for negotiated channels).
      // NOTE: touching `this` here is a race; real code routes this through a mutex-protected slot.
    } );

    if ( isOfferer ) {
      control_ = pc_->createDataChannel( "control" );     // starts offer generation
      rtc::DataChannelInit unreliable;
      unreliable.reliability.unordered = true;
      unreliable.reliability.type      = rtc::Reliability::Type::Rexmit;
      unreliable.reliability.rexmit    = 0;
      state_ = pc_->createDataChannel( "state", unreliable );
    }
    // Hook onOpen / onMessage on each channel here, pushing into shared->queue.
  }
};

} // namespace net
```

The incomplete parts (JSON building, the `onDataChannel` race note) are intentionally left visible: they are where
real code spends its effort. A short summary of the **data flow** is more important than the syntax:

```
library thread  --callback-->  EventQueue::Push (mutex)  -->  game thread: EventQueue::Drain (once per frame)
game thread     --Peer::Send(bytes)-->  DataChannel::send (thread-safe in the library)  --> library thread sends
```

---

## 4. Threading and exceptions

### 4.1 libdatachannel's threads

libdatachannel runs its own **worker threads**: a thread pool (`ThreadPool`) executes the connection's network I/O,
timers and, importantly, **your callbacks**. Consequences:

1. **Callbacks run on library threads, not the one that called the API.** `onStateChange`, `onLocalDescription`,
   `onLocalCandidate`, `onDataChannel`, `onOpen`, `onMessage`, `onClosed`, `onError`, `onBufferedAmountLow` and
   the `WebSocket` callbacks all do.
2. For a single object, callbacks are run **one at a time** (they are serialised per object through an internal
   processor/queue), but possibly on *different* threads on successive calls, and callbacks of *different*
   objects run in parallel **(per-object serialisation: from memory, verify)**. So two connections' `onMessage`
   can run simultaneously.
3. **Do not block in a callback**: it holds a worker thread, stalls that object's later callbacks, and with a small
   pool can stall every connection. Keep callbacks to "copy data, push to a queue, return".
4. **Do not call `close()` or destroy a `PeerConnection` from inside its own callback** (deadlock risk, section 3.4).
5. Calling the library's API (`send`, `createDataChannel`, `setRemoteDescription`, ...) from your own thread is
   supported: the public methods are internally synchronised **(my recollection; the documentation says the API is
   thread-safe)**. Calling the API *from inside a callback* is also generally fine except for the close/destroy rule.

### 4.2 Marshalling to the game thread

Skye is **single-threaded by design**: the `EventSystem`, entity registry and components have no locks, and
`App::Iterate` is the one place game state changes. The rule is therefore absolute:

> **Callbacks never touch game state.** They copy what they were given into a thread-safe queue. The game thread drains
> the queue once per frame, at a known point, and only then does anything with the data.

A mutex-protected vector is entirely adequate: the lock is held for a push or a swap, never while processing, contention
is negligible at game message rates (thousands per second), and it is trivially correct. A lock-free single-consumer
queue (an MPSC queue) saves microseconds and costs complexity and subtle bugs; do not reach for it until a profile asks.
Design points in the sketch below: events own their bytes (the library's buffer is only valid inside the callback);
the queue is **bounded** (a flood from a hostile peer must not exhaust memory; overflow is counted and dropped, and your
protocol must tolerate drops: unreliable traffic does anyway, and a dropped reliable message should instead close the
connection); and `Drain` swaps the whole vector, so the lock is held for O(1) and the game thread processes without
holding it.

```cpp
namespace net { // syntax-checked with MSVC; not run

/// A message received from a peer, copied out of the library's buffer so it can outlive the callback.
struct InboundMessage {
  uint32_t             peerID{};
  uint8_t              channel{}; ///< Which logical channel it arrived on.
  std::vector<std::byte> bytes{};
};

/// A state change or message handed from a network thread to the game thread.
struct NetworkEvent {
  enum class Kind : uint8_t { PeerConnected, PeerDisconnected, Message };

  Kind           kind{};
  uint32_t       peerID{};
  InboundMessage message{}; ///< Only used for Kind::Message.
};

/// Many producers (library threads), one consumer (the game thread). A mutex is plenty: the lock is held only for a
/// push or a swap, never while the game processes anything.
class EventQueue {
private:
  std::mutex               mutex_{};
  std::vector<NetworkEvent> pending_{};
  size_t                   maxPending_{ 4096 };
  uint64_t                 dropped_{ 0 };

public:
  explicit EventQueue() = default;

  EventQueue( const EventQueue & )             = delete;
  EventQueue & operator=( const EventQueue & ) = delete;

  /// Called from any thread. Returns false (and counts a drop) if the queue is full.
  bool Push( NetworkEvent event ) {
    const std::lock_guard lock{ mutex_ };
    if ( pending_.size() >= maxPending_ ) {
      ++dropped_;
      return false;
    }
    pending_.push_back( std::move( event ) );
    return true;
  }

  /// Called from the game thread once per frame: takes everything queued so far, leaving the queue empty.
  /// `out` should be a reused vector so steady-state frames do not allocate.
  void Drain( std::vector<NetworkEvent> & out ) {
    out.clear();
    const std::lock_guard lock{ mutex_ };
    out.swap( pending_ );
  }

  /// How many events were dropped because the queue was full.
  [[nodiscard]] uint64_t Dropped() {
    const std::lock_guard lock{ mutex_ };
    return dropped_;
  }
};
}
```

**Sends from the game thread.** `DataChannel::send` may be called from any thread, so the game thread can call it
directly. It is cheap: it copies into the SCTP send queue and returns; the actual transmission happens on a library
thread. Two things to watch: it can **throw** or fail if the channel closed (a state change you have not yet seen
because it is waiting in your queue), so wrap it and treat failure as "peer gone"; and sending an unreliable message
while `bufferedAmount()` is high only adds latency (section 1.6): skip instead. If you ever want sends off the game
thread, push them into a second queue that a network thread drains; that is only worth it if profiling shows `send`
cost, which at game message sizes it will not.

**Shutdown safety.** A callback may be executing while the game destroys state. The pattern in the section 3.10 sketch handles it:
callbacks capture a `shared_ptr<PeerShared>` (not `this`), and `PeerShared::alive` is set to false *first* when the
game closes the peer, so a late callback becomes a no-op. The queue itself must outlive all of this, so destroy order is:
set `alive=false` on every peer, `close()` every `PeerConnection`, destroy the peers, `rtc::Cleanup()`, and only then
destroy the queue.

### 4.3 Time

A queue entry should also record **when it was received**, using Skye's clock (`AppContext::clock`, which is
thread-safe to read only if the clock implementation is; the SDL clock reads the performance counter, **verify before
calling from a callback**; otherwise stamp the entry on the game thread when draining). Remember that
`FrameTime::delta` is clamped to 250 ms: **network timing (RTT, offset, tick scheduling) must use `FrameTime::now`
differences, not accumulated `delta`s**, or a long stall makes your clock estimate drift.

### 4.4 Exceptions and a no-exceptions build

Skye builds with exceptions disabled for a future browser build (the `no-exceptions` presets), and its `util::Fail`
aborts instead of throwing in that mode. libdatachannel's **C++ API uses exceptions**: constructors and many methods
throw `std::invalid_argument` (bad URL, bad SDP, bad candidate) and `std::runtime_error` (closed channel, oversize
message, wrong state) **(exact exception types unsure, but exceptions are certain)**, and the library itself is built
with exceptions enabled and catches them at its own thread boundaries. You cannot compile a call to a function that
may throw in a `-fno-exceptions` translation unit and handle the error: there is no `try`/`catch`, and `throw`
inside inline header code is a compile error under clang `-fno-exceptions` and a warning-or-error under MSVC without
`/EHsc`. So there are three honest options:

1. **Confine libdatachannel to one translation unit (or one static library) built with exceptions**, and give the rest
   of the engine a non-throwing facade. This is what the `Peer` sketch above does. The facade's header includes nothing
   from `<rtc/rtc.hpp>` (use a pimpl), has functions that return `std::expected<T, NetError>` or `bool`, and **catches
   everything inside**:

   ```cpp
   // In the exceptions-enabled TU:
   std::expected<void, NetError> Peer::Send( ChannelKind kind, std::span<const std::byte> bytes ) noexcept {
     try {
       auto & channel = kind == ChannelKind::Control ? control_ : state_;
       if ( !channel || !channel->isOpen() ) return std::unexpected{ NetError::NotOpen };
       channel->send( bytes.data(), bytes.size() );   // may throw
       return {};
     } catch ( const std::exception & ) {
       return std::unexpected{ NetError::SendFailed };
     } catch ( ... ) {
       return std::unexpected{ NetError::Unknown };
     }
   }
   ```

   This works with the whole rest of the engine built `-fno-exceptions` **on native platforms**: mixing translation units
   with and without exceptions in one binary is fine for the major compilers as long as no exception propagates
   *through* a no-exceptions frame (it would terminate). Make every facade function `noexcept` so that rule is enforced
   by `std::terminate`, and make the catch-all inside so no exception ever escapes. On MSVC, per-target `/EHsc` vs none is
   supported, and the standard library must use consistent `_HAS_EXCEPTIONS` settings across everything that shares
   standard-library types in headers, which is an ODR hazard: pass only types owning plain data (`std::vector<std::byte>`
   crosses boundaries safely only if both sides agree on `_HAS_EXCEPTIONS`/`_ITERATOR_DEBUG_LEVEL`; prefer passing
   `std::span` and pointers across the boundary and copying on the exceptions-enabled side). **Verify this combination in
   the project's `windows-msvc-no-exceptions-*` presets early; it is the likeliest place for surprising link errors.**
2. **Use libdatachannel's C API (`<rtc/rtc.h>`)**, which is designed for FFI and does not throw: every function
   returns an `int` (a handle, a byte count, or a negative `RTC_ERR_*` code), objects are integer handles, and callbacks are
   C function pointers with a `void * userPtr`. Names, from memory **(unsure; check `rtc/rtc.h`)**:
   `rtcInitLogger`, `rtcCreatePeerConnection( const rtcConfiguration * )`, `rtcSetUserPointer`,
   `rtcSetLocalDescriptionCallback`, `rtcSetLocalCandidateCallback`, `rtcSetStateChangeCallback`,
   `rtcSetGatheringStateChangeCallback`, `rtcSetDataChannelCallback`, `rtcSetLocalDescription( pc, type )`,
   `rtcSetRemoteDescription( pc, sdp, type )`, `rtcAddRemoteCandidate( pc, cand, mid )`,
   `rtcCreateDataChannelEx( pc, label, const rtcDataChannelInit * )`, `rtcSetOpenCallback`, `rtcSetClosedCallback`,
   `rtcSetMessageCallback`, `rtcSendMessage( dc, data, size )`, `rtcClose`, `rtcDelete`, `rtcDeletePeerConnection`,
   `rtcCleanup`. The C API runs the same code (with exceptions caught inside the library), so it is a good fit for a
   no-exceptions game build **(the library still must be built with exceptions: it is a prebuilt dependency, not
   your code)**. The cost is less pleasant code and manual handle lifetime, which you hide inside the same facade.
3. **Browser builds.** An Emscripten build cannot link libdatachannel at all; it uses `datachannel-wasm` (section 6.1),
   a JavaScript-backed implementation of the same C++ API. Whether that wrapper requires exceptions on the C++ side
   **(unsure)**: the C++ API *shape* suggests it throws (e.g. for invalid arguments), so the same facade approach applies:
   the facade is the abstraction that protects the rest of the engine from this uncertainty.

Whichever you pick, **everything that parses data from the network must itself be exception-free**: the
`ByteReader` of section 5.1 reports failure by state, not by throwing, because malformed peer input is an expected
runtime condition, not a bug. `util::Fail` stays reserved for programmer errors, never for a peer's bad packet.

---

## 5. Game netcode on top

Everything so far delivers *messages* between peers. Whether the game feels good depends on what you put in them and
how each peer reacts to messages being late, lost, duplicated or reordered. This chapter is independent of
WebRTC: the same designs run over any transport, which is why section 7 puts the transport behind an interface.

The code in this chapter does not depend on libdatachannel and was syntax-checked with MSVC with and without exceptions
(not run). It is written in namespace `net` and in a style close to Skye's `STYLE.md`, with clarity first.

### 5.1 Message design and serialisation

**Principles.**

- **Never send C++ structs by memcpy.** Layout (padding), size of `long`/`bool`, and endianness differ across
  compilers, platforms and versions of your own code. Serialise field by field into a byte buffer with a specified
  layout. [Requirement for browser/native interop and for any save/replay.]
- **Specify the byte order.** Little-endian is the pragmatic choice (every target Skye cares about is little-endian);
  network byte order (big-endian) is the Internet tradition. [Design choice] Either is fine; pick one, document it,
  and write the encoder to produce it regardless of the host (the sketch below builds values byte by byte, so it is
  correct on any host).
- **Version the protocol.** Put a protocol version byte in a handshake message and in every packet header. Peers with
  different versions should refuse to play (a clear error), not misparse. Bump it whenever any message layout changes.
  Use the DCEP `protocol` string or the channel label as a second, coarse check.
- **Every message starts with a type tag**, so a reader can dispatch and *skip unknown types* from newer peers where that
  is safe.
- **Treat every field as hostile** (section 9): lengths, counts, indices, enum values. The reader below fails
  sticky on truncation and never throws, so a parser can read a whole message and check `Ok()` once.
- **Bit-pack deliberately and late.** Start with whole bytes. When bandwidth matters, quantise floats into the smallest
  integer range that is visually/mechanically indistinguishable (`Quantised` below: a position in a 1000-unit map
  at 16 bits has a resolution of about 0.015 units), send small integers as variable-length integers, and write bit
  fields with a bit-writer. Gains are real but cost debuggability: do it only on the messages that dominate your
  profile (usually the snapshot).

**A binary format sketch.** A packet on the unreliable channel:

```
offset  size  field
0       1     protocol version (u8)
1       1     message type (u8)
2       ...   type-specific body, little-endian

Input (type 2) body:
2       4     firstTick  (u32): the tick of inputs[0]
6       4     ackedRemoteTick (u32): the newest remote tick we have fully received (acknowledgement piggyback)
10      1     count (u8): number of inputs
11      4*n   inputs: buttons u16, moveX i8, moveY i8
```

Sending the last *k* ticks of input in every packet (k of about 3 to 8) means a lost packet is repaired by the next
one with no retransmission delay: this is the standard way to get reliability from an unreliable channel for
fixed-rate data, and it is why Input messages carry `firstTick`.

```cpp
namespace net { // syntax-checked with MSVC; not run

/// Why reading failed. Reading never throws, so it works with exceptions disabled.
enum class ReadError : uint8_t { Truncated, BadValue };

/// Appends little-endian values to a byte vector. Little-endian is a design choice (every machine Skye targets is
/// little-endian), but the byte order must be fixed and written down; "whatever the CPU does" is not a format.
class ByteWriter {
private:
  std::vector<std::byte> & out_;

public:
  explicit ByteWriter( std::vector<std::byte> & out ) : out_{ out } {}

  void U8( uint8_t v ) { out_.push_back( static_cast<std::byte>( v ) ); }

  void U16( uint16_t v ) {
    U8( static_cast<uint8_t>( v ) );
    U8( static_cast<uint8_t>( v >> 8 ) );
  }

  void U32( uint32_t v ) {
    U16( static_cast<uint16_t>( v ) );
    U16( static_cast<uint16_t>( v >> 16 ) );
  }

  void U64( uint64_t v ) {
    U32( static_cast<uint32_t>( v ) );
    U32( static_cast<uint32_t>( v >> 32 ) );
  }

  void I32( int32_t v ) { U32( std::bit_cast<uint32_t>( v ) ); }

  /// Floats are written as their IEEE-754 bit pattern. Fine for state sync; see the lockstep section for why you
  /// may not want floats in simulation state at all.
  void F32( float v ) { U32( std::bit_cast<uint32_t>( v ) ); }

  /// A float in [min, max] quantised to `bits` bits (1..32). Lossy by design.
  void Quantised( float v, float min, float max, uint32_t bits ) {
    const double  range = static_cast<double>( max ) - static_cast<double>( min );
    const double  t     = std::clamp( ( static_cast<double>( v ) - static_cast<double>( min ) ) / range, 0.0, 1.0 );
    const uint64_t top  = ( uint64_t{ 1 } << bits ) - 1;
    U32( static_cast<uint32_t>( t * static_cast<double>( top ) + 0.5 ) );
  }

  void Bytes( std::span<const std::byte> bytes ) { out_.insert( out_.end(), bytes.begin(), bytes.end() ); }
};

/// Reads little-endian values from a span. Once a read fails, every later read fails too, so a parser can read a whole
/// message and check `Ok()` once at the end instead of after every field.
class ByteReader {
private:
  std::span<const std::byte> data_;
  size_t                     pos_{ 0 };
  bool                       ok_{ true };

public:
  explicit ByteReader( std::span<const std::byte> data ) : data_{ data } {}

  [[nodiscard]] bool   Ok() const noexcept { return ok_; }
  [[nodiscard]] size_t Remaining() const noexcept { return data_.size() - pos_; }

  uint8_t U8() {
    if ( !ok_ || Remaining() < 1 ) {
      ok_ = false;
      return 0;
    }
    return static_cast<uint8_t>( data_[pos_++] );
  }

  uint16_t U16() {
    const uint16_t lo = U8();
    const uint16_t hi = U8();
    return static_cast<uint16_t>( lo | ( hi << 8 ) );
  }

  uint32_t U32() {
    const uint32_t lo = U16();
    const uint32_t hi = U16();
    return lo | ( hi << 16 );
  }

  uint64_t U64() {
    const uint64_t lo = U32();
    const uint64_t hi = U32();
    return lo | ( hi << 32 );
  }

  int32_t I32() { return std::bit_cast<int32_t>( U32() ); }
  float   F32() { return std::bit_cast<float>( U32() ); }

  float Quantised( float min, float max, uint32_t bits ) {
    const uint64_t top = ( uint64_t{ 1 } << bits ) - 1;
    const double   t   = static_cast<double>( U32() ) / static_cast<double>( top );
    return static_cast<float>( static_cast<double>( min ) + t * ( static_cast<double>( max ) - static_cast<double>( min ) ) );
  }

  /// Takes `count` bytes, or fails. Always check a count read from the wire against Remaining() first: that is the
  /// whole defence against a hostile length field.
  std::span<const std::byte> Bytes( size_t count ) {
    if ( !ok_ || Remaining() < count ) {
      ok_ = false;
      return {};
    }
    const auto result = data_.subspan( pos_, count );
    pos_ += count;
    return result;
  }
};

/// The first bytes of every message.
enum class MessageType : uint8_t { Hello = 1, Input = 2, InputAck = 3, Snapshot = 4, Ping = 5, Pong = 6, Checksum = 7 };

inline constexpr uint8_t PROTOCOL_VERSION = 1;

struct MessageHeader {
  uint8_t     version{ PROTOCOL_VERSION };
  MessageType type{};
};

void WriteHeader( ByteWriter & w, MessageType type ) {
  w.U8( PROTOCOL_VERSION );
  w.U8( static_cast<uint8_t>( type ) );
}

[[nodiscard]] std::expected<MessageHeader, ReadError> ReadHeader( ByteReader & r ) {
  const uint8_t version = r.U8();
  const uint8_t type    = r.U8();
  if ( !r.Ok() ) return std::unexpected{ ReadError::Truncated };
  if ( version != PROTOCOL_VERSION || type < 1 || type > 7 ) return std::unexpected{ ReadError::BadValue };
  return MessageHeader{ version, static_cast<MessageType>( type ) };
}

/// One player's input for one tick. Small and fixed-size, so redundancy is cheap.
struct PlayerInput {
  uint16_t buttons{}; ///< One bit per button.
  int8_t   moveX{};   ///< -127..127.
  int8_t   moveY{};

  friend bool operator==( const PlayerInput &, const PlayerInput & ) = default;
};

/// Input message: "inputs for ticks [firstTick, firstTick + count)" plus our latest acknowledged remote tick. Sending the
/// last few ticks every time makes the unreliable channel survive packet loss without retransmission delay.
void WriteInputMessage( std::vector<std::byte> & out, uint32_t firstTick, uint32_t ackedRemoteTick,
                        std::span<const PlayerInput> inputs ) {
  ByteWriter w{ out };
  WriteHeader( w, MessageType::Input );
  w.U32( firstTick );
  w.U32( ackedRemoteTick );
  w.U8( static_cast<uint8_t>( inputs.size() ) );
  for ( const PlayerInput & in : inputs ) {
    w.U16( in.buttons );
    w.U8( static_cast<uint8_t>( in.moveX ) );
    w.U8( static_cast<uint8_t>( in.moveY ) );
  }
}

struct InputMessage {
  uint32_t                 firstTick{};
  uint32_t                 ackedRemoteTick{};
  std::vector<PlayerInput> inputs{};
};

[[nodiscard]] std::expected<InputMessage, ReadError> ReadInputMessage( ByteReader & r ) {
  InputMessage msg;
  msg.firstTick       = r.U32();
  msg.ackedRemoteTick = r.U32();
  const uint8_t count = r.U8();
  if ( !r.Ok() || r.Remaining() != size_t{ count } * 4 ) return std::unexpected{ ReadError::Truncated };
  msg.inputs.reserve( count );
  for ( uint8_t i = 0; i < count; ++i ) {
    PlayerInput in;
    in.buttons = r.U16();
    in.moveX   = static_cast<int8_t>( r.U8() );
    in.moveY   = static_cast<int8_t>( r.U8() );
    msg.inputs.push_back( in );
  }
  return msg;
}
}
```

### 5.2 Tick numbering and integer time

Netcode needs two different notions of time, and conflating them is the root of many bugs:

- **Tick** (simulation step number): a `uint32_t` that counts fixed simulation steps. Everything that must agree
  across machines is expressed in ticks: input for tick 1042, snapshot of tick 1040, desync detected at tick 5000. At
  60 Hz a `uint32_t` lasts over two years of continuous play; wrap-around comparison is not needed for a match, but use
  `uint32_t` arithmetic consistently if you ever do.
- **Wall time** (the real clock): used to decide *when* to run ticks, to estimate RTT, to timeout. Skye gives you
  `FrameTime::now`, a `std::chrono::nanoseconds` on the app clock, once per frame.

Use **integer nanoseconds** for wall time and an integer tick length (`1'000'000'000 / 60` is 16,666,666 ns, which
truncates one-third of a nanosecond; a drift of about 1 ms per 50,000 seconds, negligible, and *identical on every
machine*, which is what matters). Do not accumulate `float seconds`: float addition loses precision as the sum grows,
and different machines can disagree. The game owns the fixed step (Skye hands each frame's `delta` and leaves the fixed
timestep to the game); the accumulator below turns frame deltas into whole ticks:

```cpp
namespace net { // syntax-checked with MSVC; not run

/// Turns variable frame time into whole fixed ticks, in integer nanoseconds. The game owns this; Skye only provides
/// the FrameTime delta.
class TickClock {
public:
  static constexpr std::chrono::nanoseconds TICK_LENGTH = std::chrono::nanoseconds{ 1'000'000'000 / 60 }; // 16'666'666 ns

private:
  std::chrono::nanoseconds accumulator_{ 0 };
  uint32_t                 tick_{ 0 };

public:
  /// Adds a frame's delta and returns how many ticks to run now. The accumulator keeps the remainder, so over time
  /// the tick rate is exact apart from the 1/3 ns truncation of TICK_LENGTH (about 1 ms drift per 50 000 s).
  [[nodiscard]] uint32_t Advance( std::chrono::nanoseconds delta ) noexcept {
    accumulator_ += delta;
    uint32_t ticks = 0;
    while ( accumulator_ >= TICK_LENGTH ) {
      accumulator_ -= TICK_LENGTH;
      ++ticks;
    }
    return ticks;
  }

  /// Fraction of the way to the next tick, in [0, 1): for rendering between ticks.
  [[nodiscard]] float Alpha() const noexcept {
    return static_cast<float>( accumulator_.count() ) / static_cast<float>( TICK_LENGTH.count() );
  }

  [[nodiscard]] uint32_t Tick() const noexcept { return tick_; }
  void                   Step() noexcept { ++tick_; }
};
}
```

Remember: `FrameTime::delta` is clamped to 250 ms, so after a stall `Advance` runs at most 15 ticks (at 60 Hz). That is
what you want for single-player and for the local view, but in lockstep it means a stalled peer stays behind and others
wait for it; in rollback it means the stalled peer must catch up by running *faster than real time* (section 5.6). Cap
ticks per frame (for example 8) to avoid the spiral of death where simulating takes longer than the time it covers.

### 5.3 Clock synchronisation and RTT estimation

Why bother? Lockstep needs to know how many ticks of input delay will cover the latency; rollback and state sync need to
compare ticks across machines; interpolation needs the server timeline. Peers' clocks differ arbitrarily, so
estimate:

- **RTT**: send `Ping{ id, t0 }` over the unreliable channel; the peer replies `Pong{ id, t0, t1, t2 }`, with `t1`/`t2` its
  clock at receipt and send; on receipt at `t3` the RTT is `(t3 - t0) - (t2 - t1)`. Smooth it (the sketch uses the RFC 6298
  TCP estimator, integer arithmetic). Also keep the **variance (jitter)**: input delay and interpolation buffers should
  cover `RTT/2 + k * jitter`.
- **Offset** between two clocks (NTP's method): `offset = ((t1 - t0) + (t2 - t3)) / 2`. It assumes the two one-way
  delays are equal; the error is at most `RTT/2`, and is smallest in the sample with the lowest RTT, so the sketch keeps the
  offset from the minimum-RTT sample.
- You do **not** need an absolute shared clock for lockstep or rollback (the tick number is the shared clock); you need it
  for host-authoritative interpolation, where clients map host ticks to their own time.

```cpp
namespace net { // syntax-checked with MSVC; not run

/// Estimates round-trip time and the offset between our clock and a peer's from Ping/Pong exchanges. Everything is
/// integer nanoseconds, so there is no floating-point drift and results are reproducible in tests.
class ClockEstimator {
private:
  std::chrono::nanoseconds smoothedRTT_{ 0 };
  std::chrono::nanoseconds rttVariance_{ 0 };
  std::chrono::nanoseconds offset_{ 0 }; ///< Peer clock minus our clock.
  std::chrono::nanoseconds bestRTT_{ std::chrono::nanoseconds::max() };
  bool                     hasSample_{ false };

public:
  /// t0: our clock when we sent the ping. t1: the peer's clock when it received it. t2: the peer's clock when it sent
  /// the pong. t3: our clock when the pong arrived. t1 and t2 are usually the same value in a game's tiny handler.
  void AddSample( std::chrono::nanoseconds t0, std::chrono::nanoseconds t1, std::chrono::nanoseconds t2,
                  std::chrono::nanoseconds t3 ) {
    using std::chrono::nanoseconds;
    const nanoseconds rtt = ( t3 - t0 ) - ( t2 - t1 );
    if ( rtt < nanoseconds{ 0 } ) return; // clocks misbehaved; ignore the sample.

    if ( !hasSample_ ) {
      smoothedRTT_ = rtt;
      rttVariance_ = rtt / 2;
      hasSample_   = true;
    } else {
      // RFC 6298-style smoothing: variance first, using the old mean. alpha = 1/8, beta = 1/4, in integer arithmetic.
      const nanoseconds error = rtt > smoothedRTT_ ? rtt - smoothedRTT_ : smoothedRTT_ - rtt;
      rttVariance_            = rttVariance_ - rttVariance_ / 4 + error / 4;
      smoothedRTT_            = smoothedRTT_ - smoothedRTT_ / 8 + rtt / 8;
    }

    // The offset estimate is only trustworthy from the sample with the least queueing delay, i.e. the smallest RTT.
    if ( rtt <= bestRTT_ ) {
      bestRTT_ = rtt;
      offset_  = ( ( t1 - t0 ) + ( t2 - t3 ) ) / 2;
    }
  }

  [[nodiscard]] std::chrono::nanoseconds RTT() const noexcept { return smoothedRTT_; }
  [[nodiscard]] std::chrono::nanoseconds Jitter() const noexcept { return rttVariance_; }

  /// Converts a peer timestamp to our clock.
  [[nodiscard]] std::chrono::nanoseconds ToLocal( std::chrono::nanoseconds peerTime ) const noexcept {
    return peerTime - offset_;
  }
};
}
```

Send a ping once per second per peer (more at connection start: eight pings in the first second give a usable
estimate early); expose RTT in a debug overlay.

### 5.4 Three models

#### Model A: Deterministic lockstep

**Idea.** Only *inputs* cross the network. Every peer runs the identical simulation; if they all start from the same state
and apply the same inputs on the same ticks, they stay identical forever with no state transfer. A peer cannot simulate
tick *T* until it holds **every** player's input for *T*; if one has not arrived, everybody waits.

**Input delay.** A player's input pressed now is applied at tick `now + D`: `D` ticks is the **input delay**, chosen to
cover one-way latency so inputs arrive before they are needed. For 60 Hz and a 60 ms one-way latency plus jitter, `D` of
4 to 6 ticks. The cost is that the game feels `D` ticks laggy to every player, **uniformly**, which is why lockstep
suits genres where that is tolerable (strategy, many-unit games) and why classic RTS games pair it with a visual
"acknowledgement" animation. Choose `D` from the measured worst RTT in the lobby, or make it adaptive and agreed.

**Determinism requirements.** The sim must be a pure function of (state, inputs). [Requirement]

- **Fixed timestep.** Never use the frame delta in simulation; step by a constant tick.
- **Floating point.** The same code can give different results on different compilers, optimisation flags, FMA
  contraction, x87 vs SSE, and different `libm` implementations (`sin`, `pow`). Options, in rising order of safety:
  (a) accept only same-binary/same-platform play, build with `/fp:strict` or `-ffp-contract=off`, and avoid transcendental
  functions; (b) use a deterministic software maths library; (c) **fixed-point integers** in simulation state (the
  conventional choice for strict lockstep). Rendering may use floats freely. A browser (WebAssembly) peer and a native peer
  also differ in float behaviour *unless* you control it, which is another reason to use integers.
- **Seeded RNG.** One PRNG owned by the simulation, seeded identically (the seed is agreed in the lobby), with a specified
  algorithm (not `std::uniform_int_distribution`, whose output is implementation-defined; hand-write the mapping). Never
  consume random numbers for rendering from the same generator.
- **Iteration order.** Never iterate an `std::unordered_map`/pointer-keyed container in a way that affects the
  result; order of entities in sparse sets differs if creation order differs. Use sorted or stable orders and entity IDs
  that are assigned deterministically (Skye's entity IDs are generational and allocated deterministically if you create
  entities in the same order, but verify with a checksum rather than trusting it).
- **No hidden inputs**: wall clock, thread timing, uninitialised memory, `rand()`, file contents differing between peers,
  locale, addresses of objects. A multithreaded simulation must produce order-independent results.
- **Same data**: identical game data/asset versions on all peers (hash them in the handshake).

**Desync.** Eventually, a bug will make peers diverge. Every *N* ticks each peer computes a checksum of the
state, sends it with its tick, and compares with others'. On mismatch: stop and report (with a debug build, dump state from each peer
and diff). A checksum is a detection tool, not a repair: lockstep has no way to resync apart from sending a full state.

**Trade-offs.** + Tiny bandwidth, independent of entity count; + works with thousands of units; + perfect for replays and
saves (record inputs). - Latency of the *slowest* player stalls everyone; - determinism discipline is demanding and
fragile; - a dropped player must be handled by consensus (all remove them at the same tick); - joining mid-game needs a
state transfer; - cheaters can use a **maphack** (every peer holds the full state).

```cpp
namespace net { // syntax-checked with MSVC; not run

inline constexpr uint32_t MAX_PLAYERS = 4;

/// What the lockstep loop needs from the game: a deterministic simulation.
class Simulation {
public:
  virtual ~Simulation() = default;

  /// Advances exactly one tick using exactly these inputs, one per player, in player-index order.
  virtual void Step( std::span<const PlayerInput> inputs ) = 0;

  /// A hash of the entire simulation state, for desync detection.
  [[nodiscard]] virtual uint64_t Checksum() const = 0;
};

/// Deterministic lockstep. Inputs for tick T are scheduled for tick T + INPUT_DELAY; the simulation advances to tick T
/// only when every player's input for T has arrived. No state ever crosses the wire.
class LockstepSession {
public:
  static constexpr uint32_t INPUT_DELAY = 4; // ticks; ~66 ms at 60 Hz. A design choice: tune from measured RTT.

private:
  struct Slot {
    PlayerInput input{};
    bool        present{ false };
  };

  std::array<std::deque<Slot>, MAX_PLAYERS> inputs_{}; ///< inputs_[player][tick - baseTick_]
  uint32_t                                  baseTick_{ 0 };  ///< The next tick to simulate.
  uint32_t                                  playerCount_{ 0 };
  uint32_t                                  localPlayer_{ 0 };
  Simulation &                              sim_;

public:
  LockstepSession( Simulation & sim, uint32_t playerCount, uint32_t localPlayer )
    : playerCount_{ playerCount }, localPlayer_{ localPlayer }, sim_{ sim } {
    // The first INPUT_DELAY ticks have no real input from anyone: fill them with neutral input so tick 0 can run.
    for ( uint32_t p = 0; p < playerCount_; ++p )
      for ( uint32_t t = 0; t < INPUT_DELAY; ++t ) inputs_[p].push_back( Slot{ PlayerInput{}, true } );
  }

  /// Records a player's input for an absolute tick. Called with local input (scheduled INPUT_DELAY ahead) and with
  /// inputs decoded from the network. Duplicates (from redundant sends) are ignored.
  void SetInput( uint32_t player, uint32_t tick, const PlayerInput & input ) {
    if ( player >= playerCount_ || tick < baseTick_ ) return;
    auto & queue = inputs_[player];
    const size_t index = tick - baseTick_;
    if ( index > 1024 ) return; // a peer far ahead of us is either broken or hostile.
    if ( queue.size() <= index ) queue.resize( index + 1 );
    if ( !queue[index].present ) queue[index] = Slot{ input, true };
  }

  /// The tick the local player's *next* input belongs to.
  [[nodiscard]] uint32_t LocalInputTick( uint32_t currentTick ) const noexcept { return currentTick + INPUT_DELAY; }

  /// Runs as many ticks as have complete input, up to `maxTicks`. Returns how many ran. If it returns 0 while the
  /// caller wanted to run ticks, we are stalled waiting for a peer: show a "waiting" indicator, do not advance.
  uint32_t TryAdvance( uint32_t maxTicks ) {
    uint32_t ran = 0;
    while ( ran < maxTicks ) {
      std::array<PlayerInput, MAX_PLAYERS> now{};
      for ( uint32_t p = 0; p < playerCount_; ++p ) {
        if ( inputs_[p].empty() || !inputs_[p].front().present ) return ran;
        now[p] = inputs_[p].front().input;
      }
      for ( uint32_t p = 0; p < playerCount_; ++p ) inputs_[p].pop_front();
      sim_.Step( std::span<const PlayerInput>{ now.data(), playerCount_ } );
      ++baseTick_;
      ++ran;
    }
    return ran;
  }

  [[nodiscard]] uint32_t NextTick() const noexcept { return baseTick_; }
};
}
```

How the frame loop uses it (pseudo-code, one frame):

```cpp
// In App::Iterate( frame ):
network.Pump();                                        // drain EventQueue; decode messages into session.SetInput(...)
const uint32_t due = tickClock.Advance( frame.delta ); // ticks the clock says should run this frame (cap it)
// Collect this frame's local input once per tick, schedule it D ticks ahead, and send it (with the last k inputs):
for ( uint32_t i = 0; i < due; ++i ) {
  const uint32_t tickForInput = session.LocalInputTick( session.NextTick() + i );
  session.SetInput( localPlayer, tickForInput, SampleLocalInput() );
  network.SendInputs( /* recent inputs, acked tick */ );
}
const uint32_t ran = session.TryAdvance( due );        // advances only as far as complete input allows
if ( ran < due ) ShowWaitingForPlayers();              // stalled: do NOT run extra ticks later to "catch up" blindly
```

What happens to the owed ticks on a stall is a decision: either let the accumulator keep growing (the game
fast-forwards when input arrives, up to the cap) or discard the debt on stall (the game slows). Fast-forward is
usually right for short stalls, discard for long ones.

#### Model B: Rollback netcode

**Idea.** Remove lockstep's waiting. Each peer runs the simulation **immediately** using its own input and a **prediction**
of everyone else's (usually "same as their last input"). When the real remote input for a past tick arrives and
differs from the prediction, the peer **restores the saved state from just before that tick, applies the corrected
input, and re-simulates forward to the present within one frame**, hiding the correction in a single visual
jump of the (usually small) difference. Small local input delay (0 to 2 ticks) remains, to reduce the number of rollbacks.

Requirements beyond lockstep's determinism list:

- **Fast, complete save/restore** of state every tick (the sketch's `Save`/`Load`). Keep state in flat, contiguous
  memory (arrays of plain structs) so a snapshot is a `memcpy`; state containing pointers, `std::function`, or heap
  objects is hard to roll back.
- **Re-simulation speed**: the simulation of up to `MAX_ROLLBACK` ticks must fit in one frame's budget on the slowest
  supported machine: a 60 Hz game rolling back 8 ticks needs the sim to run at at least 8x real time *in addition to* the normal
  frame work. Rendering and audio must be decoupled: they must **not** run during resimulation, and effects (sounds,
  particles) triggered by simulation need de-duplication (trigger on *confirmed* events, or compare "did this
  already happen" across rollbacks).
- **Prediction quality**: the better the guess, the fewer visible corrections. Repeating the last input is excellent
  for held directions.
- **Stalling bound**: if the peer is silent for more than `MAX_ROLLBACK` ticks, you must stop advancing (the ring
  buffer cannot hold more), and wait. Peers should also **slow slightly** when one is consistently ahead (compare tick
  numbers in acks) so they stay close and rollbacks stay short ("time sync" in the GGPO literature).
- **Desync detection** is the same as lockstep: checksum of confirmed ticks exchanged periodically; the sketch's
  `ConfirmedChecksum` only returns a checksum for ticks where every player's input was real. Compare *only confirmed
  ticks*; predicted ticks legitimately differ.

**Trade-offs.** + The local player feels immediate control; + latency of others is hidden; + well suited to two-player and
small matches, fighting and platform games; - complexity and CPU cost (resimulation); - visual artefacts (teleports) when
prediction is wrong; - cost grows with player count (more players, more mispredictions); - same determinism burden
as lockstep.

```cpp
namespace net { // syntax-checked with MSVC; not run

/// A simulation that can save and restore its whole state.
class RollbackSimulation : public Simulation {
public:
  /// Serialises the full state into `out` (replacing its contents).
  virtual void Save( std::vector<std::byte> & out ) const = 0;
  /// Restores state previously produced by Save().
  virtual void Load( std::span<const std::byte> in ) = 0;
};

/// Rollback session skeleton: always simulates forward immediately using predicted input for remote players; when a
/// real remote input arrives that differs from the prediction, restores the snapshot at that tick and resimulates.
class RollbackSession {
public:
  static constexpr uint32_t MAX_ROLLBACK = 8;                  ///< Ticks we are willing to resimulate. Design choice.
  static constexpr uint32_t RING_SIZE    = MAX_ROLLBACK + 2;

private:
  struct Frame {
    uint32_t                 tick{};
    std::vector<std::byte>   state{};   ///< State *before* simulating `tick`.
    std::array<PlayerInput, MAX_PLAYERS> used{}; ///< The inputs we simulated this tick with.
    std::array<bool, MAX_PLAYERS>        confirmed{}; ///< Was each player's input real (not predicted)?
    uint64_t                 checksum{};
  };

  RollbackSimulation &                 sim_;
  uint32_t                             playerCount_;
  uint32_t                             localPlayer_;
  uint32_t                             tick_{ 0 }; ///< The next tick to simulate.
  std::array<Frame, RING_SIZE>         ring_{};
  std::array<PlayerInput, MAX_PLAYERS> lastKnown_{}; ///< Prediction: assume the remote player keeps doing what they did.
  std::optional<uint32_t>              earliestMispredicted_{};

  Frame & FrameFor( uint32_t tick ) { return ring_[tick % RING_SIZE]; }

public:
  RollbackSession( RollbackSimulation & sim, uint32_t playerCount, uint32_t localPlayer )
    : sim_{ sim }, playerCount_{ playerCount }, localPlayer_{ localPlayer } {}

  [[nodiscard]] uint32_t Tick() const noexcept { return tick_; }

  /// Advances one tick with the local input, predicting everyone else. Returns false if we are too far ahead of the
  /// oldest unconfirmed tick and must stall (the peer is silent for more than MAX_ROLLBACK ticks).
  bool AdvanceOne( const PlayerInput & localInput, uint32_t oldestUnconfirmedTick ) {
    if ( tick_ - oldestUnconfirmedTick >= MAX_ROLLBACK ) return false;

    Frame & f = FrameFor( tick_ );
    f.tick    = tick_;
    sim_.Save( f.state );
    for ( uint32_t p = 0; p < playerCount_; ++p ) {
      f.used[p]      = p == localPlayer_ ? localInput : lastKnown_[p];
      f.confirmed[p] = p == localPlayer_;
    }
    sim_.Step( std::span<const PlayerInput>{ f.used.data(), playerCount_ } );
    f.checksum = sim_.Checksum();
    ++tick_;
    return true;
  }

  /// A real remote input arrived for `tick`. If it differs from what we simulated, remember to roll back.
  void OnRemoteInput( uint32_t player, uint32_t tick, const PlayerInput & real ) {
    lastKnown_[player] = real;
    if ( tick >= tick_ || tick_ - tick > MAX_ROLLBACK ) return; // not simulated yet, or too old to fix.
    Frame & f = FrameFor( tick );
    if ( f.tick != tick ) return;
    const bool wasWrong = !f.confirmed[player] && !( f.used[player] == real );
    f.used[player]      = real;
    f.confirmed[player] = true;
    if ( wasWrong && ( !earliestMispredicted_ || tick < *earliestMispredicted_ ) ) earliestMispredicted_ = tick;
  }

  /// Call once per frame after delivering inputs: if any prediction was wrong, rewind and resimulate to the present.
  /// Returns how many ticks were resimulated (for profiling: this is the cost of rollback).
  uint32_t ResolveMispredictions() {
    if ( !earliestMispredicted_ ) return 0;
    const uint32_t from    = *earliestMispredicted_;
    const uint32_t current = tick_;
    earliestMispredicted_.reset();

    sim_.Load( FrameFor( from ).state );
    for ( uint32_t t = from; t < current; ++t ) {
      Frame & f = FrameFor( t );
      // Later ticks than the corrected one still hold stale predictions; refresh unconfirmed ones with the newest knowledge.
      for ( uint32_t p = 0; p < playerCount_; ++p )
        if ( !f.confirmed[p] ) f.used[p] = lastKnown_[p];
      sim_.Save( f.state ); // overwrite: the state before tick t is now the corrected one.
      sim_.Step( std::span<const PlayerInput>{ f.used.data(), playerCount_ } );
      f.checksum = sim_.Checksum();
    }
    return current - from;
  }

  /// The checksum we computed for a tick, if it is still in the ring and fully confirmed: send these to peers and
  /// compare. A mismatch on a confirmed tick is a desync.
  [[nodiscard]] std::optional<uint64_t> ConfirmedChecksum( uint32_t tick ) {
    if ( tick >= tick_ || tick_ - tick > MAX_ROLLBACK ) return std::nullopt;
    const Frame & f = FrameFor( tick );
    if ( f.tick != tick ) return std::nullopt;
    for ( uint32_t p = 0; p < playerCount_; ++p )
      if ( !f.confirmed[p] ) return std::nullopt;
    return f.checksum;
  }
};
}
```

The skeleton elides the networking that surrounds it: sending the local input with redundancy as in section 5.1,
feeding `OnRemoteInput` as messages arrive, calling `ResolveMispredictions()` before simulating the new tick
(so the new tick starts from corrected state), the "slow down if ahead" time sync, and the checksum exchange.

#### Model C: Host-authoritative state synchronisation

**Idea.** One peer (the host) runs the real simulation; clients are **terminals** that send inputs and render
what the host reports. The host periodically sends **snapshots** of the relevant world state. No determinism is
required, because everyone just *copies the host's state*. This is the model of most action games.

*Snapshot interpolation.* The host sends snapshots at a fixed, lower rate than the tick rate (for example 20 or 30 Hz).
Clients render the world slightly **in the past** (about two snapshot intervals behind the newest), interpolating between
the two snapshots that bracket the render time. Because there is almost always a newer snapshot already in the buffer,
the picture is smooth despite packet loss and jitter (one lost snapshot is covered by the gap spanning two intervals). The
cost is *visual latency* of the delay for **other** entities.

```cpp
namespace net { // syntax-checked with MSVC; not run

struct Vec2 {
  float x{};
  float y{};
};

/// One entity's state in a server snapshot.
struct EntityState {
  uint32_t entityID{};
  Vec2     position{};
  float    rotation{};
};

/// All entity states at one server tick.
struct Snapshot {
  uint32_t                 serverTick{};
  std::vector<EntityState> entities{};
};

[[nodiscard]] inline float Lerp( float a, float b, float t ) noexcept { return a + ( b - a ) * t; }

/// Buffers snapshots and returns the world as it was a fixed delay in the past, so there are almost always two
/// snapshots to blend between even if one packet is late or lost.
class SnapshotInterpolator {
public:
  static constexpr std::chrono::nanoseconds SERVER_TICK_LENGTH = std::chrono::nanoseconds{ 1'000'000'000 / 30 };
  /// Render this far behind the newest snapshot: about two snapshot intervals. A design choice.
  static constexpr std::chrono::nanoseconds INTERPOLATION_DELAY = SERVER_TICK_LENGTH * 2;

private:
  std::deque<Snapshot> snapshots_{}; ///< Ascending serverTick.

public:
  /// Inserts a snapshot, keeping order (they can arrive reordered on an unordered channel) and dropping duplicates.
  void Add( Snapshot snapshot ) {
    auto it = snapshots_.begin();
    while ( it != snapshots_.end() && it->serverTick < snapshot.serverTick ) ++it;
    if ( it != snapshots_.end() && it->serverTick == snapshot.serverTick ) return;
    snapshots_.insert( it, std::move( snapshot ) );
    while ( snapshots_.size() > 32 ) snapshots_.pop_front();
  }

  /// `renderTime` is on the server's timeline (server tick 0 = time 0) minus INTERPOLATION_DELAY, i.e. already
  /// delayed. Fills `out` with blended states and returns true, or false if there is not yet enough data.
  bool Sample( std::chrono::nanoseconds renderTime, std::vector<EntityState> & out ) const {
    out.clear();
    for ( size_t i = 0; i + 1 < snapshots_.size(); ++i ) {
      const Snapshot & a = snapshots_[i];
      const Snapshot & b = snapshots_[i + 1];
      const auto       ta = SERVER_TICK_LENGTH * a.serverTick;
      const auto       tb = SERVER_TICK_LENGTH * b.serverTick;
      if ( renderTime < ta || renderTime > tb ) continue;

      const float t = static_cast<float>( ( renderTime - ta ).count() ) / static_cast<float>( ( tb - ta ).count() );
      for ( const EntityState & sa : a.entities ) {
        const EntityState * sb = nullptr;
        for ( const EntityState & candidate : b.entities )
          if ( candidate.entityID == sa.entityID ) {
            sb = &candidate;
            break;
          }
        if ( !sb ) continue; // despawned between snapshots; a real game would fade or hold it.
        out.push_back( EntityState{ sa.entityID,
                                    Vec2{ Lerp( sa.position.x, sb->position.x, t ), Lerp( sa.position.y, sb->position.y, t ) },
                                    Lerp( sa.rotation, sb->rotation, t ) } );
      }
      return true;
    }
    return false;
  }
};
}
```

*Client-side prediction and reconciliation.* Waiting a round trip to see your *own* character move would feel
terrible, so the client applies its own inputs **immediately** to its local copy of its own entity (prediction),
while still sending them to the host. Each input carries a sequence number. The host applies inputs, and every
snapshot includes **the last input sequence it processed** for that client. On receiving a snapshot the client:

```
1. Take the authoritative state of my entity from the snapshot (as of input sequence S).
2. Discard every stored input with sequence <= S.
3. Set my predicted entity's state to the authoritative state.
4. Re-apply every remaining stored input (S+1 ... latest) with the same movement code the host uses.
5. If the result differs from what was displayed, smooth the difference away over a few frames
   instead of snapping (unless it is large: then snap).
```

For this to work the movement code must be shared, and written as a pure function `state' = Step( state, input, dt )`
that runs identically on host and client (it need not be *bit*-identical; small differences are corrected by
step 3).

*Delta compression.* Sending the full state every snapshot is wasteful, since little changes. Each snapshot is tagged
with an ID; the client acknowledges the latest snapshot it received (piggybacked on its input messages); the host sends
each next snapshot as **a delta against the newest acknowledged snapshot**, including only entities (or fields) that
changed, using a per-entity "changed" bit, with unchanged fields skipped. Since a baseline the client already holds is
used, loss cannot corrupt the stream: a lost snapshot only means the next delta is larger. Fall back to a full
snapshot when the client has not acknowledged anything for about a second. Combine with quantisation (section 5.1) and
with **interest management** (send only entities near a player) to cut bandwidth further.

*Lag compensation.* For hit detection ("did my shot hit?") the host rewinds other entities to where *the shooter saw them*
(client's render time = tick minus interpolation delay minus the client's RTT/2), tests the hit there, and applies the result now.
It makes shooting feel right to the shooter at a small cost to the target.

**Trade-offs.** + No determinism needed; + scales to more players; + host can be authoritative over gameplay rules
(cheating is limited to the host); + natural mid-game joining (send a full snapshot); - **the host has zero latency and
every other player pays 1 RTT for anything not predicted**; - needs entity replication machinery, interpolation,
prediction code that exactly mirrors server logic; - host bandwidth is N-1 times the snapshot size.

#### When to use which

| Game | Model | Why |
|---|---|---|
| Real-time strategy, many units, hundreds of entities | Lockstep | bandwidth independent of unit count; latency masked by unit command delay |
| Two-player fighting game or tightly timed small-match game | Rollback | needs immediate feel; small state; few players |
| Co-op or action game, 2 to 16 players, large state | Host-authoritative snapshots | determinism impractical; host rules |
| Turn-based or slow games | Anything, even reliable ordered messages with no prediction | latency does not matter |

### 5.5 Which channel each message type uses

| Message | Channel | Why |
|---|---|---|
| Hello / version / lobby state / ready / start / chat | reliable, ordered (`control`) | must arrive, order matters |
| Game rules, seed, map choice, roster | reliable, ordered | must arrive exactly once |
| Full-state transfer (join, resync) | reliable, ordered, chunked | big and must arrive |
| Per-tick **inputs** (lockstep, rollback) | unreliable, unordered, with redundancy (last *k* ticks per packet) | stale inputs worthless; redundancy beats retransmission delay |
| **Snapshots** / state deltas | unreliable, unordered | the next one supersedes; deltas against acked baselines tolerate loss |
| Ping/pong, clock sync | unreliable, unordered | a retransmitted ping measures the wrong thing |
| Checksums for desync detection | reliable *or* unreliable | small and infrequent; reliable is simplest |
| Reliable game *events* in state sync (a pickup, a death) | reliable, ordered, or embedded in snapshots with acknowledgement | must not be lost |

### 5.6 Handling real networks

- **Packet loss.** Redundant inputs (5.1), delta snapshots against acked baselines, resend of reliable control. On
  a reliable channel loss shows up as **latency spikes** (head-of-line blocking), not missing data. That is another
  reason to keep time-critical data off the reliable channel.
- **Reordering.** Unordered channels may deliver out of order: carry a tick or sequence number in every message and ignore
  older-than-newest for state ("latest wins"), insert by tick for snapshots (the `SnapshotInterpolator::Add` sketch
  sorts and ignores duplicates).
- **Duplicates.** Redundant sending causes them by design: make receivers idempotent (the lockstep `SetInput` ignores a
  second input for the same tick).
- **Jitter.** Absorb with buffers sized from measured jitter: interpolation delay, input delay. A **jitter buffer** trades latency
  for smoothness; make its size adaptive.
- **Latency spikes.** In lockstep, show "waiting for player X" after a threshold; in rollback, continue predicting up
  to the limit then stall; in snapshot sync, the client **extrapolates** briefly (up to ~100-250 ms), then freezes the entity.
- **Disconnect detection.** Do not wait for the transport's timeout (consent freshness can take about 30 s): track the time of
  the last message from each peer on *your* clock, and declare "unresponsive" after about 2 to 5 seconds, "gone" after
  your game's limit. Use `PeerConnection` state changes as hints only.
- **Backpressure.** Check `bufferedAmount()` before sending unreliable data; skip when high. Cap message
  sizes.
- **Slow machines.** A peer that cannot sustain the tick rate drags a lockstep game down for all. Detect (tick time over
  budget) and warn or exclude.

### 5.7 Join and leave

- **Join (lobby).** The newcomer connects through signalling, performs `Hello` (version, game data hash, name) on the reliable
  channel, and the host/lobby assigns a player index. Joining **before** the match starts is just roster updates; joining **mid-match**
  requires a state transfer: lockstep/rollback host *pauses* (or all peers do), sends the full state with the tick number it applies to plus the
  inputs for ticks since, and the newcomer fast-forwards; state-sync simply sends a full snapshot.
- **Leave.** On a clean leave, send a reliable `Leave` message *scheduled for a specific tick* (lockstep/rollback)
  so all peers remove the player on the same tick; after an unclean leave (timeout), the peers must agree: [Design
  choice] each peer broadcasts "I last saw player X's input at tick T" and all adopt the minimum, then remove them at `T+1`;
  or in a star topology, the host decides and announces.

### 5.8 Cheating considerations in P2P

In a mesh with no authority, **nothing stops a modified client** from lying. Specific threats and mitigations:

| Threat | Applies to | Mitigation |
|---|---|---|
| **Maphack / information leak**: every peer has the full state | lockstep, rollback, any mesh | accept it, or avoid hidden information; commit-reveal schemes for hidden values (shuffled decks) |
| Modified inputs (aimbot, macro) | all | cannot be prevented client-side; use reporting, replay review |
| **Input lag-switch**: delaying own packets to see others' inputs first | lockstep (a peer can wait for others' inputs before choosing own) | commit-reveal of inputs per tick (cost: extra round trip), or accept |
| Speed/state tampering | state sync clients | host validates: reject inputs implying impossible movement, clamp rates |
| Malicious host | star topology | the host *is* the authority; players must trust the host; rank/matchmaking games should use servers instead |
| State desync on purpose | lockstep | checksums catch it but not *who*; pairwise comparison and majority vote can identify |
| **IP disclosure** and **DDoS** of players | all direct P2P | forced TURN relay (`iceTransportPolicy = Relay`) hides addresses at a cost; do not expose peers' IPs in the UI |

The honest summary: P2P suits co-operative or friendly play, where cheating is socially managed. If competitive integrity
matters, you need an authoritative server that you control, and then WebRTC data channels (server as a peer) are still a
usable transport.

### 5.9 Host migration, reconnection

- **Host migration** (star topology, the host leaves): requires every client to hold enough state to continue.
  Approach: elect the new host deterministically (lowest peer ID among the remaining), have clients keep their
  **full** replicated state or the last full snapshot, the new host starts simulating from the newest state it has,
  and the others reconnect to it (new `PeerConnection`s, since they are not currently connected to it in a star; in a mesh
  they already are). Expect a hitch of seconds, and state older than the freshest client's must be dropped. Many games choose to
  *not* migrate and end the match; a mesh topology (lockstep/rollback) has no host and so no migration, only
  agreeing on who left.
- **Reconnection** of one link: because libdatachannel cannot restart ICE on an existing connection (to my knowledge, section
  2.10), the procedure is: detect `Disconnected`/`Failed`, wait a grace period, create a new `PeerConnection`,
  renegotiate through signalling (the server keeps the room open for the rejoin window), then resynchronise: lockstep
  and rollback exchange "last tick I have from you", missing inputs are re-sent from a history buffer; state sync
  sends a full snapshot. Buffer inputs for at least a few seconds to make this possible.

---

## 6. Alternatives compared

| Option | What it is | Direct P2P / NAT traversal | Browser support | Footprint / licence | Comments |
|---|---|---|---|---|---|
| **libdatachannel** | C++17 WebRTC data channel (and media) library | yes: ICE/STUN/TURN built in | yes: same protocol as browsers; and via `datachannel-wasm` the same C++ API in a browser build | small; deps: libjuice, usrsctp, OpenSSL/GnuTLS/mbedTLS, plog; MPL-2.0 (unsure) | needs signalling server you provide; reliable and partially reliable messages |
| **Valve GameNetworkingSockets** | Valve's open-source reliable/unreliable message transport used by Steam | yes: optional **ICE-based P2P** (uses a WebRTC-derived ICE implementation, unsure which now, with a "custom signalling" interface you implement, and STUN/TURN) | no (native only) | bigger: depends on OpenSSL or libsodium, Protobuf, and (for P2P) a WebRTC ICE library; BSD-3-Clause | very good message layer: reliable/unreliable lanes, fragmentation, encryption, bandwidth estimation; most polished for native-only. Without Steam its P2P needs your signalling and TURN |
| **ENet** | small reliable-UDP library: channels, reliable/unreliable packets, fragmentation | **no**: it speaks UDP between known addresses; you must provide hole punching yourself | no | tiny; MIT | simple and battle-tested; no encryption (add your own), no NAT traversal |
| **Raw UDP + your own hole punching** | build STUN-like discovery and punching by hand | whatever you build | no | none | you must reimplement ICE badly: candidate gathering, keep-alives, encryption, congestion control; only for those who enjoy it |
| **Steam Networking (ISteamNetworkingSockets)** | Valve's service: P2P over Steam's relay network (SDR) | yes; falls back to Valve relays with no TURN of your own | no | free for Steam titles; requires Steamworks, ties you to that store | best experience if you ship on Steam only; not portable |
| **Epic Online Services (P2P)** | Epic's cross-platform service: P2P with relay | yes; relayed through Epic | no | free SDK, binary, proprietary; needs an Epic developer account | good multi-store coverage, lobby/matchmaking included; closed |

Considerations beyond the table:

- *Do you need browsers?* Only WebRTC data channels (and WebSockets/WebTransport to a server) work from a browser. ENet and
  GameNetworkingSockets do not.
- *Do you control the platforms?* Platform services (Steam/Epic/console networks) give you NAT traversal, relays,
  identity and friends lists for free in return for platform lock-in, and consoles often *require* their own networking.
  A game on several stores can hide the transport behind the interface of section 7 and use a different implementation per
  platform.
- *Cost of relays.* libdatachannel and GameNetworkingSockets without Steam need **your own** TURN servers. Valve and Epic absorb
  that cost.

### 6.1 Why libdatachannel is suggested for Skye

1. **One protocol across native and browser.** Skye's future Emscripten build cannot open UDP sockets (browsers do not allow
   it). WebRTC data channels are the only peer-to-peer option available in a browser, and are the only P2P-capable
   transport that a native build can use to talk to a browser peer.
2. **It is a small C++ library with a C++-native API**, no framework or main-loop takeover, and permissive-enough licensing for
   the engine's users.
3. **`datachannel-wasm`**, from the same author, is a separate project that **re-implements the C++ API surface of
   libdatachannel on top of the browser's JavaScript WebRTC** through Emscripten, so game code written against `rtc::PeerConnection`,
   `rtc::DataChannel` and `rtc::WebSocket` compiles for both targets. From memory: you add it to an Emscripten
   project (CMake `add_subdirectory`), include `<rtc/rtc.hpp>` (the same header), and it supplies the classes
   with the browser doing the work. Details I am **unsure** of: whether the surface is a strict subset (I believe parts
   not meaningful in a browser, like `Configuration` fields for ports, MTU, certificates, are ignored or absent), whether
   it needs `-fexceptions`, how callbacks are dispatched (in the browser it is single-threaded: callbacks arrive on the
   browser's event loop, which is *simpler* for a game: no threads at all), whether `rtc::WebSocket` is provided, and
   whether the Emscripten build wants `-sASYNCIFY` or similar for anything. Verify against its README before
   committing to this path.
4. **Leaves topology and netcode to the game**, which matches the engine's "systems own their data" principle.

Its drawbacks: pre-1.0 API churn; you must run signalling (and, honestly, TURN); a heavier dependency graph than ENet; no
built-in congestion/bandwidth estimation beyond SCTP's; SCTP's fairness and head-of-line behaviours under loss are
less tuned for games than a purpose-built protocol.

---

## 7. Skye integration proposal

> **This is a design proposal.** None of these types exist in Skye; names and shapes are suggestions to be settled when
> the work is planned.

### 7.1 Where it fits

Facts about Skye that the design respects (from `App.hpp`, `Event.hpp`, `FrameTime.hpp`):

- The runner owns the main loop and, each frame: samples the clock once, polls input, calls `EventSystem::ProcessEvents()`,
  then calls `App::Iterate( const FrameTime & )`, then renders. `FrameTime` has `now` (nanoseconds), `delta` (clamped to
  250 ms), `seconds` and `frame`.
- Events are queued with `EventSystem::Queue` during a frame and delivered at the **start of the next** frame's
  `ProcessEvents()`. Events must be trivially copyable plain structs.
- The `EventSystem` and everything in `AppContext` is single-threaded.
- The **game owns the fixed-step simulation** (Skye does not run one), which is what netcode needs.
- Systems own their data, take the `EventSystem` by reference, subscribe in their constructors and unsubscribe in their destructors.

### 7.2 `NetworkSystem`

A system owned by the **game** (created in `CreateApp`), taking `EventSystem &` and an injected `ITransport &`
(or, in a later step, an `AppContext` member), with this shape:

```cpp
namespace skye::net {

using PeerID = uint32_t;

// Events the system queues for the game: small, trivially copyable, no pointers.
struct PeerJoinedEvent   { PeerID peer; };
struct PeerLeftEvent     { PeerID peer; /* reason */ uint8_t reason; };
struct SessionStateEvent { /* lobby/session state enum */ uint8_t state; };

/// Anything that sends and receives bytes between numbered peers: the WebRTC transport in production, a loopback in tests.
class ITransport {
public:
  virtual ~ITransport() = default;

  /// Moves everything received since the last call into `out`; called once per frame from the game thread.
  virtual void Poll( std::vector<TransportEvent> & out ) = 0;

  /// Queues bytes for a peer on a channel. Never blocks. Returns false if the peer or channel is gone.
  [[nodiscard]] virtual bool Send( PeerID peer, Channel channel, std::span<const std::byte> bytes ) = 0;

  virtual void Disconnect( PeerID peer ) = 0;
};

class NetworkSystem {
public:
  NetworkSystem( EventSystem & events, ITransport & transport );
  /// Once per frame, at the start of Iterate(): polls the transport, decodes, queues typed events, updates RTT estimates.
  void Update( const FrameTime & frame );
  /// Sends a typed message (serialised by the game's own codec) to one peer or all.
  bool Send( PeerID peer, Channel channel, std::span<const std::byte> bytes );
  void Broadcast( Channel channel, std::span<const std::byte> bytes );
  [[nodiscard]] std::chrono::nanoseconds RTT( PeerID peer ) const;
};

}
```

- `Update()` is the single point where the network touches game-thread state: it drains the transport's queue (the
  `EventQueue` of section 4.2), decodes *session* messages itself (hello, ping/pong, lobby), and for *game* messages
  either (a) hands them to registered per-type handlers, or (b) queues **typed, trivially copyable events** (for example `InputReceivedEvent`
  carrying a peer ID, a tick and a `PlayerInput`) through `EventSystem::Queue`. Events cannot own a `std::vector`, so
  large payloads (a snapshot) go through handler (a) or via a frame-lifetime arena the event refers to by index.
- `Update()` is called at the **start of `Iterate`**. Events it queues are then delivered by the *next* frame's
  `ProcessEvents()`, one frame (~16 ms) later; a game for which that matters (rollback) can handle messages directly in
  `Update()` through handlers (a) and use events for lobby/session changes.
- **Sending** from systems: any system may hold a `NetworkSystem &` and call `Send`/`Broadcast` from its own update code
  on the game thread. The transport is thread-safe for sending (section 4.2).
- **Ownership and order**: the `NetworkSystem` must be created after the `EventSystem` and destroyed before it, and
  destroy the WebRTC transport (threads and `Cleanup`) before the queue it pushes to (section 4.2).
- **Time**: use `frame.now` for all timestamps (RTT sampling, timeouts), never accumulated `delta`.

### 7.3 Session and lobby flow

```
Idle -> Connecting to signalling -> InLobby (roster events) -> [host presses start]
     -> Establishing peer connections (mesh or to host) -> Syncing (hello, versions, game data hash, seed, RTT sampling,
        choose input delay) -> Playing (netcode model of section 5) -> Ended / Disconnected
```

Each arrow is a `SessionStateEvent`; the game's UI listens. The **session** logic (who is host, who offers to whom, roster) lives
in the system; the **simulation** lives in the game. Signalling (WebSocket) lives *inside* the WebRTC transport, not in the game.

### 7.4 Testability: a mock transport

All netcode (queue, serialisation, lockstep, rollback, interpolation, session flow) depends only on `ITransport` and
the `FrameTime` values, so tests need neither sockets nor libdatachannel. In keeping with the existing `skye::testing`
mocks (`MockClock`, `MockInputService`, ...), add a `MockTransport`: two or more instances connected in one process,
delivering messages through in-memory queues with **configurable latency, jitter, loss, duplication and reordering**
driven by a seeded RNG and the `MockClock`, so a test can say "run 600 ticks at 120 ms RTT and 5% loss and expect
no desync". Section 10 expands on tests.

### 7.5 The future Emscripten build

- The WebRTC transport is one `ITransport` implementation; the browser build supplies the `datachannel-wasm` backed one
  (the same source if the API surface matches, section 6.1).
- In the browser everything is single-threaded: the "thread-safe queue" degenerates into an ordinary queue with a
  never-contended mutex (or a no-op lock); keep the abstraction so the same code runs in both.
- No-exceptions: the facade of section 4.4 keeps `rtc` types out of engine headers.
- Browser peers cannot open raw UDP, so signalling/relay choices must work over WebSocket/TLS and TURN-TLS.

---

## 8. Debugging

Work from the bottom of the stack upward; most "it does not connect" reports are one of the failures in the table.

**Tools.**

- **Library logging**: `rtc::InitLogger( rtc::LogLevel::Debug )` (section 3.1). Read it chronologically: gathering, local
  candidates, remote candidates added, ICE state, DTLS, SCTP, channel open.
- **`chrome://webrtc-internals`** (also `edge://`), when one peer is a browser: lists each `RTCPeerConnection` with its
  *creation parameters*, the full **SDP offer and answer** as the browser saw them, an **event log** (`iceconnectionstatechange`,
  `icegatheringstatechange`, each ICE candidate added with its type), and **stats graphs** (candidate pairs: the selected one,
  `state`, `bytesSent`, `currentRoundTripTime`; per data channel: `messagesSent`, `bytesReceived`). Dump the stats to a file
  from this page to attach to a bug. Firefox has `about:webrtc`.
- **Candidate inspection**: log both sides' candidates with their types (`host`/`srflx`/`relay`) and compare. Missing
  `srflx` = STUN unreachable; missing `relay` = TURN failing.
- **Wireshark**: capture on the interface, filter `stun` to see ICE checks (requests and responses, the `USE-CANDIDATE`
  attribute), `dtls` for the handshake (Client Hello, certificates, Finished), and `sctp` once decrypted. **Encrypted
  application data cannot be read without the DTLS keys**; Chrome and Firefox can write a TLS **key log file** when
  started with the environment variable `SSLKEYLOGFILE`, which Wireshark loads (Preferences, Protocols, TLS, "(Pre)-Master-Secret log
  file name") to decrypt DTLS; then enable "Decode As" for DTLS payloads to SCTP, and Wireshark shows `DATA_CHANNEL_OPEN` messages
  and your payloads. Whether libdatachannel can emit such a key log: **I do not know of a supported option (unsure)**; to decrypt
  native-to-native traffic you may need to build the library's TLS backend with key-log support or rely on logging.
  Even without decryption the STUN and DTLS handshake packets tell you whether the *path* works.
- **Counters in your own code**: packets and bytes per channel, messages dropped by the queue, RTT, jitter, rollback depth,
  ticks stalled. An in-game overlay costs an afternoon and saves weeks.

**Common failures.**

| Symptom | Likely cause | Check / fix |
|---|---|---|
| State goes `Connecting` then `Failed`, only `host` candidates | no STUN configured or reachable; peers on different networks | add STUN; check UDP outbound |
| Works on LAN, fails across the Internet | no `srflx`/`relay`; symmetric NAT | add TURN; test with `iceTransportPolicy = Relay` |
| Works at home, fails on office/university/hotel Wi-Fi | UDP blocked | TURN over TCP/TLS on 443 |
| Immediately `Failed` after `Connecting`, candidates exchanged | DTLS fingerprint mismatch (SDP tampered or cross-wired between sessions) | log SDPs on both ends, compare `a=fingerprint` |
| Peer A connects to *old* session's candidates | stale candidates delivered to a new `PeerConnection` | tag signalling messages with a connection/session ID and drop mismatches |
| Candidates arrive but nothing happens | `addRemoteCandidate` called before `setRemoteDescription` (exception swallowed on a library thread) | queue candidates; log exceptions |
| `Connected` but channel never opens | negotiated ID/option mismatch; or only one side created the channel and the other lacks `onDataChannel` | log `onOpen`; check IDs |
| Messages arrive on one side only | callbacks set after open; or only one side set `onMessage` | set callbacks first |
| Random crashes or corrupted game state | game state touched from a callback (another thread) | callbacks must only enqueue (section 4.2) |
| Hang at exit in `rtc::Cleanup()` | live `PeerConnection`/`DataChannel`/`WebSocket` objects, or a `shared_ptr` cycle through callbacks | capture `weak_ptr`; count live objects |
| Deadlock when closing | `close()` called from inside that connection's callback | marshal to game thread |
| Latency grows steadily | sending faster than the path allows; `bufferedAmount()` rising | skip unreliable sends when buffered; reduce rate |
| Large messages fail or stall | beyond `maxMessageSize()`, or unreliable fragmentation loss | chunk to < 16 KiB reliable; < ~1 KB unreliable |
| Works for 2 players, breaks for 3 | glare/role assignment bug in the mesh offer rule | log who offered to whom |
| TURN allocation 401 / no relay candidate | expired or malformed time-limited credentials; clock skew | check username format and server time |
| Desync in lockstep/rollback | nondeterminism (float, RNG, iteration order, uninitialised data) | per-tick checksums; binary search the tick; dump state |
| Connection drops after ~30 s of silence | consent freshness failed: path died or application stopped sending anything | send periodic pings; check NAT keep-alives |

---

## 9. Security

- **DTLS encryption is mandatory and automatic.** Every data channel byte is encrypted and integrity-protected, and the
  peer's certificate is bound to the SDP fingerprint. Never set `disableFingerprintVerification`. [Requirement]
- **The fingerprint is only as trustworthy as signalling.** An attacker who can alter the SDP in transit (or runs the
  signalling server) can substitute their own fingerprint and become a man in the middle. Therefore: use `wss://`
  with certificate validation on; authenticate players to the signalling server (a token from your login or lobby
  service, checked at `join`); let the server stamp `from` itself; bind each room to its authorised players. To be
  robust even against a hostile signalling server, authenticate the *application-level* identity over the encrypted
  channel as well (a signature over the fingerprint, or a shared secret from your backend).
- **Signalling server hygiene**: limit message size and rate, room size and room count per connection, and idle
  time; validate JSON strictly and never forward unparsed junk; do not let clients choose their own peer IDs or send
  to peers outside their room; log abuse. It is an Internet-facing service: treat it as such.
- **TURN credentials.** Use short-lived HMAC credentials (section 2.5) delivered over the authenticated signalling
  connection; never embed a long-term secret in the game binary (it will be extracted); cap per-user allocations and bandwidth;
  deny relaying to private address ranges (`denied-peer-ip`) so your TURN cannot be used to probe your network;
  do not log credentials; rotate the shared secret.
- **Never trust peer input.** Every byte after the data channel is attacker-controlled: validate message type and length
  (check counts against `Remaining()` *before* allocating or looping, as `ReadInputMessage` does), range-check indices
  and enum values, bound all allocations, rate-limit per peer, bound the event queue (section 4.2), and drop and disconnect
  peers that violate the protocol. Parsers must be exception-free and fuzz-tested. Never use peer-supplied data as a
  file path, a format string, or a loop bound without clamping.
- **Privacy.** A direct connection reveals each player's public (and possibly LAN) IP to the others, and a hostile peer
  can DDoS it. Offer relay-only mode (`iceTransportPolicy` `Relay`) for privacy-conscious players, and do not display
  addresses. mDNS candidates in browsers exist for the same reason.
- **Authority.** In a mesh nobody is trusted; in a star the host is. Decide consciously which rules a cheating peer can
  break (section 5.8) and design the genre around it.
- **Denial of service by flooding**: a hostile peer can send a flood of messages; the bounded queue and per-peer
  budgets bound your CPU and memory; disconnect on exceed.
- **Keep the library updated.** It bundles an SCTP stack and TLS code; security fixes happen upstream.

---

## 10. Testing

**Layers.**

1. **Pure unit tests** of everything that does not touch the network: serialisation (round trip, truncated input, hostile
   lengths, version mismatches: all must fail cleanly), `ClockEstimator`, `TickClock`, `SnapshotInterpolator` (ordering,
   duplicates, gaps), the queue (multi-producer stress test under ThreadSanitizer, if available for your toolchain; Skye's presets use AddressSanitizer on Windows),
   and the netcode loops with a scripted simulation.
2. **Determinism tests**: run the same input script twice in one process and compare per-tick checksums; run across
   Debug/Release builds (floating-point differences appear here first); for rollback, run a session with a *random* artificial
   delay and compare its final checksum with a zero-latency run of the same inputs: **they must be identical**. This one test
   catches most rollback bugs.
3. **Simulated network in one process**: a `MockTransport` pair with injectable latency, jitter, loss,
   duplication and reordering from a seeded RNG, advanced by a `MockClock`, so tests are fast and reproducible. Run
   two complete game instances against each other for thousands of ticks and assert no desync and bounded stalls under: 0% loss, 5% loss,
   30% loss, 200 ms RTT, 50 ms jitter, 10% reordering.
4. **Loopback WebRTC in one process**: two `rtc::PeerConnection`s in the same process, signalling by direct function
   calls (the `onLocalDescription` of one calls `setRemoteDescription` of the other, same for candidates). With only
   `host` candidates on `127.0.0.1`/the local interface, they connect without any server. This is the integration test of
   *your wrapper*: open both channels, send messages both ways, check message boundaries and ordering, close, and verify
   `rtc::Cleanup()` returns. Keep it a separate, opt-in test target (it needs the library and may be slow or flaky on CI).
5. **Real-world network emulation**: for manual or soak testing, degrade a real link: Linux `tc netem`
   (`tc qdisc add dev eth0 root netem delay 80ms 20ms loss 5%`), on Windows tools such as Clumsy or a network-conditioner
   VM; run through a real TURN server and with `iceTransportPolicy = Relay` to test the relayed path.
6. **Interop**: a small browser page (`RTCPeerConnection` with the same labels, channel IDs and a tiny echo) against your native
   peer, to verify SDP and DCEP interoperate, and the browser build when it exists.

**Do not test through the real clock**: drive everything with `FrameTime`/`MockClock` values so tests
are instant and deterministic.

---

## 11. Glossary

| Term | Meaning |
|---|---|
| **Answer / Offer** | The two halves of the SDP negotiation: the proposal and the reply. |
| **Association** | An SCTP connection between two endpoints; carries many streams. |
| **Authoritative** | The peer whose version of the state is the truth (the host in state sync). |
| **Bundle** | Sharing one transport between several media sections. |
| **Candidate** | One possible `ip:port` a peer can be reached at (host, srflx, prflx, relay). |
| **Candidate pair** | A local candidate matched with a remote one; ICE checks them. |
| **CGNAT** | Carrier-grade NAT: an ISP-level NAT, often symmetric. |
| **Checksum** | A hash of simulation state, compared across peers to detect desyncs. |
| **Congestion control** | Reducing send rate when the network drops or delays packets. |
| **Consent freshness** | ICE's periodic checks that the remote peer still wants the traffic. |
| **DCEP** | Data Channel Establishment Protocol: opens channels in-band (RFC 8832). |
| **Delta compression** | Sending only what changed since a baseline the receiver has. |
| **Desync** | Peers' simulations diverging. |
| **DTLS** | Datagram TLS: encryption and authentication over UDP. |
| **Fingerprint** | Hash of a DTLS certificate placed in the SDP to authenticate the DTLS peer. |
| **Full cone / restricted / port-restricted / symmetric** | NAT behaviours (section 1.3). |
| **Glare** | Both peers sending an offer simultaneously. |
| **Head-of-line blocking** | A lost packet delaying later, already-received data on an ordered channel. |
| **Hole punching** | Both peers sending to each other simultaneously so each NAT creates a permitting mapping. |
| **ICE** | Interactive Connectivity Establishment: finds a working network path (RFC 8445). |
| **ICE restart** | Re-running ICE with new credentials on an existing session. |
| **Input delay** | Ticks between pressing a button and its effect, used to hide latency in lockstep. |
| **Interest management** | Sending a client only the state relevant to it. |
| **Interpolation** | Blending between two known snapshots to render in-between positions. |
| **Jitter** | Variation in packet delay. |
| **JSEP** | JavaScript Session Establishment Protocol: how offers and answers are used (RFC 8829). |
| **Lag compensation** | Rewinding the world on the host to judge a hit as the shooter saw it. |
| **Lockstep** | Everyone simulates identically from shared inputs and waits for all of them. |
| **mDNS candidate** | A host candidate hidden behind a random `.local` name. |
| **MTU** | Maximum transmission unit: the largest packet a path carries unfragmented. |
| **NAT** | Network address translation. |
| **Negotiated channel** | A data channel whose ID and options both peers set up in code, with no DCEP. |
| **Nomination** | The controlling ICE agent choosing the pair to use. |
| **Peer-reflexive** | A candidate discovered during checks. |
| **Prediction (client-side)** | Applying one's own input immediately, before the host confirms. |
| **Reconciliation** | Re-applying unconfirmed inputs on top of the host's authoritative state. |
| **Relay** | A server forwarding traffic (TURN). |
| **Rollback** | Predict, then rewind and resimulate when a prediction was wrong. |
| **SCTP** | Stream Control Transmission Protocol: message-oriented transport used inside DTLS. |
| **SDP** | Session Description Protocol: the text describing a connection offer or answer. |
| **Server-reflexive** | A candidate with the public address a STUN server saw. |
| **Signalling** | The out-of-band exchange of SDP and candidates; not part of WebRTC. |
| **Snapshot** | A copy of the (replicated) world at one tick. |
| **STUN** | Session Traversal Utilities for NAT: tells you your public address. |
| **Stream (SCTP)** | An independent ordered/unordered flow within an association; one per channel. |
| **Tick** | One fixed simulation step, numbered. |
| **Trickle ICE** | Sending candidates as found instead of all at once. |
| **TURN** | Traversal Using Relays around NAT. |
| **Ufrag / pwd** | ICE username fragment and password in the SDP. |

---

## 12. Further reading

**Standards (RFCs).** All are free at `rfc-editor.org` (for example `https://www.rfc-editor.org/rfc/rfc8445`).

| RFC | Subject |
|---|---|
| 8445 | Interactive Connectivity Establishment (ICE) |
| 8838 | Trickle ICE |
| 8489 | STUN |
| 8656 | TURN |
| 8866 | SDP |
| 8829 | JSEP: JavaScript Session Establishment Protocol |
| 8831 | WebRTC Data Channels |
| 8832 | WebRTC Data Channel Establishment Protocol (DCEP) |
| 8261 | Datagram Transport Layer Security (DTLS) Encapsulation of SCTP Packets |
| 8841 | SDP-based SCTP association negotiation (`max-message-size`, `sctp-port`) |
| 8842 | SDP offer/answer for DTLS and TLS |
| 9260 | SCTP (obsoletes 4960) |
| 3758 | SCTP Partial Reliability Extension |
| 6347 / 9147 | DTLS 1.2 / DTLS 1.3 |
| 4787 | NAT behavioural requirements for UDP |
| 7675 | STUN usage for ICE consent freshness |
| 6298 | Computing TCP's retransmission timer (the RTT smoothing the sketch borrows) |
| 5766 / 6062 | Older TURN specs, mentioned for context only |

**Articles and books (by name).**

- *Gaffer On Games* by Glenn Fiedler: "Fix Your Timestep", "Deterministic Lockstep", "Snapshot Interpolation",
  "Snapshot Compression", "State Synchronization", and "Networking for Game Programmers" series.
- "Fast-Paced Multiplayer" by Gabriel Gambetta (client-side prediction, server reconciliation, entity interpolation,
  lag compensation).
- "1500 Archers on a 28.8: Network Programming in an Early Real-Time Strategy Game" (Paul Bettner and Mark Terrano, Gamasutra /
  GDC 2001): the classic lockstep account.
- "Source Multiplayer Networking" (Valve Developer Community): interpolation, prediction, lag compensation in a
  commercial engine.
- GGPO by Tony Cannon (rollback netcode, with the library's documentation and his GDC talk "Fighting Game
  Netcode" notes); "Rollback Netcode" write-ups by the community, and the open-source GGPO and GGRS
  libraries for reference code.
- *Multiplayer Game Programming* by Joshua Glazer and Sanjay Madhav (book).
- *High Performance Browser Networking* by Ilya Grigorik (book; WebRTC chapter, free to read online).
- libdatachannel documentation, examples and `rtc/*.hpp` headers (the repository `paullouisageneau/libdatachannel`
  on GitHub), and `datachannel-wasm` from the same author.
- coturn's documentation for the TURN server.
- MDN Web Docs on the WebRTC API and "WebRTC connectivity" (the ICE, NAT, STUN, TURN overview).

I have deliberately given URLs only where I am sure of them (the RFC editor site and the GitHub path above); search for the
rest by title.
