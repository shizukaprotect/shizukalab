# Privacy Policy

_Last updated: 2026-12-15 · Applies to ShizukaProtect 1.1.0_

ShizukaProtect is an offline developer tool for working with **your own** Lua code. It is built
to need nothing from you and to send nothing anywhere.

## What we collect

**Nothing.** ShizukaProtect has no accounts, no analytics, no telemetry, no crash reporting, and
no advertising. It does not create a user profile and does not contain any third-party tracking
SDK.

## Where your data goes

All work happens **on your device**:

- The files you open, edit, compile, run, inspect or encrypt are read and written only on the
  device you are using.
- `.lhc` capsules, `.luac` bytecode, decompiled source, per-file analysis sidecars and your
  in-app documents are stored locally (the Android app's own storage, or the folder you point the
  desktop host at).
- Passwords you type for AES-256 capsules are used in memory to derive a key and are **not**
  written to disk by the app. "Remember password for this session" keeps it in memory only, until
  the app is closed or you clear it.

## Network

The core app makes **no outbound network connections** and requires no internet permission to do
its job.

- The **Android app** renders its interface from assets bundled in the APK; the WebView is not
  used to browse the internet.
- The **desktop host** (`desktop/host.mjs`) is a convenience that serves the same interface to a
  browser on the **same machine**. It binds to `127.0.0.1` (localhost) only, rejects requests
  whose `Host`/`Origin` is not localhost, and never exposes your files to other machines.

If a future build adds any feature that would send data off the device, it will be opt-in and this
document will be updated before that feature ships.

## Permissions

The Android app requests only what local file work needs (for example, access to files you
explicitly pick or import). It does not request contacts, location, microphone, camera, or
background network access.

## Children

ShizukaProtect is a developer tool and is not directed at children.

## Contact

Questions about privacy can be raised as an issue in the project repository. Because the project
collects no data, there is no account to access or delete — removing the app removes everything it
stored locally.
