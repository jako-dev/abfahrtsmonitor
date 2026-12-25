# Firmware updates

How the hardware display gets new firmware, what protects that path, and what
to set up before devices are handed to other people.

Status: everything described here builds and the pure logic is unit tested.
The signature check was tried on a PC against signatures made with OpenSSL.
**Nothing here has been tried on a device yet.** Do one complete update on
real hardware, including a deliberately broken one, before relying on it.

## What a release consists of

Publishing a GitHub release runs `.github/workflows/build-firmware.yml`, which
attaches these files to the release:

| File | Purpose |
|------|---------|
| `abfahrtsmonitor.bin` | The firmware image, version stamped from the tag (`v1.2.0` becomes `1.2.0`) |
| `abfahrtsmonitor.json` | The manifest: what the newest release is and what its image looks like |
| `abfahrtsmonitor.bin.sig` | Signature of the image, for manual uploads (only with a signing key) |
| `abfahrtsmonitor.json.sig` | Signature of the manifest, for online updates (only with a signing key) |

The manifest:

```json
{
  "version": "1.2.0",
  "tag": "v1.2.0",
  "size": 1217145,
  "sha256": "<64 hex digits>",
  "notes": "First 600 characters of the release text"
}
```

## Online update, step by step

1. The device fetches
   `https://github.com/<owner>/<repo>/releases/latest/download/abfahrtsmonitor.json`.
   The address is compiled in (`config.h`); the configuration page cannot
   supply one.
2. Every request is HTTPS with certificate verification against the root
   certificates built into the ESP32 Arduino core. Redirects are followed
   only to HTTPS addresses.
3. If the firmware contains a public key, the device fetches
   `abfahrtsmonitor.json.sig` of that release and refuses the manifest unless
   the signature matches.
4. The manifest must be well-formed and its version strictly newer than the
   running one. An older or equal release is never installed online.
5. The image is downloaded into the inactive app partition while its SHA-256
   is computed. Size and checksum must match the manifest. Only then is the
   new image made the one to boot.
6. The device restarts into the new firmware **on probation** (below).

If any step fails, the running firmware stays, and the configuration page
shows the reason.

## Manual upload

The configuration page accepts a `.bin` file. Any version can be uploaded,
which is the way to go back to an older release on purpose. If the firmware
contains a public key, the matching `.bin.sig` file has to be uploaded with it
and is verified before the image is made bootable.

## Probation and rollback

A newly installed firmware has to prove itself: it is confirmed once it has
joined the WiFi and received the time. If that has not happened three minutes
after start (`UPDATE_PROBATION_MS`), or the firmware crashes before, the
device returns to the previous firmware. A device without saved WiFi confirms
as soon as the firmware runs, so a firmware uploaded through the setup
network is kept.

This needs the previous firmware to still be in the other app partition, which
is the case after any over-the-air update, but not after flashing over USB.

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
openssl dgst -sha256 -sign firmware-signing-key.pem -out abfahrtsmonitor.bin.sig abfahrtsmonitor.bin
```

## Not covered

- **Flash encryption and secure boot.** Someone with physical access and a
  USB cable can read the WiFi password from the flash and write any firmware.
- **Hardware variants.** There is one image for one board (`esp32dev`). The
  manifest has no hardware field yet; a second board needs one before both
  share a release channel.
- **Automatic updates.** The device only updates when asked on its page.
- **An update server of your own.** Releases live on GitHub. Moving them means
  changing the addresses in `config.h` and shipping that firmware first.
