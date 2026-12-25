# RTOS++ TLS client

The native browser uses BearSSL 0.6 (vendored in third_party/bearssl-0.6
under its original MIT license). The browser still receives raw HTTP response
bytes from the kernel; encrypted TLS records never reach the browser renderer.

- HTTPS uses mailbox command 2, HTTP retains command 1.
- TLS 1.2 only; ECDHE with AES-GCM or ChaCha20-Poly1305.
- Server name indication, DNS name/chain validation against 113 Mozilla public
  CA trust anchors, RTC-based validity checking and SHA-1 certificate rejection.
- Each HTTPS fetch gets a fresh 48-byte CPU-generated seed for BearSSL's
  internal HMAC-DRBG. CPUID detection prefers RDSEED (hardware-conditioned
  seed data), then RDRAND (CPU cryptographic RNG) if RDSEED is unsupported
  or temporarily exhausted. No clock, MAC address, software PRNG, or OS
  entropy fallback is used. If neither source succeeds, TLS fails closed
  with `KNET_ERR_TLS_ENTROPY`. A valid UTC clock is also required.
- No certificate-error bypass, protocol downgrade, or automatic HTTPS-to-HTTP
  redirect. The browser now defaults scheme-less hostnames to HTTPS.
- Received TLS records are buffered separately from the HTTP page; TCP advertises
  available space and does not ACK bytes that were not buffered.
- TLS failure clears the returned byte count. HTTP/1.x response framing
  permits returning an authenticated, fully length-delimited response
  (Content-Length or complete chunked encoding) before TLS close_notify.
  Close-delimited responses still require TLS close_notify. Incomplete or
  ambiguous framing fails closed (except an explicitly capped, marked prefix).
- The browser raw network response cap is 256 KiB; large authenticated
  responses are deliberately marked truncated.

## Build

From the OS root: `make tls-lib` compiles the standalone 32-bit,
freestanding static library. `make` links it into the kernel and refreshes
the disk programs. No external TLS library needs to be installed when
building the OS. BearSSL source and public CA snapshot are included.

In QEMU, use `-cpu max -rtc base=utc -nic user,model=e1000` or a CPU exposed
through KVM with RDSEED or RDRAND exposed by the host (for example
`-cpu host` with KVM). On bare metal the RTC must reflect UTC.
The kernel, not the embedded Bochs 2.0 guest, executes the RNG instructions.
If RTOS++ itself is run under an emulator that does not advertise either CPU
instruction, HTTPS returns an entropy error; an emulated RNG's security also
depends on the emulator and host.

## Hardware entropy handling

`hw_random.c` is the freestanding hardware seed provider.
CPUID checks precede the instructions and the carry flag establishes success.
A word is retried at most 64 times for RDSEED or 11 times for RDRAND (initial
attempt plus 10 retries). If RDSEED runs out, all partial bytes are erased
before collecting a full replacement from RDRAND. Repeated 64-bit blocks
within a seed indicate a suspected RNG health failure; TLS rejects the seed
without attempting a fallback. This basic check detects stuck/repeating
output, not all hardware faults or adversarial virtual RNGs. Seed buffers
are wiped after use and never logged. The TLS transfer runs through the
existing network service and preserves the single-connection TCP stack.

Run `sh tests/run_tls_hw_random.sh` for mocked capability and failure tests,
a CPU-exposed RNG smoke test, and an i386 freestanding compilation check.
`python3 tests/test_tls.py` exercises the hardware-seeded i386 TLS client
against local TLS fixtures (no real websites). Set `I386_RUNNER` if an i386
emulator is needed and exposes RDSEED/RDRAND, or `TLS_TEST_NATIVE=1` for
the host-native fixture with BearSSL's automatic system RNG disabled.

## Trust store maintenance

The included curl CA extract was generated from Mozilla on 2026-12-03.
Refresh it from https://curl.se/ca/cacert.pem using a trusted host, and
regenerate the BearSSL trust arrays. Do not use private or proxy root
certificates unless intentionally administering the trust store.

From the OS root:

```sh
make -C third_party/bearssl-0.6 build/brssl
# After independently obtaining and checking a current Mozilla PEM:
third_party/bearssl-0.6/build/brssl ta tls/mozilla-ca.pem > tls/trust_anchors.h.new
# Check the anchor count and source before replacing:
mv tls/trust_anchors.h.new tls/trust_anchors.h
make tls-lib
make
```

This is an experimental browser TLS integration, not a full modern browser
security implementation. It does not support TLS 1.3, IPv6, IP-address
certificate SAN validation, certificate revocation checking, certificate
transparency, HTTP/2, cookies, a full JavaScript/DOM engine, CSS or modern web authentication.
The minimal X.509 verifier cannot rebuild arbitrary certificate chains.
Use the current CA bundle and a correct clock. A full OS boot and native
network handshake remain to be verified on real/virtual hardware.

Sources:
- https://cdrdv2-public.intel.com/864722/drng-software-implementation-guide.pdf
- https://www.bearssl.org/bearssl-0.6.tar.gz
- https://bearssl.org/api1.html
- https://bearssl.org/apidoc/bearssl__ssl_8h.html
- https://curl.se/docs/caextract.html
