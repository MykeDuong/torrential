# Torrential

C++ BitTorrent client on top of an Asio-inspired async networking library (`src/net`).

## Phase 1 — `net` Library (Mini-Asio on Linux)

- [x] **M1 — `IoContext` v0 & `WorkGuard`** *(Done — 2026-12-09)*
  - **Built:** CMake skeleton with `net` library target, `IoContext` (`Post`, `Run`, `Poll`, `Stop`, `Stopped`, `Restart`, count getters), move-only `WorkGuard` with idempotent `Reset()`, and 10 unit tests (`src/net/io_context.h`, `src/net/io_context.cc`, `test/io_context_tests.cc`).
  - **Design notes:** Uses `std::move_only_function<void()>` (ignores `nullptr` in `Post()`), `std::mutex` + `std::condition_variable` (to be replaced in M2), and leaves `stopped_ == false` when `Run()` exits naturally with no work.

- [ ] **M2 — File Descriptors, `epoll`, and `eventfd`** *(Next)*
  - **Learn:** Linux file descriptors, `errno` -> `std::error_code`, `O_NONBLOCK` / `O_CLOEXEC`, `EINTR`, `epoll` readiness multiplexing (level- vs. edge-triggered), and `eventfd` for waking a sleeping `epoll_wait` from another thread.
  - **Build:** `UniqueFd` RAII wrapper, internal `EpollReactor` (isolated so `io_uring` can slot in later), and `IoContext::Create()` (returning `std::expected`) sleeping on `epoll_wait` instead of `std::condition_variable`. Verify with existing tests + a `pipe2()` readiness test.

- [ ] **M3 — Async Timers (`SteadyTimer`)**
  - **Learn:** Monotonic vs. wall-clock time (`std::chrono::steady_clock`), min-heap timer scheduling with `epoll_wait`'s timeout (vs. `timerfd`), and operation cancellation (`std::errc::operation_canceled`).
  - **Build:** `SteadyTimer` (`ExpiresAfter`, `AsyncWait`, `Cancel`) for connection timeouts, keep-alives, and tracker re-announces.

- [ ] **M4 — Non-Blocking TCP (`Endpoint`, `TcpSocket`, `TcpAcceptor`)**
  - **Learn:** POSIX sockets (`socket`, `bind`, `listen`, `accept4`, `connect`), `sockaddr_in`/`sockaddr_in6`, network byte order, non-blocking `connect` (`EINPROGRESS` + `SO_ERROR`), `SO_REUSEADDR`, `EAGAIN`/`EWOULDBLOCK`, `MSG_NOSIGNAL`, and turning `epoll` readiness into a completion-based (Proactor) API.
  - **Build:** `AsyncConnect`, `AsyncAccept`, `AsyncReadSome`, `AsyncWriteSome`, tested over loopback (`127.0.0.1`).

- [ ] **M5 — Composed Operations & DNS Resolution**
  - **Learn:** Why TCP is a byte stream (not messages), partial reads/writes, buffer lifetime (`std::span<std::byte>`), and why `getaddrinfo()` blocks (offloading to a small worker thread that posts results back to `IoContext`).
  - **Build:** `AsyncRead` (exact *N* bytes), `AsyncReadUntil` (e.g., `\r\n\r\n`), `AsyncWrite` (full buffer), and `Resolver::AsyncResolve`.

- [ ] **Checkpoint 1:** Async HTTP/1.1 `GET` client (and echo server) running purely on `net`.

---

## Phase 2 — BitTorrent Client (Core BEP 3)

*(M6 has no dependency on `net`, so it can be tackled earlier anytime as a break from Linux syscalls.)*

- [ ] **M6 — Bencoding & `.torrent` Parser**
  - **Learn:** Parsing untrusted wire/file formats cleanly with `std::expected`, and hashing the raw bencoded `info` slice with SHA-1 to compute the 20-byte `info_hash`.
  - **Build:** Bencode decoder/encoder and `TorrentMetainfo` parser.

- [ ] **M7 — HTTP Tracker Client**
  - **Learn:** Percent-encoding binary query params (`info_hash`, `peer_id`), HTTP announce requests/responses, and compact peer lists (6-byte `IPv4 + port`, BEP 23).
  - **Build:** Tracker client reusing the `net` HTTP client (tested against a local mock tracker and real HTTP trackers).

- [ ] **M8 — Peer Wire Protocol & Framing**
  - **Learn:** Binary protocol framing (68-byte handshake + length-prefixed messages), per-peer state machines (`choke`/`unchoke`, `interested`, `bitfield`, `have`, `request`, `piece`, `keep-alive`), and handling slow/malformed/disconnecting peers.
  - **Build:** `PeerConnection` running on `IoContext` with `SteadyTimer` timeouts.

- [ ] **M9 — Piece Manager, Pipelining & Disk I/O**
  - **Learn:** 16 KiB block splitting, request pipelining (keeping multiple requests in flight per peer to fill the bandwidth-delay product), SHA-1 piece verification, offloading `pwrite` + hashing off the event loop, and piece selection (sequential -> rarest-first).
  - **Build:** Piece manager, peer coordinator, and async-friendly disk storage.

- [ ] **Checkpoint 2:** Download and verify a real single-file `.torrent` end to end from multiple concurrent peers.

---

## Phase 3 — Stretch Goals

- [ ] **S1 — C++20 Coroutines on `net`:** Lightweight `Task<T>` and awaitables layered over callback ops (`co_await socket.AsyncRead(...)`), returning `std::expected` to stay `-fno-exceptions`-friendly.
- [ ] **S2 — `io_uring` Backend:** Add an `io_uring` backend behind `IoContext` (shared submission/completion ring buffers, true kernel Proactor, async file I/O) and compare it directly with `epoll`.
- [ ] **S3 — Multi-File Torrents & Seeding:** Mapping pieces across multiple files, accepting incoming peers via `TcpAcceptor`, uploading blocks, and implementing BitTorrent's tit-for-tat choking algorithm.
- [ ] **S4 — UDP, UDP Trackers (BEP 15), and DHT / Magnet Links (BEP 5 & 9):** Add `UdpSocket` to `net`, handle datagram retries/timeouts for UDP trackers, and build a Kademlia DHT node + metadata exchange to download from `magnet:` links.
- [ ] **S5 — TLS (HTTPS Trackers) & Observability:** Wrapping OpenSSL/BoringSSL async I/O for HTTPS trackers, plus rate limiting or a terminal progress view.
