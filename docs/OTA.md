# Releases and over-the-air updates

CORE OS updates itself over Wi-Fi from a signed feed. An update is the whole system image, written to the card's other [root slot](OS.md#card-layout) and booted on trial; games, saves and settings are not touched.

**Contents:** [Releasing](#releasing) · [Local test](#a-local-test-before-publishing) · [User flow](#user-flow) · [What an update does](#what-an-update-does) · [Trust and signing](#trust-and-signing) · [Automatic checks](#automatic-checks-and-downloads)

## Releasing

GitHub Releases host everything, and handhelds read `https://github.com/OWNER/REPO/releases/latest/download/stable-os.json`.

Once per repository:

```bash
python3 tools/release.py init --repo OWNER/REPO
```

This creates an Ed25519 key at `~/.config/rgds/release-key.pem` (private, back it up, never commit it) and pins the feed and public key in `packaging/update-trust.json`.

For every release:

```bash
echo 0.8.0 > VERSION                 # three parts at least: 0.8.0, not 0.8
make image                           # see OS.md for what it needs
make release NOTES=notes.md          # tools/own_os_release.py
```

It writes `dist/release-os/<version>/`:

| File | Contents |
| --- | --- |
| `RG-DS-OS-<version>.img.gz`, `.sha256`, `.sig` | Card image for new installs; the signed `.sig` is checked by RG DS Flasher |
| `RG-DS-OS-Plus-<version>.img.gz`, `.sha256`, `.sig` | Card fixed to the Plus device tree ([detection](BOARD.md#board-detection)) |
| `RG-DS-OS-<build>.zip` | The update: `<build>/rootfs.squashfs`, `Image.lz4`, both device trees, `extlinux.conf`, `manifest.json` |
| `stable-os.json` | Signed feed, including the release notes |
| `RG-DS-OS-<version>-sources.tar` | Corresponding source kept out of the image |
| `RG-DS-Flasher-*` | Flasher for Windows, macOS and Linux (needs Go) |
| `notes.md` | Release notes |

| Option | Effect |
| --- | --- |
| `--upload` | Create the draft release (otherwise the `gh` command is printed) |
| `--channel stable\|testing` | Feed name; must match `update-trust.json` |
| `--days N` | Feed lifetime, default and maximum 90 |
| `--repo`, `--key` | Override the repository and signing key |
| `--no-flasher`, `--no-3ds`, `--no-ps2` | Leave the flasher out; release an image without the 3DS or PS2 engine |
| `--plain-3ds` | Release an image whose 3DS engine has no updates, mods or cheats |

The tool first runs the resume and save-upgrade checks. It refuses:

- A version other than the last image's, or a key not pinned in the trust file.
- Notes over 4000 characters (handhelds reject the feed).
- A root filesystem over 768 MiB, or a package over 512 MiB (1 GiB unpacked).

The release is a **draft**: no handheld sees it until you publish it on GitHub and mark it latest. Sequence numbers are the publish time, so devices only move forward.

Handhelds still on v0.7.0 (the stock-firmware add-on) read `stable.json`, which releases do not carry, so they are never offered an OS image.

## A local test before publishing

The whole flow can run against your computer, with the real key and image and nothing uploaded.

1. Make a throwaway CA and a certificate for the computer's LAN address. On macOS use Homebrew's `openssl`: LibreSSL signs with SHA-1, which the handheld refuses.
2. Serve the update zip and a `stable-os.json` (signed with `publish_update.sign()`, package URL on this server, two-day expiry) from a small HTTPS server with `Range` support.
3. On the handheld, copy `/etc/ssl/certs` to `/run`, add the CA and its hash link, and bind-mount the copy back. Put `"feed": "https://HOST:8443/stable.json"` in `/data/rgds/state/update-trust.json`.
4. Wait for the check, or run `device_services.py update-check`. Then update from Home as usual.
5. Remove `state/update-trust.json`; the bind mount ends at restart.

## User flow

A found release shows a **System update** banner on Home and a badge on the logo. **Y** (or tapping the logo) opens Updates & recovery and starts the download; once staged, Y restarts and installs. The same page is at Settings > Updates, with Check for updates, Release notes, Download, Restart & install and Cancel update.

- The progress screen shows Download, Verify, Prepare and Install with percent, size, speed and time left.
- A dropped download retries up to six times without new bytes (2, 4, 8, 16, 30 s apart). Under 64 KiB in 120 s counts as dropped, and the limit is six hours.
- A paused or interrupted download resumes from its part file, even after a restart. A missing package (HTTP 4xx) is not retried.
- Downloading and installing need a charger or at least 20 % battery, and no running game.
- A failed background check never replaces what the screen last showed.

The launcher reads `userdata/update/status.ini`: `state`, `message`, `offer` (version on offer, empty once current, applied or discarded), `version`, `current`, `notes`, `size`, `received`, `progress`, `rate` (bytes/s), `eta` (seconds, -1 unknown) and `prepared`.

## What an update does

`runtime/os_update.py` (`OsUpdater`) reuses `runtime/ota.py` for the feed, signature, resumable download and pages.

1. **Download** writes the root filesystem to the other slot's partition, and its kernel and device trees to its boot folder, reading everything back against the manifest. Its `LABEL` block in `extlinux.conf` is replaced; `DEFAULT` is not.
2. **Restart & install** runs `/usr/libexec/rgds/trial arm`: the new slot becomes `DEFAULT`, the running one `FALLBACK`, and U-Boot's counter is armed.
3. **Commit** happens once RG DS Core is up: at the launcher's first update check, or a minute after it started and drew a frame. Every release file is hashed against its manifest first.
4. **Fallback:** after three boots without a commit, U-Boot boots `FALLBACK`. That slot records `rolled-back`, restores `DEFAULT` and tells the user; the failed build is not offered again.

A panicking kernel restarts after a few seconds, and `rcS` reboots a trial slot that has not committed within four minutes. `own_os_push.py` arms the same trial.

| `trial` command | Effect |
| --- | --- |
| `arm SLOT PREVIOUS BUILD VERSION` | Set `DEFAULT` and `FALLBACK`, record, arm the counter |
| `boot` | At boot, record a fallback that happened |
| `commit` | Verify, then clear the counter, record and `FALLBACK` |
| `status` | `none`, `trial SLOT` or `fallen-back SLOT` |

The counter is `/bootcount` on the boot partition (magic, version, count, upgrade-in-progress) and the record is `rgds-trial.json`.

**Use previous build** (Settings > Updates) runs the same trial toward the other slot's build. It is unavailable when that slot is empty, holds this build, or holds a staged update.

Updates never replace U-Boot or the boot partition's other files, and never touch the data partition, so each release must read the previous release's userdata.

## Trust and signing

The image carries `app/os/update-trust.json` (from `packaging/update-trust.json`) and `update_guard.py` (update lock, journal, protocol number) on the read-only slot.

```json
{
  "schema": 1,
  "channel": "stable",
  "feed": "https://github.com/OWNER/REPO/releases/latest/download/stable.json",
  "keys": {"release-2026": "64_HEX_CHARACTERS_OF_ED25519_PUBLIC_KEY"}
}
```

The OS reads the `-os.json` file beside the pinned feed. A `/data/rgds/state/update-trust.json` overrides the image's (testing channel or local test). Several pinned keys allow planned rotation; a remotely supplied key is never trusted.

| Item | Detail |
| --- | --- |
| Envelope | `key_id`, base64 `signed`, base64 `signature` (`tools/publish_update.py`, Ed25519 over the exact bytes) |
| Payload | `schema`, `target` (`rgds-os-rk3566`), `base` (`rgds-os`), `minimum_updater`, `channel`, `version`, `build`, `sequence`, `issued`, `expires`, `url`, `size`, `unpacked_size`, `sha256`, `notes` |
| Verification | OpenSSL's EVP Ed25519 through `libcrypto` |
| Rejected | Bad signature or hash, expired, older or changed same sequence, wrong target or channel, oversized or unsafe archive |
| Transport | HTTPS with the system certificates; no downgrade on redirect |

Upload the package before the feed. Keep artifacts immutable: publish a new sequence rather than replacing a package behind a signed URL.

## Automatic checks and downloads

`userdata/experience.ini` `auto_update`: `0` off, `1` check when idle (default), `2` check and download. Checks run at most every 6 hours (30 minutes after a failure), even across restarts, and never during a game or a pending trial. Installing is always the user's choice.

Tests: `tests/test_ota.py`, `test_os_update.py`, `test_ota_ui.py`, `test_trial.py`.
