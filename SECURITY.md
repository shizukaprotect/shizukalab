# Security Policy

## Reporting a vulnerability

Please report security issues **privately**, not in a public issue:

1. Open a private security advisory via the repository's **Security → Report a vulnerability**
   page (GitHub Security Advisories), or
2. If that is unavailable, open a minimal public issue that says only "security report — please
   provide a private channel" without technical details, and wait for a maintainer to respond.

Include what you need to reproduce: the version, platform, a sample input, and the observed vs.
expected behavior. We aim to acknowledge reports promptly and will credit reporters who wish to be
named once a fix is available.

## Supported versions

The latest released version receives security fixes. Older versions are not maintained.

## Cryptography

The `.lhc` capsule format uses well-known primitives, implemented in `engine/src/crypto.cpp` and
covered by known-answer tests (`tests/tests.cpp`, built with `-DSHIZUKA_TESTS=ON`):

- **AES-256-GCM** for authenticated encryption of the capsule payload.
- **PBKDF2-HMAC-SHA256** (600,000 iterations) to derive the key from a password.
- **SHA-256 / HMAC-SHA256** for hashing and integrity.

A password-protected capsule is encrypted at rest: without the password the payload cannot be read
and the tools refuse to open it. A capsule saved **without** a password is sealed with a fixed,
public key — it provides integrity (tamper detection) only, **not** secrecy.

## Threat model and honest limits

ShizukaProtect's code-protection tiers (Obfuscate, Virtualize) are **deterrents** that raise the
cost of reverse engineering. They are **not** unbreakable, and the project never claims otherwise:

- Code that runs on someone else's machine without an external secret can, with enough effort, be
  recovered — everything needed to run it ships inside the file.
- Do **not** embed high-value secrets (tokens, license keys, salts) as plaintext in shipped code.
  Validate against a stored hash/HMAC and keep anything truly sensitive server-side.
- The only strong confidentiality this tool offers is a **password-protected capsule whose password
  is supplied at runtime and kept off the device.**

See the "Code protection & its limits" section of the README for the full discussion.

## Runtime sandbox

The `run` operation executes source in a restricted Lua state: only `base`, `string`, `table`,
`math`, `coroutine` (and `utf8` on 5.3+) are available; `io`, `os`, `require`, `dofile` and
`loadfile` are removed; `load` is text-only (binary chunks are rejected); and execution is bounded
by instruction and memory limits. It is intended for trying out your own logic, not for running
untrusted code — treat it as a convenience, not a security boundary.

## Desktop host

`desktop/host.mjs` binds to `127.0.0.1` only, rejects requests whose `Host`/`Origin`/`Sec-Fetch-Site`
indicate they did not originate from its own localhost UI (CSRF / DNS-rebinding protection), sets
restrictive security headers, and caps request bodies. It is a local development convenience and
should not be exposed to other machines or the internet.
