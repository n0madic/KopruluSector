# Network play compatible with 1.17 (phase N)

Phase M ([phase-multiplayer.md](phase-multiplayer.md)) left several seats of one game in one process over a turn hub (`kp_hub.{h,c}`), the original's network branches under the multiplayer byte `0x672664` (fixture-verified), and no network: no transport, lobby, leave, drop or chat. Phase N ([ADR 0026](adr/0026-network-compatible-with-1-17.md)) adds network play that is compatible with StarCraft 1.17.0.1 itself: Koprulu speaks the original's "Local Area Network (UDP/IP)" provider byte for byte, so it plays with Koprulu and with the original game.

## Decisions (the user, 2026-11-17)

- **Compatibility with the original.** The transport is the original's: `storm.dll`'s network layer (SNet) over `standard.snp`'s UDP provider (`'UDPN'`). Out of scope: Battle.net (`battle.snp`), IPX, the modem and the cable providers, version 1.16.1, and resuming a saved game of a mixed lobby (Koprulu with the original: their saves differ; Koprulu answers "Save Game File Not Found" as the original does without the file).
- **The lobby is the original's screens:** gluConn, gluLogin, gluJoin, gluCreat, gluChat, the countdown, `timeout.bin` and `netdlg.bin`, with the lobby's messages in the turn stream as the [atlas](research/atlas/README.md) specifies them ([replay and network notes](research/replay-network-notes.md#network-play)).
- **The oracle is the original over an emulated Winsock.** The [full-game emulator](research/full-game-emulation.md) runs the real `storm.dll` and `standard.snp`; only `ws2_32` and `wsock32` are replaced, by a virtual LAN between emulator instances with a bridge to real UDP on the loopback. The packets themselves become goldens, and Koprulu is checked live against the emulated 1.17. This replaces phase M's "no SNet HLE".
- **The web and the internet were to go through `koprulu-relay`**, a virtual LAN over TCP and WebSocket that carries Storm's UDP datagrams unchanged (the last stage). TLS is a proxy's (Caddy or nginx) in front of the relay; the native clients use plain TCP. Revised on 2026-11-21 (below).

## Decisions (the user, 2026-11-21)

- **No relay for now.** The native programs (the desktops and the phones) play over the internet by the host's address: Koprulu's provider asks a given host for its game besides the broadcast ([N5](#n5-a-host-by-its-address-and-the-phones-done-2026-11-21)); the host forwards UDP ports 6111 and 6112, or the players share a virtual LAN (ZeroTier, Tailscale).
- **The web has no network play.** It cannot send UDP. A relay or WebRTC can come later (`TODO:` in `kp_netplay.h`).
- **Replays over the network and the viewers** (approved inline): Create Game's replay entry hosts the replay as 1.17 does; a viewer of a network game is Koprulu's own, on a UDP port of its own, a replay whose record grows, 60 seconds behind by default ([below](#replays-over-the-network-and-the-viewers-2026-11-21), [ADR 0027](adr/0027-network-game-viewers.md)).

## Layers

The remake keeps the original's split: `StarCraft.exe` → `storm.dll` (SNet) → a `.snp` provider → sockets.

1. `kp_core`: the simulation and its network branches; new, the sync command `0x37`'s inputs byte for byte (`ComputeSyncValue` `0x47a360`, the sprite visibility checksum `0x417540`–`0x417610`, taken inside the step after the first frame past a turn boundary) and the network players' state (`0x673818`; the drop flags `0x529042` stay with the game's network code, `KpNetGame`).
2. `kp_core/ui`: the screens of [P17](research/atlas/p17.md)–[P20](research/atlas/p20.md), [P24](research/atlas/p24.md) and [P27](research/atlas/p27.md), reading the network's state through host hooks.
3. `kp_app`: the game's network code of P24–P27 (turn manager, `0x05`/`0x37`, the lobby protocol, map transfer, chat, leaves).
4. `kp_app` (network): `kp_snet` (Storm's SNet, the API the executable calls) over the UDP provider `kp_snp_udp`, both pure state machines (datagrams and time in, datagrams and events out), over a transport: the system's sockets (`kp_net_sock`) or, in the tests, an in-process LAN (`kp_net_lan`; [N2](#n2-kp_snet-and-the-udp-provider-done-2026-11-17)). The game's network code runs them; on the natives Storm's pump runs on a thread of its own, as Storm's pump thread does, and a join does not block the main loop ([2026-11-27](#the-pump-thread-and-a-join-without-a-wait-2026-11-27)).
5. `tools/relay`: `koprulu-relay`, not built (the decisions of 2026-11-21).

## Stages

| Stage | Content | Status |
|---|---|---|
| N0 | `storm.dll`'s SNet and `standard.snp`'s UDP provider in the atlas (packages S02, U01) | done 2026-11-17 |
| N1 | the network oracle in the emulator: Winsock HLE, virtual LAN, the Multiplayer menus' driver, recordings | done 2026-11-17 |
| N2 | `kp_snet` and the UDP provider, the socket drivers and the in-process LAN | done 2026-11-17 |
| N3 | the lobby: screens, protocol, map transfer, network saves, the mixed lobby | done 2026-11-18 |
| N4 | the game over the network: `0x05`/`0x37`, `ResolveDesync`, leaves and drops, chat, the network menus | done 2026-11-18 |
| N5 | a host by its address (no relay: the decisions of 2026-11-21), the phones' local network | done 2026-11-21 |
| N6 | acceptance: a desktop and the phones over a LAN and by address, the mixed game with the emulated 1.17, the full CI, Linux, Windows (no web: the decisions of 2026-11-21) | done 2026-11-21 |

## N0: Storm's network and the UDP provider (done 2026-11-17)

The atlas specified the executable's side of network play in its second pass (2026-11-14). Storm's own network layer and the providers were left out (S01's six network imports the specified code calls, and Storm's internals). N0 specifies them from the disassembly, with an independent review of every entry, as the atlas did for the executable.

- **Inputs.** `storm.dll`'s Ghidra export (as for [S01](research/atlas/s01.md)) and a new one of the 1.17 install's `standard.snp` (439 functions; Ghidra 12.2, kept in the private workspace with the other analyses).
- **`standard.snp`'s providers** (`SnpQuery`, `SnpBind`): 0 IPX, 1 Direct Cable, 2 the single-player provider (identifier 0, no name, 1 player, 30 turns a second), 3 Modem, 4 Local Area Network (UDP/IP). The UDP provider's identifier is `'UDPN'` (`0x5544504e`) and its caps are: flags `0x00000003` (`SnpQuery` reports `0x20000003`, but Storm builds its record from `caps.dat`; it tests only bit 0 and its listing filter), messages of at most 504 bytes, a queue of 16, 256 players, 100,000 bytes a second, a latency of 50 ms, 8 turns a second and 2 turns in transit. The last two are the values phase M's turn hub chose. Its function table at `0x1d01b2e8` (0x70 bytes) holds 19 functions, four of them shared stubs Ghidra made no function of (`0x1d005d10`, `0x1d0036a0`, `0x1d006940`, `0x1d007990`).
- **Package S02** (`storm.dll`'s SNet module, `0x15020040`–`0x15028500`): the module's 112 functions, 36 of them S01's entries (revisited where S01 excluded them), 76 new.
  Written 2026-11-17 ([S02](research/atlas/s02.md), wire format in [storm-udp.md](formats/storm-udp.md)): 59 specified, 14 excluded (Battle.net, leagues, ladders, modems), 3 covered (`SReg` helpers). In S01, seven network imports went from excluded to specified (103, 105, 106, 112, 118, 133, 137) and seven gained detail; each changed entry waits for the review. What it found, from the static disassembly (no network path has run in the emulator yet):
  - **One provider datagram per Storm packet**, no compression, encryption or fragmentation, behind a 12-byte header: a checksum (mod-255, Fletcher style), the length, a sequence and a cumulative acknowledgement (per destination and class), the class, the command, the sender's ID (`0xff` before it has one) and flags (acknowledgement only, resend request, relayed).
  - **Four classes:** 0 control (connect, accept, ack, ping and pong, player info, join request, game info, the template that raises event 1, reject, leave `0x0B`, drop `0x0C`, new host, mode, ladder type), 1 messages and 2 turns (both in order per sender), 3 unordered datagrams (1.17 sends none).
  - **Reliability:** classes 0 and 1 resend their oldest unacknowledged packet per destination after a timer from the caps (306–311 ms over UDP). Turns are never resent by a timer: a seat missing a turn asks its sender and every other seat, and any holder relays it.
  - **Joining:** connect three times, accept, join request (name, description, password), then game info, the players, the ladder type, the template and the host's turns; the joiner gets the lowest free ID and starts at the host's count of sent turns.
  - **A leave is deterministic:** `0x0B` carries the leaver's count of sent turns, and every seat removes the leaver only after running all of his turns below it. So the game's `ProcessLeaveReasons` (`0x477da0`, after a received turn) handles it at the same turn everywhere, and replay command `0x57` is the same on every seat. A drop (`0x0C`) is each seat's own view, so it is not. When the host leaves, the remaining seat with the lowest ID becomes the host (`0x0D`).
  - **Threads:** the pump thread `0x15022780` runs at the highest priority on an auto-reset event; events reach the game outside Storm's lock.
- **Package U01** (`standard.snp`): `SnpQuery`, `SnpBind`, the UDP provider's code and the shared code it reaches (39 functions and the four stubs), and the 20 library functions it calls directly (Storm's imports, Winsock's, the static C runtime's). The IPX, cable and modem providers stay outside the atlas, like Battle.net.

  Written 2026-11-17 ([U01](research/atlas/u01.md), the "UDP provider" section of [storm-udp.md](formats/storm-udp.md)): 33 specified, 10 excluded (the provider's own game dialog, the address comparison Storm never calls, the performance counters StarCraft does not import, three stubs), 20 library. What it found, from the static disassembly and the install's `caps.dat`:
  - **Winsock 1.1** from `wsock32.dll` (ten functions by ordinal); `ws2_32.dll` only to turn off `SIO_UDP_CONNRESET`.
  - **Two blocking UDP sockets with `SO_BROADCAST`:** port 6111 for the game list, port 6112 for Storm's packets (one packet per datagram, as it is). No `SO_REUSEADDR`, so a second instance on one machine cannot bind 6112. A peer's address is a 16-byte `sockaddr_in` (port and IP in network order); the provider never learns its own IP.
  - **The game list:** datagrams to `255.255.255.255:6111` behind a 20-byte header (Storm's checksum, length, type, program ID, version, mode): 0 an advertisement (name, stat string, the 12-byte player record), 1 its withdrawal, 2 a request. An advertisement is broadcast when Storm advertises and sent to whoever asks; requests go out at most every 400 ms; a listed game expires after 10 s; a game of another program ID is not listed, one of another version is refused at the join (`0x85100079`).
  - **Threads:** one receiving thread on 6111, two on 6112 at the highest priority, each queueing datagrams of up to 504 bytes for Storm's pump.
  - **Risks for the remake's peers:** any receive error, a datagram over 504 bytes among them, ends that receiving thread for good; an advertisement whose strings run past its length makes the receiver ask for a negative allocation, which is fatal. A Koprulu peer must never send either.
  - **S02 confirmed:** the device list is empty (so `SNetInitializeDevice` stays excluded), no external messages (no event 4 over UDP), the latency of 50 ms; the game type over UDP is always 0.

**The review** (2026-11-17): an independent reviewer re-derived every entry of S02, U01 and the 14 changed entries of S01 from the disassembly, and checked the wire format on stage N1's recordings of the original's own traffic (20 games of two to four seats over the emulator's virtual LAN). 140 entries were confirmed and 13 corrected (S02 9, U01 1, S01 3); the atlas now has 6221 entries, all reviewed (`verify_atlas.py`: 0 errors).
- **Corrections that change the wire:**
  - a connect (control command 1) is never filed or acknowledged;
  - a turn request addressed to the receiver itself is resent with the current acknowledgement and a new checksum; only class 2 is relayed;
  - a missing turn's request carries the player's next turn as its sequence;
  - the ping of a silent peer runs for every present peer and is not resent while the pump thread waits without a timer;
  - control sequences start at 1 (messages at 0);
  - `SNetCreateLadderGame` (138) serves every provider, and its first advertisement goes out before mode bit 4, so list requests are answered with mode 0 until the first join.
- **Runtime confirmation** ([storm-udp.md](formats/storm-udp.md)): all 26,923 datagrams had a valid checksum and a length equal to their size (26,416 Storm packets on 6112, 507 list datagrams on 6111); every one of the 24 joins ran the documented handshake; a leave sent `0x0B` three times with the leaver's next turn; after a cut link each side asked for the missing turn every 50 ms and pinged once, and the game dropped the player about 48 s later, one survivor advertising itself as the new host. Idle pings came every 20 s; standalone acknowledgements left about 30 ms (classes 0 and 1) and 255 ms (class 2) after their packet.
- **Not exercised by the recordings:** the withdrawal of an advertisement and the shutdown's wake datagrams, the reject, drop and new-host commands (10, 12, 13), 13-byte turn requests and relays, class 3, the timer resends of classes 0 and 1 (every loss hit class 2), datagrams over 504 bytes. Their entries stay specified from the disassembly.
- **Open:** the join's loop of nine turn requests (16 of 20 games) is tied to the host's early turns arriving before the game info, by the packets' timing and the call log; the exact gap test was not traced instruction by instruction.

## N1: the network oracle in the emulator (done 2026-11-17)

The [full-game emulator](research/full-game-emulation.md#network-games-phase-n-stage-n1) runs two to four whole originals, each in a process of its own, over a virtual LAN: `hle/ws2_32.py` and `hle/wsock32.py` replace Winsock, `lan.py`'s coordinator keeps the clocks together by conservative rounds and routes the datagrams through a seeded switch (delay, jitter, loss, a cut cable), and `net.py` drives every player through the original's Multiplayer screens with its own inputs. `--bridge PORT` maps each emulated host's ports 6111 and 6112 to real UDP on the loopback, for the live checks of N2–N4. The recordings (`lan.pcap`, Storm's calls, the turns, the lobby's screens, the state dumps) stay in the private workspace; `tools/tests/test_emulator_net.py` checks the LAN and the driver.

- **The suite** ([results](research/full-game-emulation.md#network-game-results-stage-n1)): all 16 games were played: melee 1v1 to frame 2,001 (equal digests at every frame, the 9 state dumps equal in the shared simulation), Brood War 1v1, FFA of four, Team Melee, Top vs Bottom, the Use Map Settings ready room, Capture The Flag, map transfer, chat and whispers, kick, ban, the latency command, a network save and its load, a leave, a drop after a cut cable and a desync by a memory write. Two runs with one seed and 2 % loss gave byte-identical records.
- **What differs between two players' dumps** is only each instance's viewer data, which the atlas specifies (the megatiles displayed through its fog and their creep edges, tile flag `0x40000000`, the images' world x/y that the draw recomputes); the shared-state comparison leaves it out.
- **For N4, the sync command `0x37`:** bytes 2–4 (turn and schedule, the hash WORD) are equal on every player; the last three (`rec+3`, the low byte of `rec+8`, `rec+5`) are constant per player from the fourth turn on and differ between players (`98 6c 12` for the host, `00 00 0e` for the joiner in the 1v1). A byte-exact `0x37` needs each player's own values.
- **For N3, network saves:** each player loads its own copy of the save (with the host's copy the joiner is rejected with reason 2); a loaded game resumes one frame after the save but is not its continuation frame for frame (another RNG state at its first frame).
- **For N4, drops and desyncs:** a cut cable opens the timeout dialog on both sides, and its Drop Players runs `ResolveDesync` `0x47a630` and `SNetDropPlayer`(the other, `0x40000006`); a desync does the same without the dialog, two frames after the sync commands' hashes differ. In a 1v1 each side drops the other and plays on alone.
- **Open:** the meaning of `0x37`'s last three bytes and the cause of the loaded game's new RNG state; `--bridge` checked then only by a unit test (Koprulu joined through it in N2); a Brood War save (`.mlx`) and a banned player's second join not played; the drop game's idle timeout dialog runs about 40 s of wall time per virtual second (36 min for the game).

## N2: `kp_snet` and the UDP provider (done 2026-11-17)

Storm's network layer and `standard.snp`'s UDP provider, ported from the atlas's S02 and U01 entries as pure state machines, with their transports.

- **The layers** (`src/kp_app`, in `kp_app_core`):
  - `kp_net.{h,c}`: what they share. A provider address as Storm keeps it (Winsock's `sockaddr_in`, a player record's `+0x108`), Storm's checksum (`FletcherSum` `0x15021c50`, `ComputePacketChecksum` `0x15021ca0`), and `KpNetIo`, a provider's I/O (a send from one of its sockets, the millisecond clock).
  - `kp_snp_udp.{h,c}`: the provider `'UDPN'`. Socket A (port 6111) carries the game list: advertisements, list requests, stops, the list's ten-second expiry and the 400 ms between requests. Socket B (port 6112) carries Storm's datagrams. The functions are the slots of `SnpBind`'s table.
  - `kp_snet.{h,c}`: SNet over the provider. It has the exports StarCraft calls, with their arguments, results and Storm's error codes, and the pump thread's pass `kp_snet_pump`: it files what the provider received and sends acknowledgements, resends, turn requests and pings, and returns its next wait. `kp_snet_join_game` pumps the provider itself, as `SNetJoinGame`'s `PumpUntilControl` does, and waits through the host's sleep; since 2026-11-27 it is `kp_snet_join_begin`, then `kp_snet_join_poll` every 10 ms, the passes a driver that must not block makes itself ([below](#the-pump-thread-and-a-join-without-a-wait-2026-11-27)). Events go to the host's handler from the calls Storm dispatches them in.
  - The transports:
    - `kp_net_sock.{h,c}`: the system's UDP over POSIX sockets and Winsock. On the web it reports that there are no sockets (no network play there: the decisions of 2026-11-21).
    - `kp_net_lan.{h,c}`: the in-process LAN of the tests and the fuzz targets. It has hosts, a seeded delay, jitter and loss, and cut cables. A host's own broadcasts come back to it at once, as on Windows.
- **No loop provider.** The plan had a third provider for the tests (`kp_snp_loop`). Instead the UDP provider itself runs over the in-process LAN, so a Koprulu↔Koprulu test carries the bytes a 1.17 peer would get.
- **Several programs on one machine** (`kp_net_sock`'s map). Two programs cannot both bind port 6112, so the map gives each virtual host 10.0.0.k two real loopback ports, BASE+2k and BASE+2k+1, as the network oracle's bridge does. Koprulu's own games on one machine use the map too. A program the map does not hold, such as Koprulu against the bridge, binds two adjacent ports of its own; the bridge names it 10.0.1.n.
- **Where Koprulu differs from the original.** Only for inputs the original mishandles, and to bound the memory that forged addresses would grow; the headers list each case:
  - a datagram over 504 bytes is dropped (the original's receiving thread ends);
  - an advertisement whose strings run past its end is ignored (fatal in the original);
  - a short control command reads zeros past its end;
  - a handler that deletes the record being dispatched ends the dispatch;
  - `SNetReceiveTurns`'s slots outside 0–254 have no record (the original compares an id's low byte, so slot 256 + k takes player k's turn a second time);
  - at most 1024 remote records (`KP_SNET_RECORDS`; since 2026-11-21 a new address takes the place of the stranger heard least recently, and a datagram that fails the header's checks makes none), 16,384 filed packets (`KP_SNET_NODES`), 4096 queued datagrams (`KP_SNP_QUEUE`) and 256 listed games (`KP_SNP_GAMES`; an advertiser beyond them still takes its id, so the listed games keep the original's ids).

  Not ported: class 3 (`SNetSendDatagram`, `SNetReceiveDatagram`, which StarCraft never calls), Battle.net's name table and the performance counters.
- **Tests:**
  - `test_snet` (16 tests):
    - checksum vectors; the game list following the advertisements, within its bound;
    - on the in-process LAN: two seats in lockstep; four seats with 10 % loss, whose two runs of one seed are equal; a joiner entering a running game; messages in their order; a leave seen at the same turn by every seat; the host's leave, after which the lowest ID hosts; refused joins; a silent seat dropped; Storm's resend timers; garbage on port 6112 ignored;
    - on real sockets over 127.0.0.1: three seats (two of the map's hosts and a program outside it) list and join the game, play in lockstep and see a leave at one turn;
    - the live join (below), and the exports' errors.
  - `test_net_trace`: the replay of stage N1's recordings (below); `tools/tests/test_net_check.py` checks their converter on synthetic recordings.
  - The fuzz targets `udp` and `snet` ([ADR 0022's addition](adr/0022-turn-source-and-fuzzing.md#addition-the-networks-targets-phase-n-stage-n2)).
- **The replay of the oracle's recordings.** Stage N1's games were recorded again into `koprulu-private/emu/net-n2`: the suite's 16, a melee 1v1 of 120 frames and a 1v1 with 5 % loss (seed 7, 300 frames). The SNet log was extended for this:
  - each record has its order of entry (`seq`), and a call also its order at return (`end`);
  - Storm's passes are logged (the network thread's `pump`, SNetJoinGame's `join_pass`), with what each took from the provider and its clock reads;
  - a failed SNetReceiveTurns keeps its arguments and status words.

  `tools/net_check.py` turns each player into a golden (version 5, [golden-oracle.md](golden-oracle.md)). `test_net_trace` gives Koprulu's SNet and provider that player's inputs on the emulator's clock: the datagrams that arrived, StarCraft's calls with what ran inside them, and Storm's passes. **All 40 players of the 18 games replay with no difference** (on the host, under ASan and UBSan, and in wasm):
  - 22,893 datagrams sent, byte for byte and in order, each within 50 ms of the original's time;
  - every result and output of 1,150,955 recorded calls and passes, every wait a pass returned, and the 63 events.

  The games include the joins' handshakes, map transfer, chat, kick and ban, the latency command, a save and its load, a leave (`0x0B`), a drop after a cut cable (the turn requests, the pings, `SNetDropPlayer`), a desync and the lossy game's resends. Getting there showed four things the replay must model:
  - **The emulator's clock.** Each GetTickCount charges 50 µs before it reads the time, so a pass's reads advance its clock as they do in the emulator.
  - **The emulator's preemptions.** In a network game the emulator preempts the running thread every virtual millisecond at an API return (its second core for the background threads). A pass can therefore have gaps between its clock reads, in which the provider's threads answered game-list datagrams. The replay passes each gap too, and delivers the arrivals before its end (strictly before).
  - **Storm's command 6** (`0x15023660`, the player info) finds or creates the sender's record before it deletes it, so a record it creates reads the clock. `kp_snet` does the same.
  - **A failed SNetReceiveTurns still sends.** When a present player's turn is missing and its request is older than the gap, the call sends a resend request (flag 2), even though it fails with "no data". Hence golden version 5.
- **The live join** (2026-11-17). The emulated 1.17 hosted a game on the loopback bridge (`sc_emulator net MAP live --players Alpha@10.0.0.1:host --wait-players 2 --bridge BASE --realtime`). `KOPRULU_NET_BRIDGE=BASE kp_test test_snet live_bridge_join` then ran Koprulu on the system's sockets, outside the bridge's map:
  - Koprulu listed "Alpha", joined it through Storm's handshake as player 1 (the host's template arrived), and received 16 of the host's turns, sending one keep-alive turn (`05`) for each turn set, as StarCraft's lobby does;
  - the original saw the join (event 2), sent `'J'` and `'P'`, received 18 turn sets with Koprulu's keep-alive (status `0x70000`), and on Koprulu's leave got event 3 with reason 3.

  StarCraft's lobby protocol on top of this is stage N3's.
- **Fuzzing:**
  - 120 s a target found no crash, sanitizer report, leak or hang: `udp` 2,330,330 inputs, `snet` 1,732,668;
  - the full CI's 60 s found none either: `udp` 1,205,236 inputs, `snet` 929,937.
  - the full CI of 2026-11-22 (N4's score screen) found the harness's check too narrow: a player info whose id dword has high bits (0xff00) gave a present player's event of player 65280, outside the −1..255 the check took. Storm's command 6 `0x15023660` queues the dword whole too (its record takes the low byte), and StarCraft's `OnPlayerJoined` `0x4778e0`, like `kp_netgame`'s, ignores ids from 8 up, so `kp_snet` stays and the check exempts that event; the minimized input is kept (`tests/fuzz/regress/snet/player-info-id-dword`, from the synthetic seeds' mutations).
- **Builds and checks:**
  - `tools/ci.sh` with `KOPRULU_FULL=1` and the product passed in 2189 s: 735 C tests on the host, under ASan, LSan and UBSan and in wasm; 287 Python tests; the seven fuzz targets; the product's scripts;
  - GCC 15.2 in the Linux image (warnings as errors, and with the sanitizers): `test_snet` and `test_fuzz` pass;
  - mingw-w64 GCC 16.2: they pass under Wine, the socket test over Winsock included. mingw's GCC also caught a real fault: two tests read a join's error code in the same call that set it, and C leaves the order of arguments open;
  - the network sources compile for Android (NDK 29) and iOS without a warning;
  - `tools/boundaries.sh` passes.
- **The code review** (2026-11-17), all 16 findings fixed:
  - `kp_snet_receive_turns` gives no record to a slot outside 0–254, and a negative first slot no longer wraps its loop;
  - the provider gives every unknown advertiser its id before it checks the program or the list's bound, as the original does, in one walk of the list;
  - `kp_snet_new` requires the clock (the join's waits ran forever without it); the checksum leaves a packet below 2 bytes alone; the in-process LAN's jitter of `0xFFFFFFFF` no longer divides by zero;
  - the SNet log's dedup of polled calls leaves out every order field again (since `seq`, `t_us`, `depth` and `end` it never matched); filtering `net-n2`'s recordings by it drops 12,924 of 1,151,415 records and every player still replays with no difference. A NULL event handler is not hooked, and `net.py` imports the emulator only where it hooks it, so its pure parts run without unicorn;
  - `tools/net_check.py` keeps an index's other games only when the index is of its version, and `test_net_trace` fails a listed game of another version;
  - the tests read every output after the call that sets it, and `test_net_trace` decodes hex with `kp_hex_decode`.
- **Open:**
  - the network thread that runs the driver on the natives belongs to the game's network code (stage N4); `kp_net_sock` waits and reads, and its caller pumps (done 2026-11-27: `kp_netplay`'s pump thread, [below](#the-pump-thread-and-a-join-without-a-wait-2026-11-27));
  - the web has no transport (no relay: the decisions of 2026-11-21): `sockets_carry_a_game` is skipped there;
  - not checked against the original, since its recordings never reach them: the advertisement's withdrawal, commands 10, 12 and 13 (reject, drop, new host; they run between Koprulu seats in `test_snet`'s refused joins, drop and host's leave), the 13-byte turn requests and the relays. They follow the disassembly's entries;
  - the live join is a manual check: it needs the emulator, so CI skips it without `KOPRULU_NET_BRIDGE`.

## N3: the lobby (done 2026-11-18)

`StarCraft.exe`'s side of the multiplayer lobby and the screens before the game, ported from the atlas's P13–P14, P17–P21 and P24–P27 entries. Every byte the lobby sends is the original's, so a Koprulu seat hosts and joins the lobbies of Koprulu and of 1.17. The sub-stages: N3.0–N3.1 the lobby's protocol, N3.2 the map transfer, N3.3 the screens and the product, N3.4 the network saves, N3.5 the mixed lobby, the fuzz targets and the full CI.

- **The game's network code** (`src/kp_app`, pure state machines with no thread and no wait):
  - `kp_netgame.{h,c}` (`KpNetGame`): the lobby over a table of SNet calls (`KpNetCalls`: `kp_snet`'s, or a recording's) and the screens' hooks.
    - Creating and joining: the stat string (`BuildGameStatString` `0x46f470`, `ParseGameStatString` `0x46f6f0`, the checks of `0x46f8b0`) and the handshake after a join (event 1 with the template, `'K'`, `'J'`, `'P'`, `0x40`, `0x3e`).
    - The lobby state `0x672600` and its turn stream of lobby messages `0x3c`–`0x48` and `0x5b` (`ExecuteLobbyCommands` `0x476650`, `FlushLobbyMessages` `0x470460`), and the chat room's direct messages `'I'`–`'P'`: chat, whispers and the slash commands, slots, races, forces, swaps, computers, kick and ban.
    - The countdown (`max(2L+4, 24)` turns), the start information `0x48` with the seed (the host's `time(NULL)`), the Use Map Settings ready room's handshake (`0x54`, `AllPlayersReady` `0x475c80`), Storm's events and the leave reasons before the game.
    - The game a seat starts: `kp_netgame_game_setup` (the template, the slots and the races as `kp_start` takes them) and `kp_netgame_map_path` (`GetCurrentMapPath` `0x46b0b0`: a joiner's found or downloaded copy).
  - `kp_transfer.{h,c}`: the map transfer (fd.cpp): seven packet types in `'O'` messages, chunks of 128 bytes, 8 in flight, CRC-32. A download is saved only in the user's `maps\download\`, under a name ending in `.scx`, `.scm` or `.rep` with no path separator, drive or `':'`, and at most `KP_TRANSFER_MAX_SIZE` bytes.
  - `kp_netui.{h,c}`: the screens' `KpUiNet` hooks answered by `KpNetGame`, and `KpNetGame`'s hooks forwarded to the chat room; UTF-8 on the screens' side, the original's bytes on the network's. What the screens need from the files (`KpNetUiHooks`: Create Game's map, save and replay entries, this seat's copy of a saved game, the chat room's preview world) comes straight from whoever has them: the flow fills them once (`KpNetPlayConfig.netui`) and `kp_netplay` hands them over as they are (2026-11-29: until then `kp_netplay` forwarded each through a copy of its own, a fourth layer between the screens and the flow's files).
  - `kp_netplay.{h,c}`: the product's network. The connection screen lists "Local Area Network (UDP/IP)"; once chosen, `kp_snet` runs over `kp_snp_udp` on the system's sockets, and the flow pumps the sockets and Storm's timers each frame. `koprulu --lan-port PORT` moves socket A (B is the next port; a value outside 0..65535 is logged and 6111 kept), `--lan-map BASE:HOSTS:SELF` puts several of Koprulu's games on one machine (`kp_net_sock`'s map; a malformed one is logged and ignored). The web has no provider (the decisions of 2026-11-21).
  - The flow's transfer files (`kp_flow_transfer_io`): `FindLocalCopy` `0x441080` searches the user's maps folder, then the install's, as `FindFileByName` `0x499450` does (a folder's files in the file system's order, NTFS's, then its non-hidden subfolders; the name without case, the size and CRC-32 checked, `FileMatchesTransfer` `0x440fb0`), and `SaveDownloadedFile` `0x4418c0` writes `<user>maps/download/`.
- **The screens** (`kp_core/ui`):
  - gluConn: the providers in Storm's order, the requirements text gluAll gives `'UDPN'`, a provider's failure as network.tbl `0x53`;
  - gluJoin: the games of `SNetEnumGamesEx`, their details and the password;
  - gluCreat in multiplayer: the maps, the speed and the types, the game created by `CreateMultiplayerGame` `0x475040`;
  - gluChat (`kp_ui_lobby.c`): the twelve slot rows with their drop-downs, the force headers, the latency bars, the download percents, the chat, the game's labels, the map preview and the countdown. A leave's popup is modal: the room closes after its Ok, as `LeaveLobby` `0x450980` does;
  - the race ready room of a network game: `ReadyRoomPostLoad` `0x460c80` hides the artwork and Replay and arms the ready state; `FinishBriefing` `0x460a20` disables Start, shows "Waiting for other players" and sends the `0x54` (Cancel leaves Storm's game); `PollBriefingReady` `0x461120` answers 101 once every player is ready. A Use Map Settings game that resumes no save and plays no replay goes to that room (`PollLobby` `0x474f00`'s step 3); the room's result 14 goes to the provider's screen (`SetGlueStateFromProvider` `0x457e50`).
- **Network saves (N3.4):**
  - `kp_netsave.{h,c}` reads a multiplayer save (`.mlt`; Brood War's `.mlx`) as the lobby does. `ValidateSaveFile` `0x499750` checks the banner up to its `0x1a`, the tag, the header block's version 105 and the display name (the file's base name, at most 27 characters). `ReadSaveHeaderAndGameBlock` `0x499c50` reads the player table, the core block's fields the lobby uses (the saved lobby's slot types and races, the forces and their names, the map's size and tileset, the Brood War byte) and the local player. A save file is untrusted input: every read is bounded and a file is read only up to `KP_NETSAVE_FILE_MAX` bytes.
  - `KpNetGame` follows `InitJoinedLobby` `0x474c60`'s step 3 on every seat. The save is found by its ID (`find_save`: `FindMultiplayerSaveById` `0x4995e0`, then `LoadSavedGameByName` `0x498bd0`), and its header replaces the game's. Without the save the seat leaves the lobby with network.tbl `0x5f` "Save Game File Not Found".
  - The host rebuilds its slots from the save. A melee game uses `RebuildLobbySlotsFromSave` `0x479840`: the saved humans' slots open first, then the computers (as lobby computers), rescuables and neutrals, each holding its saved record. A team or Use Map Settings game uses `RebuildSlotsFromSaveSummary` `0x479ce0`: the saved lobby's slots in the template's teams or the saved forces, the defeated players' slots closed.
  - A join request carries the joiner's saved slot, record and RNG state. The host refuses another RNG state (reason 5) and places the joiner: in melee in the first open slot, in a team or Use Map Settings game in its saved slot. The joiner claims its saved record there (`AssignSavedSlot` `0x471a40`; a taken record refuses the join), and the records reach every seat in the start information `0x48`.
  - The Create Game screen in multiplayer lists the saves, which `LoadSaveEntryInfo` `0x45d5e0` describes (the map's title, the save's name, the players, the size and the tileset; gluAll 64–67 for an unreadable one). Ok creates the game from the save's header (`CreateGameFromEntry` `0x45bfc0`'s kind 1: no map read, no template check). `kp_flow_find_save` searches the user's maps folder as the original does: its files in NTFS's order, then its subfolders; a namesake found earlier wins.
  - The original's saves are listed only for the oracle (`KpAppFlags.original_saves`). The product resumes its own network saves with the network game ([N4](#n4-the-game-over-the-network-done-2026-11-18); its open items say why that does not work yet); a mixed save answers "Save Game File Not Found", as planned. `RestoreMultiplayerSaveSlots` `0x4790b0` runs at the game's start, so it is N4's too.
- **The product does not play the network game yet** (N3; N4 plays it). The chat room's start leaves the game (`AbortNetworkGame` `0x474e60`) and the join screen shows again.
- **Against the original** (the recordings of `koprulu-private/emu/net-n2`; `tools/net_check.py`'s goldens, version 7, add each player's map, lobby actions and preloaded files):
  - `test_lobby_trace` replays each player's lobby over an SNet that answers from its recording. Every SNet call the lobby makes must be the original's next one, with its arguments and data byte for byte; the events are dispatched inside the calls the original's were. All 40 players replay with no difference; the load's two find their saves among their preloaded files.
  - The screens: `tools/menus_check.py --player DIR` (`kp_oracle menus_replay`) takes each network player through gluMain, gluConn, gluLogin, gluJoin or gluCreat and gluChat with the original's input, with Koprulu's lobby behind the screens over the player's recorded SNet calls, gated by the run's clock (`kp_oracle_net.h`). The popups and the timers equal the original's for all 40 players. The captures were checked only for the screens before the chat room: the chat room's capture, whose dialogs the glue composed wrong, was skipped by the 640 × 480 check (found in N4). Since N4's composition 38 of 40 equal, all 40 since 2026-11-22: the two hosts that kick or ban (`kick` and `ban`'s Alpha) differed in 15 pixels, the "k" of the popup's Ok (colour 1, the glow's row; its "O" is colour 4's). The cursor went onto Ok seven 30 ms steps before the capture, and kp_ui's glow stayed 0: `UpdateFlcButtonHover` `0x4c8760` takes the cursor relative to the button's dialog (`0x4c29d0`) into the response rectangle, kp_ui took the screen's, which is the same only for a dialog at the origin (a popup lies at 140, 140). `DrawFlcButton` `0x4c8150`'s hover-only overlays do test the screen's cursor; kept (`test_kp_ui.popup_button_glows_under_the_cursor`). The replay runs the chat room's idle callback at the tick the room opened, as `RunModalDialog` `0x4c35c0`'s first pass does before it waits: the load's host locks its rows there (`LockLobbySlotControls` `0x451ad0`).
  - The offline glue is unchanged: `room_check.py`'s rooms, results and scores 57 of 57, the campaign's menus equal.
- **Koprulu with Koprulu:** `test_netgame` plays lobbies of whole stacks on the in-process LAN (`tests/c/kp_net_lobby.h`): four seats reach one start, also with 10 % loss; chat, whispers, races, a downloaded map, kick and ban, the Use Map Settings ready room. Every seat that starts has the host's seed, start information, slots and template, the same game setup, and plays its own map or the one it downloaded. Resumed saves of the test's own (melee, Use Map Settings, team): the host's rebuilt slots, the joiners in their places, the refusals (another RNG state, no save, a taken record, a closed slot), the saved records in every seat's start information.
- **The mixed lobby (N3.5):** Koprulu and the emulated 1.17 in one lobby over the network oracle's loopback bridge, to the same start. `tools/net_live.py` runs the emulator (`sc_emulator net --bridge BASE --realtime`) and Koprulu's live suite `test_net_live` together, on 1.17's "(4)Lost Civilization.scm":
  - `join`: the emulated host Alpha and joiner Gamma, Koprulu joining as Beta without the map. Koprulu lists the game, joins it, downloads the map from the original (the original's upload, Koprulu's download; byte for byte the file) and plays the lobby to the host's start;
  - `host`: Koprulu hosts a melee game as Beta. The emulated Alpha joins it without the map, downloads it from Koprulu (Koprulu's upload, the original's download) and starts on Koprulu's Start and start information;
  - the comparison: Koprulu's start (the suite writes it to `KOPRULU_NET_LIVE_OUT`) against each emulated player's, taken at `StartGame` `0x443f40` (`setup.json`, now with the seed `0x673934`): the seed, the template, the game header (all but its game ID and its player count, which a joiner takes from its game list's row at its join: Gamma joined at "2/4", Koprulu at "1/4"), the eight slot records (all twelve between seats of one role: a joiner leaves the four after them zero), and the map each seat plays. Both runs end in the same start (2026-11-18): the original's seed `0x386d43b5` in the join, Koprulu's `0x5f3759df` in the host; after Koprulu leaves Storm's game (its network game is N4's), the emulated players play on alone to frame 24 (the join's two with equal digests).
  - The emulator's spec gains the role `external`: a player it does not run, a live peer over the bridge (Koprulu). It hosts when no player has the host role, and the host and the joiners count it among the players they wait for. A host offers its map as `!<name>`, as the emulator's driver names its maps: the 1.17 install holds it under its own name, where a joiner's `FindLocalCopy` `0x441080` finds it and downloads nothing.
  - A manual check like N2's live join: it needs the emulator and runs in real time (about a minute a run), so CI skips `test_net_live` without `KOPRULU_NET_BRIDGE`. `tools/tests/test_net_live.py` checks the comparison.
- **Unit tests:** `test_hud.glue_chat_room_follows_the_network` and `glue_network_ready_room_waits_for_the_players` (the screens over a network of the test's), `test_flow.map_transfer_finds_and_saves_the_users_maps`, `test_chk`'s force names, `test_netgame.save_file_reads_back` (a save file of the test's own read back, every malformed and truncated form refused), `test_flow.network_saves_list_and_resume_by_id`.
- **Fuzzing:** the targets `lobby` (one seat's lobby with the screens' pass over an SNet that answers from the input, and a save file the lobby resumes) and `transfer` (the transfer alone), with seeds from Koprulu's own lobbies (`tests/fuzz/seeds/lobby`, a resumed save among them; `transfer`). The first runs found an upload request for a receiver past Storm ID 7; it is refused now, and the two inputs are kept in `tests/fuzz/regress`.
- **CI** (2026-11-18): `tools/ci.sh` with `KOPRULU_FULL=1` and the product passed in 2192 s after the stage's code review (`PYTHON` the private venv's, `KOPRULU_ORIGINAL` the full install with its `maps` folder, `KOPRULU_SCR` Remastered's): 754 C tests on the host, under ASan, LSan and UBSan and in wasm; 296 Python tests; the nine fuzz targets 60 s each with no finding (`lobby` 599,186 inputs, `transfer` 802,459); the product's scripts. The wasm build found two faults the host's clang had not: `strnlen` is POSIX, not C99 (`kp_net_text_len` in `kp_net.h` now), and the product's network helpers are unused on the web, which has no provider. GCC 15.2 in the Linux image (243 tests of the network, flow, HUD, fuzz and session suites) found a narrowing assignment chain in `test_netgame.c` and, in its C++11 check, a ternary mixing an enumeration with an `int` in `kp_netgame.c`; after the review's fixes its sanitizer build found one more ternary, `kp_transfer_progress`'s `uint8_t` against `0`, and now builds everything with no warning (the network suites pass under it). mingw-w64 GCC 16.2 under Wine passes the same suites (`test_net_live` skips without a bridge) after two fixes: `%zu` in the checks' formats (mingw's printf has none) and the transfer's folder test, which hid its folder by a leading dot, a hidden name only off Windows (`kp_t_hide` sets the attribute there).
- **Where Koprulu differs from the original:** only for inputs the original mishandles; `kp_netgame.h` and `kp_transfer.h` list each case. One more: the join request of a new game carries the RNG state of the last save this lobby read; the original's carries that of the last save header any screen probed (`0x6a5e40`), which the host of a new game never checks.
- **The map transfer's trust:** the protocol is the original's and Koprulu keeps it byte for byte, so a download is vouched for by the offer's CRC-32 alone and its data packets by no sender (the receiver is not told which seat the origin redirected to upload). A seat of the same game can therefore inject a file of the offered size and CRC-32 (a CRC-32 is easy to match). What bounds it: the size, name and folder checks (`kp_transfer.h`), the map loader's bounds (the `chk` fuzz target), and the host's kick. Koprulu ignores what the original does not check and no legitimate packet carries: a chunk acknowledgement or a stop from a seat other than the upload's receiver (`test_netgame.transfer_upload_obeys_only_its_receiver`).
- **Open:**
  - with N4's game: `RestoreMultiplayerSaveSlots` `0x4790b0` at a resumed game's start, the product's own network saves on the Create Game screen (done in N4);
  - the map preview's minimap image, the live slot's type when a slot opens, Storm's error popups (`ShowNetErrorMessage` `0x474a70`): done ([the remaining code items](#the-remaining-code-items-2026-11-21));
  - the race ready room's result 100 for the glue's exit (glue state 25), with a fatal network error: done (the same section).


## N4: the game over the network (done 2026-11-18)

`StarCraft.exe`'s side of the network game after the start, ported from the atlas's P24–P27 (the turn manager, the sync ring, the leaves, timeout.bin), P05 and P09 (the sync command's inputs), P14 and P20 (the in-game dialogs) entries. A Koprulu seat plays the game with Koprulu and with 1.17: its turns, sync commands, leaves and drops are the original's byte for byte.

- **The sync command `0x37`** (`kp_core/game/kp_sync.{h,c}`, `KpSync`): the ring of 16 records (`0x673f28`) a seat fills at its turn boundaries and the 7 bytes it sends after each of its turns. A record holds:
  - by the schedule {1, 2}, a hash of the units (`HashUnitState` `0x427520`) or of the resources with the random sequence and the frame, mixed each time with one row of the tile flags and the seat's vision (`ComputeSyncValue` `0x47a360`);
  - the minimap's statistics (`DrawMinimapUnits` `0x46d510`);
  - the sprites' visibility parities per row and the seat's checksum byte of the 14 rows from its view's top (`ComputeSpriteVisibilityChecksum` `0x417540`).

  The original takes the sprites' checksum in the draw after the turn's first frame. Koprulu takes it inside the step, with the view's first row from the interface (`KP_SCREEN_Y`), so a seat that draws late, twice or never still sends what the original would. Each sender's command is checked against the ring (`CheckSyncCommand` `0x47a510`, `CheckSyncVisibilityHash` `0x47a570`): the last three bytes are the sender's own view, which each receiver checks against its parities. `KpSync` is the seat's network state (`KpNetGame`'s), neither saved nor hashed.
- **The network players in the game** (`kp_game.h`, `kp_network.c`, `kp_commands.c`):
  - the network's player table `0x673818` by Storm ID (`net_state`: active, left), set at the start and marked at a leave;
  - `HandlePlayerLeftGame` `0x477a60` (`kp_network_player_left`): "%s has left the game.", or "%s was dropped from the game." for `ResolveDesync`'s reason `0x40000006`; then the player's defeat or drop, in a team game only when no human of its force is still active (`CountActiveHumansInForce` `0x4b2b50`);
  - the save command's lowest active Storm ID (`GetLowestActiveStormId` `0x4771e0`, `kp_lowest_active_storm`; phase M's `TODO:` there is closed).

  The table is the host's (neither saved nor hashed: a resumed game's comes from its lobby). The setup's Storm IDs of slots 8..11 are the seat's: a host has −1 from its map, a joiner its zeroed lobby slots, as in the original's `0x57eee0`. So they are out of the shared hash: `KP_SHARED_HASH_VERSION` 2, `KP_SAVE_VERSION` 6.
- **The turns** (`kp_netgame.{h,c}`; `KP_TURNS_NET`, the fourth kind of `KpTurns`; `kp_session.c`):
  - `kp_netgame_game_begin`, `RunGame` `0x445310`'s step 7: the Storm IDs' records and players of the started game, the drop vote cleared unless a save resumes (`ClearDropVote` `0x4775f0`), the sync ring reset with its first `0x37` queued (`SetGameLoopActive` `0x476e00`), the first turns sent (`SendTurns` `0x476500`). `kp_netgame_game_caps` asks the provider's turns per second again (`ComputeFramesPerTurn` `0x445470`).
  - `kp_netgame_game_turn`, `TurnManagerStep` `0x476c00`: the turns received (their leaves handled, `ProcessLeaveReasons` `0x477da0`); the overdue ones waited for (`WaitForLaggingPlayers` `0x47a810`, a state here, not a modal loop); the turns in transit topped up, each sent turn with its `0x37` and an empty one with the keep-alive `0x05`. Then the turn's commands as `ExecuteGameTurn` `0x4768a0` runs them: the Storm IDs from 7 down to 0, the leavers' `0x57` first (recorded for the replay, which plays it; a live `0x57` changes nothing), each sender's `0x37` checked and its keep-alive and sync commands counted. `ExecPlayerFlag` `0x473b60`'s `0x38` and `0x39` set and clear the flag `0x2` of the sender's network player when it is another seat and still active; `ExecVoiceSquelch` `0x473bc0`'s `0x3a` and `0x3b` do nothing. The game runs none of the four.
  - **A peer's turn is untrusted.** Two guards are Koprulu's, not the original's, and change no game between honest seats (found by a security review after the stage's commit):
    - a Storm ID without a record runs no game command, only its keep-alive, sync and latency. The original runs it under record 8 and reads past its eight-record tables. Before the guard, the core stopped the session (`selection: player 8`).
    - a chat command `0x5c` in a turn must name its sender's record. The original shows the text under any record that byte 1 names, so a peer could speak as another player. No seat sends its chat through the turns: it comes beside them and is recorded as `0x5c` (`kp_netgame_game_messages`).
  - `kp_netgame_game_turn_end`: `ResolveDesync` `0x47a630` when a sender was out of sync (in a game of two each side drops the other, as 1.17 does), the turn counter and `AdvanceSyncRing` `0x47a490`; at a poll, the minimap's statistics captured and the sprites' checksum requested (`PollTurn` `0x444cc0`).
  - The session (`kp_session_net_begin`, `kp_session_step`): the first turn is polled until it runs, then a turn runs every frames per turn, the frames between run without one, and none run while the turns are overdue. The turn, the sync ring and the frame are one guarded step. Local commands go into the outgoing turn (`QueueTurnCommand` `0x476c80`, `kp_netgame_command`).
  - Chat (`ReceiveMessages` `0x476b80`, `HandleChatMessage` `0x475b40`, `SendInGameChat` `0x473be0`): the lines come beside the turns (`SNetSendMessage`) and each is recorded as the chat command `0x5c`. A whisper is the in-game message of type 1; the slash commands are the lobby's.
  - The results (`ComputeGameResults` `0x477270`, without Battle.net): each Storm ID's win, loss, draw or disconnect, then the drops and the last human standing's win. The end: `EndGame` `0x443db0`'s `LeaveStormGame` `0x477e50` with `0x40000001`.
- **The screens in the game** (`kp_core/ui`):
  - the network game menu (`InitNetworkGameMenu` `0x47b4c0`, `GameMenuHandler` `0x47b5d0`):
    - Load is hidden;
    - Save shows only for the lowest active Storm ID outside a tournament or a replay, disabled during the save's cooldown;
    - Pause (`0x10`) shows for a human with pauses left, Resume (`0x11`) while the game is paused (neither in a replay);
    - Quit's label follows `InitAbortMenu` `0x47b140` and `RefreshQuitLabel` `0x47b270`;
  - the textbox's chat (`ToggleTextbox` `0x4b3bd0`, `SendTextboxChat` `0x4b3d60`): to everyone, to the allies (`BuildAllyRecipientMask` `0x442070`) or to the message dialog's choice, with the whisper's label (`FormatWhisperLabel` `0x4b3eb0`);
  - `msgfltr.bin` (`OpenMessageDialog` `0x441be0`): the chat's target `0x529040` (a slot or a team game's force, everyone, the allies);
  - `allyfltr.bin` and `teamfltr.bin` (`OpenAllianceDialog` `0x441b70`): the stances (`0x0e`) and the shared vision (`0x0d`);
  - `netdlg.bin` from the options (`OpenNetworkDialog` `0x46f990`): the latency command `0x55` (Low, High, Extra High latency);
  - `timeout.bin` (`kp_ui_timeout.c`; `InitTimeoutDialog` `0x47a960`, `TickTimeoutCountdown` `0x47ab00`, `RefreshLaggingPlayerList` `0x47aba0`):
    - the players without a turn, shuffled with the game's seed (`ShuffleDwordsWithGameSeed` `0x47a8d0`);
    - a countdown of 45 seconds, or 2 less than the last one had left when it closed less than 2 minutes before;
    - at the end, Drop Players, which runs `ResolveDesync`;
  - the score screen of a network game (`CaptureScoreRoster` `0x461e00`): every Storm player with its result, the computers, a team game's teams by their leaders.
- **The product** (`kp_flow.c`):
  - the chat room's start plays the network game with the host's seed and speed on the map the lobby plays, a Use Map Settings game after its ready room;
  - timeout.bin shows over a late turn, the first one too (the lobby's messages and the wait run before the game's first turn);
  - the result dialog and the score screen come from `ComputeGameResults`;
  - the game's end leaves Storm's game, and the provider's game list shows again. So does a start that fails (`AbortNetworkGame` `0x474e60`: Storm's game is left, not only the scene).

  Two processes on one machine, `koprulu --lan-map 42000:2:0` (and `:1`) `--headless` with scripts, play it (2026-11-18, the scripts not committed: the product's network scripts are N5's and N6's). One process hosts and the other joins through the screens. Each seat's worker is sent at tick 40, and at tick 400 both seats' `sim.shared` (new: the shared hash, `kp_shared_hash`) are equal.
- **Network saves** (N3's open item; `kp_netsave.h`, `kp_flow.c`):
  - **Where the saves go.** Every seat writes its own save to the original's place and name, `<user>maps/save/<name>.mlt` (`.mlx` with Brood War; `BuildSaveFilePath` `0x499f70`). Its ID is the save command's DWORD, the sender's `time(NULL)` (`KpFlowHost.date`). Every seat writes it at the end of the step that ran the command, as `ExecSaveGame` `0x472f50` saves within the turn: the session stops its steps there until the host has written it, so no seat's save is a frame later than another's. A save that comes after the game has ended is refused, never written as the profile's.
  - **The format.** The file is Koprulu's save (the KPF container of kind SAVE with the custom map's MAPC) with one more section, NETG: what the lobby needs, as `ReadSaveHeaderAndGameBlock` `0x499c50` gives it from the original's file. That is the game header (`WriteSaveTagAndHeader` `0x49a8e0`'s), the RNG state, the player table, the slot summary, the forces and the local record. `kp_netsave.h` has its layout (schema 1, 777 bytes, little-endian).
  - **The name is untrusted.** It is another seat's input, so it must name a file in `maps/save` and nothing else: `.` and `..` are refused, and the rest by the original's `IsInvalidFileName` `0x408300` (`ExecSaveGame`'s and `SaveGame` `0x498d20`'s check, `kp_transfer_name_valid`): control bytes, network.tbl's reserved characters and the DOS devices' names.
  - **Listing and finding.** Create Game in multiplayer lists the saves. The lobby finds each seat's own copy by its ID. The in-game save dialog lists them newest first.
  - **Resuming.** The lobby's open save is closed once the game has started (`CloseSaveFile` `0x498a50` from `RunGameSession` `0x467ba0`). The game's start rebuilds the map's setup from MAPC, runs `RestoreMultiplayerSaveSlots` `0x4790b0` (the lobby's slots back in the saved records; in a team game, a force's leader that lost its human handed to the force's lowest Storm ID, `GetForceLeaderSlot` `0x4b2930`) and loads the saved state before the first turn. The slots are restored again on the loaded game. Each seat plays the record that has its Storm ID. The product's own saves resume so since [2026-12-26](#a-network-save-resumes-2026-12-26).
  - **The original's saves.** The product lists the original's `.mlt` as unreadable (gluAll 66), and the original reads Koprulu's so too; the original's are read only for the oracle (`KpAppFlags.original_saves`).
- **The glue's composition** (found by the product's chat room, which showed black): the glue drew only the open list's last dialog as the screen. The chat room's map preview (`minimappreview.bin`) is that last dialog. Now every visible dialog that is not nested is composed at its own place, bottom to top, as `PaintDialogLayer` `0x4c4d90` and `BlitDialogToScreen` `0x4c5630` do (`kp_ui_glue_screen` names the screen). The oracle's `menus_captures` composes the same layers, and the script's `ui` dump names a dialog's role (`screen`, `layer`, `popup`). `RunModalDialog` `0x4c35c0`'s flag `0x80000000` (`KP_UI_CONSUMED`) now marks a modal popup, so the pointer's moves stop at it.
- **Against the original:**
  - `test_lobby_trace` replays each recorded player's game after its lobby over the recorded SNet: the game's caps, then a `KpSession` over `KP_TURNS_NET`. Every `SNetSendTurn` must be the original's byte for byte, its `0x37` among them, and so it is in every recording:
    - melee, Brood War, Free For All of four, team, Top vs Bottom, Capture the Flag, the Use Map Settings ready room;
    - a lossy LAN, the map transfer, chat, the latency command, a save;
    - a desync (net.py's memory poke: `ResolveDesync`), a drop (timeout.bin's Drop Players), a leave.

    The resumed games stop at their start: their world is the original's save, which Koprulu does not load (a mixed resume is out of scope). `RestoreMultiplayerSaveSlots` is checked on Koprulu's saves (`test_netgame.restored_slots_follow_the_original`).
  - **The score screen after a network game** (2026-11-22, the oracle's open item): the emulator's `score` record now carries `ComputeGameResults` `0x477270`'s results by Storm ID and the local result (`uilog.py`, read past the call at `0x461959`), and `tools/net_check.py`'s goldens, version 8, keep each player's score screen. `test_lobby_trace` builds Koprulu's score screen at the player's `SNetLeaveGame` from its own game (`kp_glue_score_data` with `kp_netgame_game_results`) and compares it with the original's: the results by Storm ID, the roster, the fourteen score arrays and the colours. The `leave` game was re-recorded for the results (its old `score` record had none); its Beta, the one recorded player whose run reaches the score screen (the leaver: Storm ID 0 won, 1 lost), equals the original's. A roster slot that `CaptureScoreRoster` `0x461e00` does not list keeps its type and Storm ID −1 (atlas P21), as the original's does; Koprulu's had 0.
  - **The menus continue after the game** (`tools/menus_check.py --player`): the game's records, from its first `tset` to the `score` record, are left out (the game is `test_lobby_trace`'s); the replay opens the score screen at the original's tick with the recorded data (`kp_oracle menus_replay`'s `score` line), compares its capture, and leaves it by the provider (`SetGlueStateFromProvider` `0x457e50`) to the menus, which go on with the original's input. `leave`'s Beta equals the original's score screen (`glue18-0.cap`) and the menus after it; a changed score array is caught.
  - **The emulator plays Koprulu's network replays** (`state_check.py --kind koprulu-net`, [golden-oracle.md](golden-oracle.md)), each to its end and equal at every step:
    - `test_netplay`'s lockstep games (`KP_NETPLAY_REPLAYS=DIR`): 402, 402 and 405 steps;
    - the mixed games' replays (below): 482 steps each.
  - **The mixed game** (`tools/net_live.py`, `test_net_live`'s game phase; `--frames`, default 480): after the same start (N3.5) every seat plays the game together. Koprulu's commands are a worker's move and a chat line. Each emulated player's turns are compared:
    - on every turn that all the room's players sent, the shared part of every player's `0x37` (the ring index and kind, the hash) is the same;
    - no `SNetDropPlayer` shows in its `snet.jsonl`: the original's own check of every sender's whole command found none out of sync.

    Koprulu checks its side: no sender out of sync, nobody dropped. It writes its replay, which the emulator then plays to its end, equal to Koprulu's playback at every step. Both runs pass (2026-11-18):
    - `join`, the emulated host Alpha with Gamma, Koprulu as Beta: seed `0x386d43b6`, 479 full turns of three players in each emulated log;
    - `host`, Koprulu hosting and the emulated Alpha joining: seed `0x5f3759df`, 239 full turns of two players.

    The emulated seats' own dumps are not compared with Koprulu's directly: the oracle's dump stands before an object step, not at a frame's end, which is where the session's are. Koprulu's dumps are compared through its replay instead.
- **Koprulu with Koprulu:** `test_netplay` plays melee games of whole stacks on the in-process LAN, a frame every 42 ms of the LAN's clock:
  - two seats with commands of each and a chat line: the shared hash is equal at every frame, also on a lossy LAN, and each seat's replay plays back equal to its game;
  - three seats, one quitting: every other seat sees the leave at one turn and plays on;
  - a seat whose state is poked: `ResolveDesync` drops it, and in a game of two each side drops the other;
  - a seat whose cable is cut: the other waits (timeout.bin), its countdown runs out, and Drop Players drops the silent seat;
  - a peer's foreign bytes in its turn: a chat line under the other seat's record (no game shows it), `0x38` (the other seat sets its flag; its own seat ignores it) and `0x3a`; both keep playing in lockstep;
  - a Storm ID whose record is emptied after the start: the other seat runs none of its commands and plays on.
- **Unit tests:**
  - `test_netgame`: `koprulu_save_reads_back` (NETG and the container, every malformed form refused), `network_save_keeps_the_lobby_part`, `restored_slots_follow_the_original`, `game_results_follow_the_original`;
  - `test_flow.koprulu_network_saves_list_and_resume`, and the resumed games of whole programs ([2026-12-26](#a-network-save-resumes-2026-12-26));
  - `test_hud`: `message_dialog_chooses_the_chat_target`, `alliance_dialog_queues_stances_and_vision`;
  - `test_kp_ui`: `network_menu_follows_the_lowest_storm_id`, `network_chat_goes_to_its_recipients`, `timeout_dialog_counts_down_and_drops`, `network_options_queue_the_latency`, `network_score_lists_the_storm_players`;
  - `tools/tests/test_net_live.py`: the mixed game's comparison.
- **The languages:** `allyfltr.bin`, `teamfltr.bin` and `netdlg.bin` open now, so `test_locale` measures them. They had 13 cuts in deDE, frFR and ruRU, fixed in `defs/l10n/locales.json` ([phase-l10n.md](phase-l10n.md)).
- **Open:**
  - Storm's pump on a thread of its own while a mission loads (`TODO:` in `kp_netplay.h`);
  - the race ready room's result 100, `PollTurn`'s pacing after a wait, the next glue after a network score, a team game's slots 8..11 in a replay's header and a ladder template's type: done ([the remaining code items](#the-remaining-code-items-2026-11-21));
  - the IME in the textbox (`TODO:` in `kp_ui_hud.c`);
  - `ComputeGameResults`' Battle.net draw of a game under 120 seconds (out of scope with Battle.net);
  - a loaded save's chat target and recipients start at 0, as the original's process does after its start;
  - `SNetGetNumPlayers` is approximated by the count of active players;
  - the in-game save list shows the files' names, not the header's `+0x99` names;
  - the resume of a network game in the product: done ([2026-12-26](#a-network-save-resumes-2026-12-26)), [without one of its players](#a-network-save-resumes-without-one-of-its-players-2026-12-26) too;
  - the frFR texts of the new dialogs have not been read by a native speaker;
  - `--seats` stays on the turn hub (`kp_hub.h`), so its seats have no leave, drop or chat. The plan moved the hub onto the network's turn manager; that is not done (`TODO:` in `kp_hub.h`: the seats as network games on the in-process LAN).

## N5: a host by its address and the phones (done 2026-11-21)

The plan's N5 was `koprulu-relay` for the web and the internet. The user decided on 2026-11-21 against a relay for now ([decisions](#decisions-the-user-2026-11-21)): the native programs play over the internet by the host's address, and the web has no network play.

- **A host by its address** (Koprulu's addition, [storm-udp.md](formats/storm-udp.md#koprulus-addition-a-host-by-its-address-phase-n-stage-n5)):
  - `kp_snp_udp_direct` gives the provider one host's socket A. Each game-list request it broadcasts also goes there, and one more as soon as the address is given. That is the original's request (type 2), which a 1.17 host answers to its sender as it answers a broadcast one, so nothing new goes on the wire.
  - The advertisement from exactly that address lists its game at that port + 1, the host's socket B under Koprulu's `--lan-port`; every other game keeps the original's port 6112. For 6111 the two rules agree. A Koprulu seat therefore joins a 1.17 host by its address too; a 1.17 joiner, which has no address to give, finds only what its broadcast reaches.
  - In a game of three or more the joiners talk to each other directly, as Storm's peers do: over the internet that passes most home routers (both sides send to each other) but not a symmetric or carrier-grade NAT. A virtual LAN (ZeroTier, Tailscale) avoids it and lets a 1.17 seat play too ([README](../README.md#network-play-over-the-internet)).
- **The address** (`kp_net.h`: `kp_net_host_parse`, `kp_net_ipv4_parse`; `kp_net_sock.h`: `kp_net_lookup_*`): a name or a dotted IPv4 address of letters, digits, `.`, `-` and `_` (digits and dots alone only as a whole a.b.c.d: a resolver reads "1.2.3" as 1.2.0.3), then `:` and socket A's port (1..65534; 6111 without one). A dotted address, or a text that is no address, is answered at once. A name goes to the system's resolver (`getaddrinfo`, IPv4 only: Storm's addresses are `sockaddr_in`) on a detached thread of its own, so a slow or unreachable DNS server stalls no screen: `kp_netplay_pump` takes the answer each frame, and a lookup given up meanwhile (a new address, the provider reset, the popup's Cancel) is freed by its thread once the resolver returns. The provider asks the host once its address is found; one with no address is only logged. The web resolves no name (no threads there).
- **Where it is given:**
  - the join screen's **Address** (`rez\gluJoin.bin`'s extend record 16 beside Create Game, `defs/ui/koprulu-dialogs.json`), shown only when the network takes an address (`KpUiNet.set_address`), so the oracle's screens stay the original's. It opens `koprulu\address.bin`, an edit popup in gluPEdit's layout over `pEPopup.pcx`, with the address the network keeps. The edit takes an address's characters only. Ok hands the text to the network: an empty one clears the address; one that is malformed or has no IPv4 address shows the popup's label 5 ("No host was found at this address.", hidden again once the address changes) and the popup stays. While a name is looked up the popup waits with Ok and the edit disabled (`KpUiNet.set_address`'s -1); the answer (`kp_ui_menus_address_found`) ends it as Ok or shows the label, and Cancel still works: the address is then dropped when its answer comes. The texts are in the four languages' overlay files;
  - `koprulu --lan-host NAME[:PORT]`, and the profile, which keeps the last address given (the CUST section, `PROFILE_SCHEMA` 11).
- **The phones' local network:**
  - Android: SDL's template has the `INTERNET` permission commented out, so the provider's sockets were refused there. `tools/native/android_app.sh` (template edition 6) now declares it and `CHANGE_WIFI_MULTICAST_STATE`, and patches `SDLActivity` with `kpMulticastLock`: the Wi-Fi multicast lock is held while the provider's sockets are open (`KpNetPlayConfig.lan_lock`, `kp_app_android_call`), since without it a phone may drop the broadcasts of the game list;
  - iOS: `NSLocalNetworkUsageDescription` for the local network's privacy prompt. Broadcasts need Apple's multicast entitlement, granted per app, which the build does not have: an iOS seat finds games by their address.
- **The web:** no network play (`TODO:` in `kp_netplay.h`); the main menu's Multiplayer stays the unsupported button it was.
- **Tests:**
  - `test_snet` (21 tests): `host_address_parsing` (the address's form, the dotted IPv4 form), `host_address_lookups` (a dotted address and no address answered at once, `localhost` by the resolver's thread, lookups given up while they resolve freed by their threads, none on the web), `host_by_address_ports` (the request at once and with each broadcast, the port rule, the ports refused), `host_by_address_without_broadcasts` (three seats on an in-process LAN whose broadcasts reach only their sender, `kp_net_lan_broadcasts`: the joiners list the game by the host's address, join it and play in lockstep), `sockets_reach_a_host_by_address` (two programs on the system's sockets, each the one host of its own map: the joiner lists the game only by the host's address on a port that is not 6111, joins it and plays in lockstep);
  - `test_hud.glue_join_address_asks_the_host`: Address only with the network's addresses; the popup with the network's address, the characters it takes, a refused address's label with the popup kept and the label hidden once the address changes; a name looked up: the popup waits with Ok and the edit disabled, a lookup without an address shows the label, a found one ends the popup, Cancel ends the wait and the later answer is dropped; Ok's address kept, Cancel's not;
  - `test_session.session_profile_custom_choices`: the host's address kept in CUST and the profiles of schema 10 without it;
  - the product's scripts `tests/scripts/net_host.kps` and `net_join.kps` (`tools/ci.sh` with an install that has its maps folder): two programs, each the one host of its own `--lan-map`, so no broadcast crosses; the joiner types the host's address by its name (`localhost:42000`, looked up while the popup waits) in the Address popup, joins, and both reach tick 400 with the same shared hash. The scripts' new name `address` and value `lobby.humans` (the network lobby's humans) are in [script.md](formats/script.md).
- **Data:** the converter's private golden `tests/golden/locale/converter.json` (recorded before stage C3) has each language's new `DLGS` and `POOL` digests (`koprulu\address.bin` and gluJoin's Address); the tables, scripts, subtitles, missions and glyphs are unchanged. A dialog's own record 0 (its name) takes no translation, so the overlay files translate only its controls. `scdata.tests.test_ui` knows the new dialog (`test_the_address_dialog_and_the_join_screens_button`).
- **Verified (2026-11-21):**
  - `KOPRULU_FULL=1 tools/ci.sh` with both installs, the product and the web (1,954 s): the suites on the host (779), under ASan and UBSan and in wasm, the fuzz targets, the Python tests (309), `net_host.kps` and `net_join.kps` with equal `sim.shared` at tick 400;
  - Linux in Docker: GCC 15 (the tools, the network suites, the sanitizer build) and Ubuntu 24.04's GCC 13 as in the hosted job (the C++ check, the network suites in public mode);
  - Windows: everything built with mingw-w64 (GCC 16), and `test_snet` (with the resolver's `localhost`), `test_hud` and `test_session` under Wine;
  - the Android APK (`tools/product.sh android debug`: the manifest's permissions, `kpMulticastLock` compiled) and the iOS Simulator app (`NSLocalNetworkUsageDescription` in its `Info.plist`) build;
  - the name's lookup off the main thread (after the stage's commit d83c1b60): the quick `tools/ci.sh` with the product and the web (942 s; `net_join.kps` looks up `localhost:42000` in 3 ms, equal `sim.shared` at tick 400), Linux GCC 15 (and its ASan build with the leak check: the lookups given up free themselves) and Ubuntu 24.04's GCC 13, mingw-w64's `test_snet`, `test_hud` and `test_session` under Wine (the Win32 thread), the APK and the iOS Simulator app; ThreadSanitizer over a scratch driver of 400 lookups started, polled and given up at random moments, with no report.
- **Not verified at N5 (N6 below):** a game between a phone and a desktop (no phone was attached: the Android multicast lock and permissions, iOS's local network prompt and a game by address), a game over the internet through a forwarded port, and a 1.17 host joined by its address (the request is the original's, the port rule the original's for 6111).

## N6: acceptance (2026-11-21)

The plan's acceptance without the web (the decisions of 2026-11-21): the product between a desktop and the phones over a LAN and by address, Koprulu with the emulated 1.17 by address too, the full CI, Linux and Windows. The user chose (2026-11-21) to settle the plan's native network thread by a measurement and to leave `--seats` on the turn hub.

- **A desktop and a phone** (the debug APK on a Galaxy Z Fold7 over Wi-Fi; the macOS product with the 1.17 install's data). Both programs ran scripts, and each game reached tick 400 with the same `sim.shared` on both sides:
  - the phone hosts (`net_host.kps`) and the Mac joins by the broadcast (`net_lan_join.kps`, new). The Mac's broadcast request reached the phone, which answers it only with the Wi-Fi multicast lock held (N5's `kpMulticastLock`). The map, a copy under a name the Mac does not have, went from the phone to the Mac;
  - the Mac hosts and the phone joins by its own broadcast, downloading the map from the Mac;
  - the Mac hosts on `--lan-port 42000`, which no broadcast reaches, and the phone joins by `--lan-host` with the Mac's address: listed at port 42001 (the port rule), map downloaded, the game played.
- **The iOS Simulator** (the product's `ios-sim` debug build on an iPhone 18 Pro simulator) joins the Mac's game by `--lan-host` on port 42000 and plays it: the shared hash is equal at every tick both sides logged (200, 460, 480, 500; the simulator draws slower and logs some of the others a tick late). Its network is the Mac's, so the real iPhone's local network prompt is not covered.
- **A phone has no maps of its own:** the APK carries none, so a phone's Create Game lists nothing until Play Custom's Import copies a map into the user's maps folder (the network's Create Game has no Import of its own). The checks put a map into the run's profile. A joining phone downloads the host's map as any joiner does ([README](../README.md#network-play-over-the-internet)).
- **The host waits for the map's distribution.** `net_host.kps` pressed Start 3 seconds after its room filled, which was enough only while both programs had the map: with a phone downloading it, the host showed the original's "The scenario map file is still being distributed." New script value `lobby.distributed` (`AllPeersHaveFile` `0x440ba0`, [script.md](formats/script.md); `test_flow.script_reads_the_network_lobby`): the host waits for it before its Start, and `net_lan_join.kps` waits for the game as long as the host may wait for the map. `test_flow.network_scripts_parse` parses the network scripts, `net_lan_join.kps` among them, which no CI step plays.
- **The load's stall (the plan's native network thread):** from the start (the lobby's last turn) to the game's tick 0, the main loop, which pumps Storm, is held about 0.2 s on the Mac and 0.3 s on the Fold7 (a melee map: the world's packs, the session), well inside Storm's one second of "heard recently" and its five of a join's wait; the games then ran 400 ticks in 26.8 s, the speed's own time. The thread was not needed then; it runs since 2026-11-27 ([the pump thread](#the-pump-thread-and-a-join-without-a-wait-2026-11-27)), so a longer load or a slow frame no longer holds Storm's acks and resends.
- **The map transfer's pace follows the frame rate.** The chat room takes one lobby message a pass (`ReceiveChatRoomMessage` `0x471860`, as the original does, which `test_lobby_trace` checks call for call), and Koprulu's glue makes one pass a frame. The original's modal loop makes about 790 a second (its recorded map-transfer game: 55,557 bytes in 9.0 s of the emulator's clock). So a transfer goes as fast as the slower seat draws: (2)Bottleneck's 68,376 bytes reached the Fold7 in under 15 s at 60 frames a second, and took about 55 s to the iOS Simulator. On the phone's first try they were still at 92 % after 33 s.
- **Koprulu joins the emulated 1.17 by its address** (`tools/net_live.py join-address`, `test_net_live:lobby_join_by_address`, new): Koprulu's sockets are the one host of a map of their own (`kp_net_world_bridge_open`'s `alone`), so its broadcasts reach only itself, and the emulated host is the real address `127.0.0.1` and the bridge's first port, as a 1.17 host over the internet is. Koprulu asks it there (`kp_snp_udp_direct`). The real `storm.dll` and `standard.snp` answer the original's request. The test checks that the game is listed at that port + 1. Then Koprulu joins, downloads the map and plays to frame 480 with the emulated host: the same start (seed, header, slots), 479 turns of both players' sync commands with the same shared part, nobody dropped. A game of two, since Storm hands each peer the others' addresses as the host sees them, the bridge's virtual ones, which a seat outside the map cannot reach. The mixed games `join` and `host` pass again on the same build (479 turns of three players; 239 turns of two).
- **Verified (2026-11-21):**
  - the full `tools/ci.sh` (`KOPRULU_FULL=1`, both installs, the product and the web) on the stage's start (9e4af038): 2,091 s, every check passed;
  - after the stage's changes: the quick `tools/ci.sh` with the product and the web, 1,132 s, every check passed (`net_host.kps` waits for `lobby.distributed`: 31 steps); `kp_test` with `test_snet`, `test_net_live` (skipped without the bridge), `test_script`, `test_hud`, `test_session`;
  - Linux in Docker: GCC 15 (everything built, the network, script, session and hud suites) and Ubuntu 24.04's GCC 13 (the C++ check, `test_snet`, `test_script`, `test_session`);
  - Windows: mingw-w64 (GCC 16), `test_snet`, `test_script` and `test_session` under Wine;
  - after the stage's code review (the two `test_flow` tests above, `KP_NET_LOOPBACK_IP` shared by the sockets and their tests): `kp_test` on the host (783 passed) and in wasm, Linux GCC 15 (`test_flow`, `test_snet`, `test_script`), mingw-w64's `test_snet` and the two tests under Wine;
  - the products: the Android debug APK on the Fold7, the iOS Simulator app, the macOS app (above).
- **Not verified:** a real iPhone (its local network prompt; broadcasts need Apple's multicast entitlement, so it joins by address), a game over the internet through a forwarded port, a game with the real 1.17 on a Windows machine (by hand, if the user wants it), the emulator's playback of the new `live-join-address.rep` (the mixed games' replays were played by the emulator at N4).
- **Open:**
  - the map transfer's pace (above): done, the lobby takes its messages up to 64 times a frame ([the remaining code items](#the-remaining-code-items-2026-11-21));
  - a phone hosts only a map imported through Play Custom (the network's Create Game has no Import);
  - a phone's Create Game with no maps opened in a folder named "replays" (seen once, not looked into);
  - from N4: `--seats` on the turn hub (the user's choice of 2026-11-21: kept, `TODO:` in `kp_hub.h`), Storm's pump during a load (measured above: not needed yet); the race ready room's result 100, `PollTurn`'s pacing after a wait, the next glue after a network score and the network game's turns' fuzzing done since;
  - the web's network play (the decisions of 2026-11-21).

## Review (2026-11-21)

A code review of the phase after N6, then its defects fixed with protections of the protocol, both asked by the user ([ADR 0026's addition](adr/0026-network-compatible-with-1-17.md#addition-the-review-of-the-network-play)). Each fix's test fails on the code before it, except where noted.

- **Storm's receiver** (`kp_snet.c`, the list in `kp_snet.h`, [storm-udp.md](formats/storm-udp.md#koprulus-receiver-who-may-send-what-the-review-of-2026-11-21)):
  - a host in no game stopped a running game with one command 8 or 6 (1 to 3 turns in 3 s instead of 300), and one relayed packet ran as the host's turn. The control commands and relays are now taken only from the addresses that may send them (`control_accepted`, `relay_accepted`, the join's address);
  - 16,384 datagrams of class 3 from one address filled the global bound of kept packets, and every later packet was dropped, turns included (0 turns in 3 s). The bound is now per record (`KP_SNET_PEER_FILED`, `KP_SNET_UNKNOWN_FILED`, those without an id together under half of `KP_SNET_NODES`), and class 3 is not filed;
  - `test_snet.strangers_cannot_steer_a_game` and `strangers_cannot_steer_a_join`. The socket driver reads at most 4,096 datagrams a pass (`DRAIN_MAX`), and the provider's own case-insensitive compare gave way to the shared `kp_net_casecmp` (`kp_ascii_casecmp` in kp_text.h since 2026-11-29).
- **The core in a network game** (`kp_commands.c`, `kp_selection.c`): the restart command 0x08 ended the game on every Koprulu seat (the original's `ExecRestartGame` `0x472e20` is single player's only); a targeted order past orders.dat and the control group 18 of record 7 stopped every seat by a refusal. In a network game the three are ignored; offline the refusals stay (`test_multiplayer.restart_and_past_the_tables_in_a_network_game`). Since 2026-12-26 a thirteenth unit for record 7's group 17 is refused and ignored in the same way, where it was written past the groups; everywhere else a full group's unit goes into the next group and the recent marks run on into the next record, as in the original (`test_multiplayer.control_groups_run_on_within_their_tables`).
- **A failed session** (`kp_flow.c`'s `net_failed`): a seat whose session stopped stayed in Storm's game without turns, and the others waited until `timeout.bin` dropped it. It now leaves at once and shows network.tbl's 0x51 on the error line (`test_flow.a_failed_network_game_leaves_storms_game`).
- **The lobby** (`kp_netgame.c`, `kp_transfer.c`):
  - a host's bad 0x48 made a joiner leave Storm's game, which freed the turn its walk went on reading. The walk now ends after a leave inside it (`storm_leaves`; `test_netgame.a_bad_start_info_ends_the_lobby_walk`, which only ASan sees fail on the old code);
  - any seat's 0x3c made the others outside the joined state leave as "unable": the sender is tested first (`a_joiners_start_does_not_stop_the_countdown`);
  - the host took race, team and force requests after its 0x48, so a modified joiner could start the host with other slots than the others; it takes them only until then (`the_host_takes_no_race_after_its_start_info`);
  - any seat could offer a file, and a failed save of it took even the host out of the lobby; only the host's offers count, and a departed seat's transfers all go (`transfer_takes_offers_from_the_host_alone`);
  - a transfer's name took `com1 .scm` and `lpt²` (Windows' device names), and a map name outside windows-1252 lost its characters on the wire. Such names are refused, and the offer's name has `_` for what windows-1252 lacks; a received name is converted to UTF-8 for its path (`transfer_names_follow_windows`).
- **The race ready room:** the session stood before the room, the original's game after it, so a player who left in the room stayed in Koprulu's game as a live player without "has left". At the room's Start a network game whose records changed is built again (`rebuild_network_game`, `kp_netgame_setup_changed`; `test_netgame.a_leave_in_the_ready_room_changes_the_records` checks the records, `ums_ready_room` that they stay without a leave, `test_flow.network_ready_room_builds_the_game_again` the flow's rebuild).
- **The text:** a name or a chat line lost what windows-1252 lacks, so a Cyrillic profile name was empty and Storm refused to create or join a game. `kp_text_to_legacy_or` puts `?` there (`KP_TEXT_LEGACY_DEFAULT`; `test_kp_ui`'s text test). A network save's name must be windows-1252, since the save command carries it and every seat writes its file under it: the save dialog shows network.tbl's 0x58 "Invalid character." otherwise (`test_kp_ui.network_save_names_are_windows_1252`); the save's file name is the name in UTF-8.
- **A network game's replay** named every human after the local player; the humans keep their setup's names and the header the game's name (`test_flow.network_ready_room_builds_the_game_again`).
- **A failing socket** logged every frame and spun during a join. The reads stop until the provider is chosen again, the player sees network.tbl's 0x51 once, and Storm's waits sleep (`kp_net_sock_sleep`; `test_flow.a_failing_socket_stops_the_reads`, the waits' sleep by reading).
- **`--lan-host`** longer than its 63 bytes is refused instead of cut.
- **Withdrawn:** the network error latch is cleared at each connection screen, as the original's at the main menu; Koprulu's lobby is made again there, and every way to the game list passes it.
- **Verified (2026-11-21):**
  - `kp_test` with the install's data: `test_snet`, `test_netgame`, `test_netplay`, `test_multiplayer`, `test_flow`, `test_kp_ui`, `test_hud`, `test_net_trace` and `test_lobby_trace`, 324 passed (the trace goldens unchanged: no honest datagram changed); the C++11 check;
  - `test_netgame`, `test_multiplayer` and `test_snet` under ASan and UBSan (65 passed);
  - Linux in Docker, GCC 15: every target built, `test_snet`, `test_netgame`, `test_multiplayer`, `test_kp_ui`, `test_net_trace` and `test_lobby_trace` in public mode (148 passed); Ubuntu 24.04's GCC 13 as in the hosted job: every target built without a warning, `test_snet`, `test_netgame`, `test_multiplayer`, `test_session` and `test_netplay` in public mode (112 passed);
  - the quick `tools/ci.sh` with the full install, the product and the web (1,077 s, every check passed): the suites on the host, under ASan and UBSan and in wasm (794 each), the Python tests (309), the product scripts and the web's replay script.
- **Open:** not run on Windows and iOS; a flood of forged connects faster than a join's round trip still keeps a joiner out, which the 1.17 wire cannot prevent ([the eviction's limit](#the-menus-and-the-tests-2026-11-21)); the rest closed after the review.

### After the review (2026-11-21)

Three issues the review's report named, fixed at the user's request:

- **A save's name in a multiplayer game without the network** (`--seats`). The save dialog chose the name's encoding by the menus' multiplayer, which `--seats` never sets, so its command carried UTF-8 through the hub's dispatcher, whose split takes a name only with its NUL within 0x1c bytes (`ValidateNetString` `0x476e20`): a name past 27 bytes (14 Cyrillic letters) was dropped with the rest of that seat's turn. The encoding now follows the game (`dispatched_name`: the menus' multiplayer or the game's), and the flow names `--seats`' profile file in UTF-8. A single player's name stays UTF-8: its command runs as queued, and the recorder never writes a save or a load (`RecordCommand` `0x478340`'s table), so the review's report wrongly placed the issue in single player's replays. Tests: `test_kp_ui.network_save_names_are_windows_1252` (a multiplayer game no menu chose), `test_flow.seats_keep_their_consoles` (a save command in windows-1252 through the hub, the profile's name in UTF-8).
- **The fuzzing of a network game's commands** is permanent: the `commands` target runs each input in its scenario's single player game and then in its network game (the game's multiplayer), where a refusal is a finding ([ADR 0022](adr/0022-turn-source-and-fuzzing.md#stage-t2-fuzzing)). A first bit of the input choosing the network game kept few such inputs (170 of 4,718 after 5 minutes: libFuzzer keeps an input only for new coverage), so a refusal found in single player was seldom tried in a network game. `test_fuzz.data_seeds_run` runs the seeds through both (the three orders past orders.dat refused in single player, ignored in the network game).
- **The documents' links:** 13 links named a heading renamed since (the N2 stage's, `script.md`'s, `packs.md`'s cinematics) or a file removed (the viewer's README, the speech's `MSND`, the pack minimums). They point to the current place, and `tools/doc_links.py` (a step of `tools/ci.sh`, its tests in `tools/tests/test_doc_links.py`) checks every tracked document's relative links and headings by GitHub's anchors.
- **Verified (2026-11-21):** `tools/fuzz.sh commands` for 300 s with each input in both games: 46,010 inputs, no finding, the only refusals single player's orders past orders.dat (70); `test_fuzz`, `test_kp_ui`'s save names and `test_flow.seats_keep_their_consoles` under ASan and UBSan; Linux GCC 15 (`test_kp_ui`, `test_fuzz`, `test_flow`, `test_session`: 201 passed); the quick `tools/ci.sh` with the full install, the product and the web (1,198 s, every check passed: the suites 794 on the host, under the sanitizers and in wasm, the Python tests 312, the new links step).

### The menus and the tests (2026-11-21)

The review's open items, at the user's request:

- **The menus reviewed:** `kp_ui_lobby.c`'s game list and slot code and `kp_ui_timeout.c`; no defect found.
- **Forged addresses and the remote records.** Storm makes a sender's record before it checks the header and allocates records without a bound; Koprulu's bound of 1,024 records let datagrams from forged addresses fill them, after which a joiner's connect found no room (error `0x4d0`) though a running game's turns went on. A datagram that fails the header's checks (its length, class, checksum) now makes no record, and once 1,024 are kept a new address takes the place of the stranger heard least recently: a record with no player id and no dropped player's old id, not the record being dispatched, not the join's host, one that has not started a connection before one that has. Only when every record is a player's is a new address's datagram dropped. No honest datagram changes: the trace goldens are unchanged. `test_snet.forged_addresses_cannot_keep_a_player_out`: 500 refused datagrams make no record, 2,024 valid ones from as many addresses fill the 1,024 records, and a third seat still joins (both checks fail on the old code). [`storm-udp.md`](formats/storm-udp.md#koprulus-receiver-who-may-send-what-the-review-of-2026-11-21), the departures in `kp_snet.h`.
- **The eviction's limit** (named by an automated security review of the commit): a joiner's record is a stranger from its connect until the host reads its join request, so more than 1,023 forged connects in that round trip (tens of thousands of datagrams a second, held as long as joins should fail) still evict it. The bound alone took 1,024 datagrams every 50 s; the other policies weighed (evicting the newest, refusing when full, a bound per address prefix) each make it cheaper, and the 1.17 wire does not authenticate a sender at all. Written down in `kp_snet.h`, [`storm-udp.md`](formats/storm-udp.md#koprulus-receiver-who-may-send-what-the-review-of-2026-11-21) and [ADR 0026](adr/0026-network-compatible-with-1-17.md#addition-the-review-of-the-network-play); no code changed.
- **The fixes verified by reading only now have tests:**
  - `test_flow.network_ready_room_builds_the_game_again`: the flow's own network game (its KpNetGame over a Storm of the test's that hands this seat's turns back, the lobby's records of protoss01's scenario with Use Map Settings, this seat and a peer both humans) started at the menus' end in the Protoss ready room; the replay's header has the game's name and each human the lobby's name; the peer removed by Storm (event 3) in the room, the room's Start builds the game again without it and the console comes at once; without a leave the room's game goes on with the peer. Disabling the rebuild, the header's name or the humans' names each fails it;
  - `test_flow.a_failing_socket_stops_the_reads`: the flow's network with the UDP provider on two free ports, socket B's descriptor replaced by one that is no socket: the failure is logged and told (network.tbl's 0x51) once over 60 frames, and choosing the provider again reads again (the old code logged 61 times). POSIX only (the descriptor replaced by `dup2`); Storm's waits sleeping after the failure (`kp_net_sock_sleep`) stay verified by reading, as a join's waits take Storm's real timeouts.
- **Verified (2026-11-21):** `kp_test` with the install's data: `test_snet`, `test_net_trace`, `test_lobby_trace`, `test_netgame`, `test_netplay`, `test_fuzz` and `test_flow` (134 passed, the trace goldens unchanged); the network suites under ASan and UBSan (54 passed); Linux in Docker, GCC 15 (`test_snet`, `test_flow`, `test_net_trace`, `test_lobby_trace`, `test_netgame` in public mode: 118 passed) and Ubuntu 24.04's GCC 13 (every target built without a warning; `test_snet`, `test_flow`, `test_netgame`, `test_session`: 156 passed); the quick `tools/ci.sh` with the full install, the product and the web (901 s, every check passed: the suites 797 on the host, under the sanitizers and in wasm, the Python tests 312, the documents' links).

### The remaining code items (2026-11-21)

The open items of N3–N6 that need no other machine, at the user's request:

- **The lobby's map preview** (`LobbyMapPreviewTimer` `0x450640` → `InitGameWorldForLobbyPreview` `0x443850`): the chat room's minimap shows the map once every peer has it. `kp_core`'s `kp_preview.{h,c}` builds the preview world from the scenario's melee sections (DIM, ERA, MTXM, THG2's units, UNIT without the start locations and the template's starting-units filter `0x469600`, `kp_template_unit_excluded`) with the players 8..11's units newest first; `kp_app`'s `kp_map_preview.{h,c}` loads the map's CHK and tileset for it; the minimap (`kp_ui_minimap_preview_world`) maps the tileset's colours to the glue's palette by `FindNearestStaticColor` `0x4666c0` (the cycled indices left out), draws the neutral units only (`DrawNeutralMinimapUnits` `0x46e5b0`: resources in their colour, the rest by `tminimap.pcx`), no view rectangle, a frame of W+2 × H+2, and its close (`MinimapDialogDestroy` `0x46dc80`) puts the size back to 128. A map that does not load is `ReportNetError` 0x61, fatal (`KP_NETTBL_MAP_LOAD`). Departures, in `kp_preview.h`: the units stand at their CHK points (`CreateUnit`'s placement checks left out), no regions are built, a colour mode other than 0 draws the enemy colour. Tests: `test_hud.glue_chat_room_previews_the_map`, `test_chk.a_maps_preview_world`, `test_flow.a_lobby_map_preview_goes_through_the_flow`.
- **Storm's error popups** (`ShowNetErrorMessage` `0x474a70`, `kp_ui_menus_net_report`): over an open glue dialog the report shows at once, network.tbl's string and Storm's detail in `rez\gluPOkSplit.bin` (`ShowGlueMessageBox2` `0x456fb0`) or the string alone in `rez\gluPOk.bin`; with no dialog open it is deferred with its detail (`StoreDeferredNetError` `0x4748d0`, `FlushDeferredNetError` `0x474980`); in a game see the fatal dialog below. A fatal report asks for the glue's exit (`RequestGlueExit` `0x457cf0`, glue state 25): once its popup is closed, `GlueExitHook` `0x458440` ends the screen with -1 and the main menu follows (`kp_ui_menus_glue_exit`); the race ready room answers 100 (`PollBriefingReady` `0x461120`). Tests: `test_hud.glue_fatal_network_report_exits_the_glue`, `test_flow.a_fatal_network_error_returns_to_the_main_menu`.
- **The live slot's type** (`LayoutLobbySlots` `0x451b50` in a replay's lobby): a network glue slot that is neither a human nor closed becomes open in the network's records too (`KpUiNet.lobby_open_slot`; `test_hud.glue_chat_room_follows_the_network`).
- **The map transfer's pace:** the chat room's pass, and with it a message, ran once a frame, the original's modal loop about 790 times a second (its recorded transfer under the emulator). `kp_ui_lobby_idle` now passes up to `KP_UI_LOBBY_PASSES` (64) times a frame, until a pass takes no message: 3,840 a second at 60 frames, a frame's work still bounded under a flood (`test_hud.glue_chat_room_takes_its_messages_as_they_arrive`).
- **`PollTurn`'s pacing after a wait** (`PollTurn` `0x444cc0`, `kp_clock_after_wait`): when a turn comes after a wait under 100 ms, the next step is half a step later; after a longer one, half a turn from now (`0x6663f8`). The session keeps the wait's start (`net_waiting`, `net_wait_start`; `test_netplay.a_turn_after_a_wait_paces_the_next_step`, `test_session.clock_after_a_turns_wait`).
- **The next glue after a network score** (`RunScoreScreen` `0x461940` in multiplayer): Ok goes back by the provider (`SetGlueStateFromProvider` `0x457e50`, the provider's menu the flow already had since N4), the glue's exit to the main menu.
- **The fuzzing of a network game after its start:** the target `game` (`tests/c/kp_fuzz_game.c`) runs one seat's network game over a Storm that answers from the input: the turns and messages Storm hands it (the peer's chat, timed lines and refused types), the seat's own commands and chat lines (slash commands included), failing calls, the turns in transit, the clock and `timeout.bin`'s Drop Players, frame by frame through the session's `KP_TURNS_NET` as the product runs it. Each input starts from a snapshot of the seat after its first turn, Storm's turns in transit included. Its findings: a send past the provider's message size, the outgoing turn or the turn's list past their bounds, and a stopped game. With the echo (a flag), Storm hands the seat's own turn back and a keep-alive as the peer's: a copy of the seat's turn would carry its sync command, whose visibility bits are its player's, and the check rightly marks the peer out of sync (the first version did so, 43 drops in 96 frames). Six synthetic seeds (`tests/fuzz/seeds/game`); `test_fuzz.game_seeds_reach_their_paths` checks that each reaches its path (the frames run, the lines taken and sent, the peer dropped by `timeout.bin`, a failing receive or send fatal), `kept_game_inputs` runs the kept inputs. `tools/fuzz.sh game`: 57,413 inputs in 120 s under ASan and UBSan, no finding.
- **A team game's slots 8..11 in a replay's header:** no change. The emulated 1.17's records `0x6726c8` at `StartGame` have them empty (the slot its index, Storm ID -1, the rest 0) in every network game of N1's suite, Team Melee, Top vs Bottom and Capture The Flag among them, and so do 18 of the 25 public replays' headers (6 are all zeros, likely another tool's), as `kp_rep_header` writes them; the `TODO`'s guess that a team game keeps forces there is refuted. One public Battle.net replay of 2009 (`team_ctf_090718_231811.rep`) has forces 1 and 11 in records 8 and 9, not explained (`test_kp_rep.team_games_header_leaves_8_to_11_empty`).
- **A ladder template's type** (`CreateMultiplayerGame` `0x475040`): a template of types 0x11..0x16 (`0x447ed0`) passes `SNetCreateLadderGame` the DWORD at its list entry's path + 0x124 (`FindTemplatePath` `0x447b10`) instead of the tournament byte's 0, 1, 3 or 5. `AddTemplate` `0x447850` allocates the entry zeroed (`SMemAlloc` flags 8) and fills that DWORD only from `ParseServerTemplates` `0x447220`, which only `battle.snp` calls, so a `templates.lst` template's is 0 (`test_netgame.ladder_type_follows_the_template`).
- **The items' review:** a map side the minimap's layout does not name (`LayoutMinimap` `0x46d850` handles 64, 96, 128, 192 and 256 and keeps the previous size otherwise, kp_start takes any side up to 256) laid the preview out by the last game's size and read past the preview's W×H megatiles; the preview now starts from the 128×128 its close leaves (`MinimapDialogDestroy` `0x46dc80`), and the minimap's cells read no megatile past the array's count (`test_hud.glue_chat_room_previews_the_map` with a 48×48 map after a 96×96 game, under ASan too). A wait's pacing leaves the clock's accumulator below 0, which drew the sprites a step back; the interpolation's alpha now stops at 0 (`kp_clock_alpha`; since 2026-12-05 there is no interpolation, issue #10, and the accumulator only times the next step). The game target names a provider's caps that fail, and the UI's exit codes have one family (`KP_UI_EXIT_*`, `kp_ui.h`).
- **The fatal dialog in a game** (2026-11-21, `ShowFatalErrorDialog` `0x43ec00`..`0x43f090`, `kp_ui_fatal.c`): in a game with the console open, `ShowNetErrorMessage` shows the report at once in `rez\dlgFatal.bin`, run modally over the game: network.tbl's string in control -10, the detail in -20 (a report that is not fatal has none), its background black with two outlines in UI colour 16 and OK's outlines white while pressed (`DrawFatalDialogBackground` `0x43edb0`, `0x43ed10`, `DrawFatalDialogText` `0x43ee70`); the placement and the targeting are cancelled and the modeless dialog closed before it, the cursor locked and the default accelerators set under it (`InitFatalDialog` `0x43ee90`, `DestroyFatalDialog` `0x43ef40`). The flow pauses the session's clock while it shows (`kp_ui_fatal_shown`, `KpFlow.game.fatal_held`): no step under it and no time to catch up after it, as the original's modal run. A fatal report's exits (`RequestGameExit` `0x444e00(4)`, `RequestGlueExit`) come at its OK, so the main menu follows with nothing deferred. With no dialog open the report is deferred as before. Not ported: the cursor's clip to the dialog (`0x4ce850`, the host's system cursor) and the swap of the current player `0x508d44`/`0x508d48` around it. Tests: `test_hud.glue_fatal_network_report_exits_the_glue`, `test_flow.a_fatal_network_error_returns_to_the_main_menu` (the game's frame stays while it shows). Checked: the dialog's bitmap from the test (the string, Storm's error and OK); not seen in the running app, which needs a Storm failure in a network game.
- **Still open:** the preview's image has no click procedure (`0x508c50`): closed on 2026-11-22, no press reaches it ([the last small items](#the-last-small-items-2026-11-22)).

## Replays over the network and the viewers (2026-11-21)

The user's three items: the players' vision in a replay, a replay hosted in the network lobby, and a viewer of a network game; the designs of the last two approved inline ([ADR 0027](adr/0027-network-game-viewers.md)).

- **The pick by the replay's vision** (`0x67cc84`, `0x67cc88`): in a replay the pointer picks a unit by the replay's vision and its reveal, not the local player's; the selection filter keeps the local player's ([phase RP](phase-replay.md#rp3-as-built); `test_hud.replay_picks_by_its_vision`).
- **A replay hosted in the lobby** (`CreateGameFromEntry` `0x45bfc0`'s kind `0x80`):
  - Create Game takes a replay of a network game. Its game header and seed record become the lobby's, and the replay flag `0x67cc90` is set; a single-player replay, whose seed record is not the lobby's `0x48`, is refused. Joiners receive the `.rep` by the map transfer and list it as a replay (`kp_flow_entry_replay`, `KpNetReplayEntry`).
  - Every seat's session is the replay over the network's turns (`kp_turns_net_replay`): the record's commands of a frame run before the turn is polled (`FeedReplayCommands` `0x4769b0` first in `RunPendingFrames` `0x444e30`), and while the playback is paused at its end the turns are still polled.
  - The live turns pass the filter `0x47636c`: the keep-alive, pause and resume, the sync and `0x38`–`0x3b`, latency and the replay speed `0x56`. The first other command ends the buffer, as `0x476352` never advances past it (`kp_netgame.c`'s split).
  - A viewer whose Storm ID has no record runs its speed command as record 0. A seat's own commands other than those are refused at the submit.
  - Koprulu's network replays now carry the lobby's seed record (header +0x07, `SetReplayGameSeedRecord` `0x4807f0` from `OnLobbyStartInfo`). Before, it was zero, so a hosted replay's start seed was wrong.
  - Test: `test_netplay.a_hosted_replay_is_watched_in_lockstep`. A game's replay is hosted and downloaded by the joiner. The start seed is the replay's. The joiner's speed command runs at one frame on both seats, and its selection is refused. Both seats end once with the victory dialog and stay paused past the end. Their hashes are equal to each other and to the replay played alone at every frame.
- **The viewers** ([watch-udp.md](formats/watch-udp.md)):
  - The host of a network game serves its replay on UDP port 6120 (`--watch-port`; `--watch-port off` serves it to no viewer), `--watch-delay` seconds behind (60 by default). The session marks the record after each step, and the server publishes what the delay lets out. At the game's end, when the session is freed, the whole record is published.
  - `koprulu --watch HOST[:PORT]`, or the script's `watch "ADDRESS"`, asks for the start file and then for the record. The playback starts once the start file came, and grows by `kp_session_watch_grow`.
  - The protocol is a stateless pull whose answer is never larger than its request. The viewer keeps only contiguous bytes with a valid CRC, and waits 5 minutes for a host still in its lobby.
  - The playback is a replay with an empty block's header after the received bytes (`kp_record_grow`). So it runs every block, the game's last one included, which a file's playback never runs.
  - Frame f runs once the blocks up to f + 1 are in. The feed then reads each block one call early, as in a file, and 1.17's loss of a frame of more than 0x200 bytes is the same.
  - `--watch` runs without the glue, as `--map` does. At the end the playback stays at its result.
  - Tests:
    - `test_watch` (8): the growing record dispatches the file's commands at delays 0, 1, 7 and 25 (frame 20's loss included), and the published bytes are the closed record's. A lossy link (a quarter of the datagrams lost) brings the start file and the whole record. An answer is never larger than its request. A viewer stops when the server goes on to another game or goes silent. A load ends the published game, with no delay too. A paused game's steps mark nothing, and the game goes on being published after the pause. A forged record (a command cut before its count with a save after it, an unknown id) is refused, and the feed alone never dispatches a save.
    - `test_netplay.a_network_game_is_watched_as_it_goes`: a two-seat network game, served 48 frames behind over a link that loses 10 %. The viewer starts during the game, never runs ahead of the delay, and ends at the game's last frame. Its hashes equal the finished replay's playback up to the last block.
    - `net_watch.kps` in `tools/ci.sh` beside `net_host.kps` and `net_join.kps`: three programs.
- **Product-verified on macOS** (2026-11-21): `net_host.kps` (with `--watch-delay 2`: 30 frames at the game's speed), `net_join.kps` and `net_watch.kps` (`--watch 127.0.0.1`) at once. The viewer waited through the host's lobby, started its replay with the game, and reached tick 300 while the host played to 400.
- **Open:**
  - A viewer started from the main menu: a game started under a glue screen keeps its menus (the `TODO` of the script's `replay`), so `--watch` runs without the glue and does not return to the menu.
  - Create Game lists replays only from the maps folders, not from `<pref>replays/`, where Koprulu keeps its own; a replay to host has to be copied there.
  - Not tried yet:
    - a hosted campaign replay;
    - a hosted replay with the emulated 1.17;
    - a viewer over the internet, which needs the host's port 6120 forwarded;
    - the phones as hosts or viewers.
  - A save's load in a watched game ends what the viewers get.
  - The viewer's clock catches up after a wait in a burst of steps.

## The last small items (2026-11-22)

The user's list of what was left: the text lines on a narrow screen, the lobby preview's click, the IME and the player
name of the message line, and RunGlueLoop's pause after a game. With them, an automated security review's finding on
the viewers' record.

- **A forged record of a viewer** (`kp_session_watch_grow`, `kp_turns.c` feed): the walk that refuses a save or a load
  in a growing record gave up at a command cut before its count (ids 9..0xb) and at an unknown id, and went on from the
  end of the bytes it held, so its later walks ran out of step with the feed; a host could have a viewer's playback
  dispatch a save `0x06` (a file in the viewer's saves). The walk now waits at a cut command and refuses an unknown id
  in a growing record (the recorder never writes one), an entry whose command id has not come waits too (no byte past
  the record is read), and the feed drops every command the recorder never writes,
  whatever the walk read (`test_watch.a_forged_record_dispatches_no_save`, which fails on the code before).
- **RunGlueLoop's Sleep after a game** (`RunGlueLoop` `0x457510`'s `Sleep(1500)` at every entry; `RunGame` `0x445310`
  faded the game out before it): a game's end goes through `kp_glue_sleep`, 1500 ms from its first frame over a black
  screen (`kp_canvas_compose_black`: the glue screen left open under the game stays unshown, on the Sleep's last frame
  too), no cursor, no timer, the input dropped as the title's; then the score screen, the menus, the epilog or a
  Restart's ready room (`KpFlow.after.score`, `after.game`: the latest end's, the score only while the game's session
  stands; `test_flow`'s `glue_sleep` after every game's exit checks the time, the black canvas to the last frame, no
  cursor and the dropped presses and keys).
- **The lobby preview's click** (`0x508c50` = {`MinimapImageProc` `0x46d6a0`}): not bound, as no press reaches it. The
  chat room opens the preview in its own post-load (`OpenLobbyMapPreview` `0x450760`), before its own link puts the
  full-screen chat room above it, and `DialogDefaultInteract` `0x4c1470` handles every press inside the chat room; the
  image shows only while the pointer is over Map Preview, which it does not overlap. Its Alt press would have queued a
  ping `0x58` into the lobby's turn, where every peer's `ExecuteLobbyCommands` `0x476650` stops the sender's commands
  (`test_hud.glue_chat_room_preview_takes_no_press`).
- **The message line's IME and player name** (`ToggleTextbox` `0x4b3bd0`): no call. `SetKoreanImeEnabled` `0x43f3f0` is
  the host's text input, which follows the edit box's focus (`custom_victory.kps` checks `text.input` 1 with the line
  and 0 after); Storm ordinal 146 (`SNetGetLeaguePlayerName` into `0x6726ac`, `/reply`'s name) leaves nothing over UDP
  or with no provider.
- **The text lines on a narrow screen** ([ui-checklist.md](ui-checklist.md)): a game view narrower than 640 columns
  narrows the lines' columns by the difference, the ring's lines wrapped wider are wrapped again when the view narrows
  (`kp_ui_lines.c`, `test_hud.text_lines_follow_a_narrow_view`; the newest 11 rows kept; a view narrower than a glyph
  takes a line's rest on one row, clipped). Not the original's, which has no narrower screen.

## The pump thread and a join without a wait (2026-11-27)

The architecture review of 2026-11-27 found two places where the main loop held the network: a join blocked the main
thread inside `SNetJoinGame` for up to twice max(12L, 5000) ms, and Storm was pumped from the frame, so a slow frame (a
mission's load, a shader's compile, a window dragged, a phone in the background) held Storm's acknowledgements and
resends. The user approved the design inline on 2026-11-27.

- **Storm's pump thread** (`kp_netplay.c`, as Storm's `0x15022780`): it waits on the sockets (`kp_net_sock_wait`) until
  a datagram arrives, a send wakes it or Storm's next timer is due, hands what arrived to the provider and makes
  Storm's pass (`kp_snet_pump`). Storm's state is shared under one lock, Storm's critical section: the thread holds it
  while it files and pumps, the game's calls into Storm hold it too (the calls `kp_netplay` gives `KpNetGame`, each of
  which keeps its call's error for `SErrGetLastError`), and Storm releases it around its events (`KpSnetHooks`' `unlock`
  and `lock`, which `kp_snet` already called where Storm does). The lock, not the two queues the design named first:
  `kp_snet` was already written for Storm's critical section (the game list copied before it is unlocked, the events
  outside it), so the state machines and their recorded traces stay as they are.
- **Copies.** A turn's or a message's bytes are Storm's until the next call, and the thread may free them meanwhile (a
  record a control command deletes): `kp_netplay` copies them before it releases the lock, into room sized by the
  largest datagram and the largest turn or message this seat sent. Only a receive call moves the room (since
  2026-12-26): the game reads the copies while it sends, and until then a send longer than any before could move them.
- **The wake** (`kp_net_sock_wake`): a send signals Storm's pump event (`SNetSendTurn`, `SNetSendMessage`, a join's
  end). The sockets have a third socket on 127.0.0.1 that every wait also watches; a datagram to it ends the wait. If it
  cannot be opened the thread waits at most 10 ms.
- **The join without a wait** (`kp_snet_join_begin`, `kp_snet_join_poll`; `kp_netgame_join_begin`,
  `kp_netgame_join_poll`; `KpUiNet.join`'s -1 and `kp_ui_menus_join_done`): the checks and the connect, then one pass of
  `PumpUntilControl` a call. `kp_snet_join_game` is the begin and a poll every 10 ms, so its datagrams and their times
  are the original's as before (`test_net_trace` and `test_lobby_trace` unchanged), and a polled join sends exactly
  what it sends (`test_snet.a_polled_join_is_the_blocking_one`: the LAN's trace equal, joined, refused and unreachable,
  on a lossy link). `kp_netplay_pump` makes a pass a frame on the main thread, where Storm's events reach the lobby;
  the join screen waits for the answer with its list and buttons disabled and the list not refreshed, as the
  original's screen stands still inside `SNetJoinGame` (`test_hud.glue_join_waits_for_the_network`). A leave gives a
  handshake up (`kp_netgame_abort`); a game joined after the screen closed is left.
- **Where there is no thread** (the web, which has no sockets; a thread or lock that does not start) the frames pump
  as before. A thread whose sockets failed ends: the next frame joins it, tells the player once and pumps Storm itself
  from then on (its timers, its drops; no more reads), as the frames pump did after a failure. `kp_net_thread.{h,c}`
  holds the lock and the threads (POSIX or Windows), the lookups of a host's name included.
- **A blocking join** (`KpNetCalls.join_game`, which the flow does not use) is the same passes every 10 ms with the
  lock released between them, so the pump thread (or the call itself without one) reads the answer meanwhile.
- **Tests:** `test_flow.storm_answers_without_frames` (a peer's connect answered by Storm's accept with no frame run,
  then the main thread's calls and frames against the thread's filing for 300 ms), `a_failing_socket_stops_the_reads`
  (the thread sees the failed socket, a frame joins it and tells the player once), `a_blocking_join_takes_the_hosts_answer`
  (two flows on a map of two hosts: the host's game listed and answered by its pump thread with no frame run, joined by
  the blocking call; with the lock held through the waits it timed out, checked by hand),
  `two_flows_trade_turns_on_their_pump_threads` (the same two flows joined, then 40 turns each way through
  `send_turn`, `receive_turns` and `turns_in_transit` with two in flight, against both pump threads, each side
  checking the count in flight, both players' turns whole and in order, and no receive refused but for Storm's
  `NO_DATA`; 2026-11-29), `test_snet.a_polled_join_is_the_blocking_one`,
  `test_hud.glue_join_waits_for_the_network`. `KP_TSAN` (CMake) builds the suites under ThreadSanitizer; `tools/ci.sh`'s
  full mode runs the four `test_flow` ones and `test_snet` so. With the main thread's lock taken out, ThreadSanitizer
  reports the race at once (checked by hand); the two flows' tests catch what the one-flow ones do not (checked by hand
  2026-11-29: the pump thread's `deliver` without the lock is reported by both two-flow tests and by neither
  `storm_answers_without_frames` nor `a_failing_socket_stops_the_reads`, `l_send_turn` without it by the turns' test
  alone).

## A network save resumes (2026-12-26)

Whole programs played a network save for the first time on 2026-12-26, and no save the product had written came back:
the host's Ok in Create Game led to the game list again, with no word about why. The unit tests found a save by an ID
set by hand and restored its slots; none started the resumed game. Four causes, the word, and two more slips:

- **The save's ID was always 0.** `SendSaveGameCommand` `0x4740e0` puts `time(NULL)` into the save command, and every
  seat's file has it as its ID. Koprulu's interface takes it from `KpUiMenus.time_seed`, which nothing in the product
  set. A lobby takes a save with ID 0 for a new game's map, cannot hand it out and closes. The host now gives the date
  each frame (`KpFlowHost.date`: `time(NULL)`, or a script's fixed clock, [script.md](formats/script.md)), which is also
  what the original seeds the menus' generator with.
- **Every seat came back as the first human.** `players()` (`kp_start.c`) looked for the seat's Storm ID only in a
  lobby's setup. A save's setup has started, so it took the first human's record, as a replay's playback does, and the
  game stood at the Time Out dialog eight frames after the load. A network game's setup (`KpGameSetup.multiplayer`) is
  now searched for the Storm ID too, as `RebuildStormSlotMaps` `0x4793b0` does at the end of
  `RestoreMultiplayerSaveSlots` `0x4790b0`. A replay's setup has the byte 0, so its playback stays as it was.
- **A team game's save did not know its leaders.** The setup in the save's MAPC held neither the forces' leaders
  (`0x5264ac`) nor the lobby's races (`0x5264a0`), so the game started again gave slot 0 to all four forces, and the
  load refused its trigger copies. MAPC's version 2 has both ([rep.md](formats/rep.md#saves)). A save with a version 1
  map is another build's, as every save of an earlier version is (no migrations).
- **A rescuable slot of the map stayed in the network game** (found by the new tests: it depends on the start's seed).
  Outside Use Map Settings the network lobby opens the map's computer, rescuable and neutral slots and takes their
  forces away (`ResetMapSetupTypesForJoin` `0x47a000`), and those are the types that `RestoreSetupSlotTypes` `0x4719e0`
  gives a team game's records back. The start took the map's own records, so a rescuable slot that no player got stayed
  a rescuable player, unlike in the original. When its force was a team's, the resumed lobby gave it that team's open
  slots (`RebuildSlotsFromSaveSummary` `0x479ce0`), and the team's player was refused: "The game creator closed all
  available slots!". `kp_gametype_slots` now opens the records as the lobby does.
- **Why the room closes is told.** The original reports a lobby it cannot enter in a modal box (`ReportNetError`
  `0x474a00`: "Save Game File Not Found.", the map that cannot be handed out), and closes the room after it
  (`LobbyJoinCheck` `0x450ea0`). Koprulu's box does not hold its caller, so the room closed under it and took it along.
  The room now closes when the box has ended (`kp_ui_lobby.c`).
- **A longer turn freed the turns being read** (found by the new tests under AddressSanitizer; any network game had it).
  The copies of the received turns got room for this seat's largest turn when it was sent, and the lobby and the game
  run the received commands after this seat's next turn is out, so a turn longer than any before could move the copies
  away under their reader. Storm's own stay until the next receive, so the room now grows there (`kp_netplay.c`).
- **A resumed game's own save** had the races in the first lobby's order beside the resumed lobby's slots, so its lobby
  gave the players each other's races when they had come back in another order (the lobby and the score screen show
  them; the units are the saved ones). `kp_netgame_restore_slots` now takes the resumed lobby's races, as
  `RecordSlotSummary` `0x47e290` does at every start.

What checks it:

- **Whole programs** (`test_flow`; each a flow of its own with its folder, over the system's sockets on 127.0.0.1,
  driven by the script's steps through the screens): `a_saved_network_game_resumes` (Melee of two),
  `a_saved_game_of_two_forces_resumes` (Top vs Bottom of two) and `a_saved_team_game_resumes` (Team Melee of three, the
  third one the first one's teammate). The game is hosted, joined, saved by the menu and written by every program. Then
  the programs start again and another player hosts, so that every Storm ID is another one than in the save. Every
  program plays its own record, the shared hash is equal at every tick seen, and everyone's orders move their units.
  The three also pass under ThreadSanitizer, three programs' pump threads in one process (by hand; `tools/ci.sh` runs
  them under the other sanitizers).
- **One cause each:** `test_flow.a_network_save_is_known_by_its_date`,
  `test_multiplayer.a_resumed_seat_is_its_storm_ids_record`, `test_session.a_team_games_save_keeps_its_leaders`,
  `test_multiplayer.a_network_game_has_no_rescuable_of_the_map`, `test_hud.glue_chat_room_tells_why_it_closes`,
  `test_netgame.restored_slots_follow_the_original` (the resumed lobby's races),
  `test_flow.received_turns_stay_while_the_seat_sends`. Each fails without its fix.
- **By hand on macOS**, the product built from the change, two and three processes with scripts over 127.0.0.1 (the host
  found by its address): Melee of two and of three, Top vs Bottom of two and Team Melee of three saved, then resumed by
  the same host and by another player; every program plays its own record, `sim.shared` is equal at the ticks logged and
  the game goes on. A resumed Melee and a resumed Team Melee saved again resume too, with the players' races in the
  lobby. A player without the file reads "Save Game File Not Found." and goes back to the game list; the host's slot is
  open again.

## A network save resumes without one of its players (2026-12-26)

A human who did not come back, or who had left before the save, kept a network save from ever loading: Koprulu's start
makes one copy of a trigger per player it belongs to and playing, so a Melee of three resumed by two made 4 copies where
the save had 6, and the load refused the game at every seat. The original starts the game without them. Now Koprulu does:

- **The trigger lists are the file's.** `LoadTriggersFromSave` `0x4bd5e0` builds the lists from what the save holds,
  whatever the start made, and so does the load of `TRIG` (`kp_save.c`): as many copies as the save says, bounded by the
  bytes that follow the count, with their links and heads checked like every other index (`kp_load_check`; a head
  without any copy too). The started game's own copies are kept until the whole save has passed and come back when it is
  refused. A copy's place in its list is derived from the lists (`kp_trigger_places`). The save's bytes and
  `KP_SAVE_VERSION` 8 stay.
- **One table of players after the load.** The original has the lobby's records in `0x6726c8` alone, where the game
  reads them too. Koprulu has the setup's records and the live `KpPlayers`, and only the first were the lobby's.
  `kp_start_records` (`kp_start.c`) now puts both, after the load and before the first turn. A saved player whom no slot
  of the lobby names has an empty record: no controller, no row in the score screen and no say in the triggers' "all
  players"; its units stand on the map and its trigger list is there, but never runs. Campaign and single-player loads
  do not come here.
- **The save's types are the live ones** (`kp_netgame_save_record`), as in the original's one table: 10 and 11 of the
  players who left or lost, by which `RebuildLobbySlotsFromSave` `0x479840` and `RebuildSlotsFromSaveSummary` `0x479ce0`
  give them no slot. With the start's types a computer that had lost would play again, and a player who had left kept a
  slot nobody could claim. `KP_NETSAVE_NETG_VERSION` is 2, and a network save with version 1 is another build's
  (no migrations).

What follows from the original's rules: a player who misses one resume has no slot in the saves made after it (the older
file still has them); a Team Melee team without its leader plays by its next player (`0x4790b0`'s step 7), one without
any player keeps the lobby from starting ("You must have an opponent", `0x451a00`); Top vs Bottom starts with one side
alone and is won at once. A Use Map Settings map may lose by the missing player's units: terran01's defeat trigger counts
the Raynors of all players, and those of a player nobody plays are not among them.

What checks it:

- **Whole programs** (`test_flow`): `a_save_resumes_without_one_of_its_players` (Melee of three resumed by two, that game
  saved and resumed again, then one leaves and the other has won, with the third player's units still standing),
  `a_save_resumes_without_a_player_who_left`, `a_team_save_resumes_without_a_leader`,
  `a_save_of_two_forces_resumes_without_one` and `a_use_map_settings_save_resumes_without_a_player`. The shared hash is
  equal at every tick both programs were seen at.
- **The load:** `test_save.loads_take_the_saves_trigger_copies` (more copies than the started game, fewer and none) and
  `loads_refuse_trigger_lists_that_do_not_hold` (a count past the save's bytes, links and heads past the copies, a list
  that does not end: refused, the game as it was); the fuzzer's save target puts the started game's count back after
  each save it loaded.
- **The records:** `test_multiplayer.a_resumed_games_players_are_its_lobbys`,
  `test_netgame.network_save_keeps_the_lobby_part`.

Each fails without its part of the change, but `a_team_save_resumes_without_a_leader`: that team played on before, and
the test keeps it so. None of this is compared with a run of the original: its behaviour is read from the atlas.

## A resumed game's replay (2026-12-26)

The replay of a resumed game gave the orders after the load to the wrong players. A save keeps the record since the
map's start with its header, whose player records have the Storm IDs of the first lobby, and the game went on recording
under those of the new one. With another host, or anyone back in another order, a playback (Load Replay, a viewer of
`--watch`) ran one player's orders as another's from the load on. `kp_turns_net_begin` now takes the Storm IDs from the
record's header ([the format's saves](formats/rep.md#saves)). A replay already written stays as it is.

`test_flow.a_saved_network_game_resumes` and `a_saved_game_of_two_forces_resumes` play each program's replay back from
the map's start: its shared hash is the live game's at every tick seen after the load, up to the record's last block.
Both fail without the fix. `test_session.turns_net_record_under_the_headers_storm_ids` has the mapping alone, a damaged
header among its cases.

Two playbacks stay another game:

- **A game resumed without one of its players:** a playback has that player from the start to its end, because no
  recorded command takes them out at the load. Their units stand there too, but whatever asks who plays (the victory
  conditions, a trigger's "all players") counts them.
- **A team game's,** resumed or not: a replay plays without the team rules, by the original's own test
  ([the format's header](formats/rep.md#the-header)).
