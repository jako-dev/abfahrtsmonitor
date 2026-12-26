# Firmware updates

How the hardware display gets new firmware, what protects that path, and what
to set up before devices are handed to other people.

Status: everything described here builds and the pure logic is unit tested.
The signature check was tried on a PC against signatures made with OpenSSL.
**Nothing here has been tried on a device yet.** Do one complete update on
real hardware, including a deliberately broken one, before relying on it.

## What a release consists of

Publishing a GitHub release runs `.github/workflows/build-firmware.yml`, which
builds the firmware for every supported board and attaches these files to the
release, once per board. `<board>` is the board's ID: `esp32dev` for the ESP32
DevKit, `matrixportal-s3` for the Adafruit MatrixPortal S3.

| File | Purpose |
|------|---------|
| `abfahrtsmonitor-<board>.bin` | The firmware image for that board, version stamped from the tag (`v1.2.0` becomes `1.2.0`) |
| `abfahrtsmonitor-<board>.json` | The manifest: what the newest release is and what its image looks like |
| `abfahrtsmonitor-<board>.bin.sig` | Signature of the image, for manual uploads (only with a signing key) |
| `abfahrtsmonitor-<board>.json.sig` | Signature of the manifest, for online updates (only with a signing key) |
| `abfahrtsmonitor.bin`, `abfahrtsmonitor.json` and their `.sig` files | Copies of the `esp32dev` files under the names firmware asked for before boards were told apart (see [One image per board](#one-image-per-board)) |

The manifest:

```json
{
  "version": "1.2.0",
  "tag": "v1.2.0",
  "board": "matrixportal-s3",
  "size": 1217145,
  "sha256": "<64 hex digits>",
  "notes": "First 600 characters of the release text"
}
```

## One image per board

The image of one board must never end up on another: it would start with the
wrong pins on the wrong chip. Three things keep them apart.

- **The image names its board.** Every build carries a marker with the board
  ID at a fixed place near the start of the image (offset `0x120`, directly
  behind ESP-IDF's application description; `esp32/lib/core/src/core_image.h`).
  The chip the image is for is in the image header anyway.
- **The device checks before it writes.** Both ways an image can arrive, the
  online update and the manual upload, hold back the first 320 bytes and
  compare chip and board ID with the device's own. An image for another
  board is refused as `wrong_board`; a file without the marker, which
  includes every image built before the marker existed and any other
  project's firmware, as `not_firmware`. Nothing has been written to flash
  at that point.
- **Each board asks for its own files.** The names of manifest and image
  contain the board ID, and the manifest states the board once more; a
  manifest for another board is refused before the download starts.

The release workflow runs `esp32/tools/check_image_board.py` on every image
it builds and fails if the marker is missing or names the wrong board, so a
toolchain update that moved the marker cannot produce a release that no
device would accept.

**Older firmware.** Firmware from before this check asks for
`abfahrtsmonitor.json` and `abfahrtsmonitor.bin`. All of it runs on the
`esp32dev` board, the only one that existed, so the workflow keeps those two
names as copies of the `esp32dev` files. Such a device updates to the current
`esp32dev` image and uses the new names from then on. Once no device runs
firmware that old, `LEGACY_BOARD` and the copies can be dropped from the
workflow.

**Adding a board.** Its block in `esp32/src/board.h` with a new board ID, an
environment of that name in `esp32/platformio.ini`, and an entry in `BOARDS`
in the workflow. A board ID never changes once devices carry it.

## Online update, step by step

1. The device fetches the manifest for its board,
   `https://github.com/<owner>/<repo>/releases/latest/download/abfahrtsmonitor-<board>.json`.
   The address is compiled in (`config.h`); the configuration page cannot
   supply one.
2. Every request is HTTPS with certificate verification against the root
   certificates built into the ESP32 Arduino core. Redirects are followed
   only to HTTPS addresses.
3. If the firmware contains a public key, the device fetches
   `abfahrtsmonitor-<board>.json.sig` of that release and refuses the
   manifest unless the signature matches.
4. The manifest must be well-formed, name this device's board, fit into the
   device's update partition, and its version must be strictly newer than
   the running one. An older or equal release is never installed online.
5. The download starts. Its first 320 bytes must show an image of this
   firmware for this board (above); until they do, nothing is written.
6. The image is written into the inactive app partition while its SHA-256
   is computed. Size and checksum must match the manifest. Only then is the
   new image made the one to boot.
7. The device restarts into the new firmware **on probation** (below).

If any step fails, the running firmware stays, and the configuration page
shows the reason.

## Manual upload

The configuration page accepts the `.bin` file for the device's board; the
firmware card names the board and the file. Any version can be uploaded,
which is the way to go back to an older release on purpose, as long as the
image carries the board marker. If the firmware contains a public key, the
matching `.bin.sig` file has to be uploaded with it and is verified before
the image is made bootable.

## Probation and rollback

A newly installed firmware has to prove itself: it is confirmed once it has
joined the WiFi and received the time. If that has not happened three minutes
after start (`UPDATE_PROBATION_MS`), or the firmware crashes before, the
device returns to the previous firmware. A device without saved WiFi confirms
as soon as the firmware runs, so a firmware uploaded through the setup
network is kept.

This needs the previous firmware to still be in the other app partition, which
is the case after any over-the-air update, but not after flashing over USB.

It also needs a bootloader that knows about rollback. The standard ESP32
bootloader that PlatformIO flashes for both boards does. The MatrixPortal S3
ships with Adafruit's UF2 bootloader instead, which is replaced by the first
upload over USB; the build uses its own copy of Adafruit's partition table
(`esp32/partitions/matrixportal-s3.csv`) to make PlatformIO do that. A
MatrixPortal S3 that still has the UF2 bootloader, because the firmware got
onto it some other way, runs the firmware but is not expected to go back
after a failed update.

## Signing

Without a key (the state of this repository) the path is protected by HTTPS
and the checksum. That stops someone on the network from swapping the image.
It does not stop someone who can publish a release in the repository, or
someone logged in to the configuration page who uploads a file. Signing closes
both: the device then installs only what was signed with your private key.

Setting it up is a one-time decision with a consequence: **devices built with
your public key accept only firmware signed with the matching private key. If
that key is lost, those devices can only be updated over USB.** Keep a backup
of the private key somewhere safe and offline.

1. Create the key pair on your own computer:

   ```sh
   openssl ecparam -name prime256v1 -genkey -noout -out firmware-signing-key.pem
   openssl ec -in firmware-signing-key.pem -pubout -out firmware-signing-pub.pem
   ```

2. Store the **private** key (`firmware-signing-key.pem`, the whole file) as a
   repository secret named `FIRMWARE_SIGNING_KEY` (GitHub: Settings, Secrets
   and variables, Actions). Never commit it.

3. Put the **public** key into `esp32/src/update_key.h`, one line of the PEM
   file per string:

   ```cpp
   static const char UPDATE_PUBLIC_KEY_PEM[] =
       "-----BEGIN PUBLIC KEY-----\n"
       "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE...\n"
       "...\n"
       "-----END PUBLIC KEY-----\n";
   ```

4. Publish a release. The workflow checks that secret and header belong
   together, signs the image and the manifest, and fails rather than publish
   an unsigned release for firmware that demands signatures.

Devices start enforcing signatures with the first firmware that contains the
key. That firmware itself still reaches them the unsigned way, so install it
on devices you control before they leave your hands.

To sign by hand, for a locally built image:

```sh
openssl dgst -sha256 -sign firmware-signing-key.pem -out abfahrtsmonitor-esp32dev.bin.sig abfahrtsmonitor-esp32dev.bin
```

## Not covered

- **Flash encryption and secure boot.** Someone with physical access and a
  USB cable can read the WiFi password from the flash and write any firmware.
- **Revisions of one board.** Boards are told apart by their ID. Two
  hardware revisions that need different firmware need two IDs.
- **Automatic updates.** The device only updates when asked on its page.
- **An update server of your own.** Releases live on GitHub. Moving them means
  changing the addresses in `config.h` and shipping that firmware first.
