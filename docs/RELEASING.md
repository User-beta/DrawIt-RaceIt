# Releasing DrawIt-RaceIt

A release is a GitHub release in `User-beta/DrawIt-RaceIt` holding four files:

| File | What it is |
|---|---|
| `DrawIt-RaceIt-Setup-<version>.exe` | the installer, which also performs silent updates |
| `DrawIt-RaceIt-<version>-portable.zip` | the game folder, runs without installing (does not update itself) |
| `update.json` | version, "what's new" lines, Setup address, size and SHA-256 |
| `update.json.sig` | ECDSA P-256 / SHA-256 signature of the exact bytes of `update.json` (hex, r‖s) |

Installed games read
`https://github.com/User-beta/DrawIt-RaceIt/releases/latest/download/update.json` (and `.sig`) when
they start (Settings → Updates can turn that off) and from Settings → **Check for updates**. A game
only trusts `update.json` if the signature matches the public key compiled into it
(`game/update_key.h`), and only runs the downloaded Setup if its size and SHA-256 match. Setup then
runs with `/S /WAIT=<pid> /LAUNCH`: it waits for the game to close, installs over the old copy in the
same folder (keeping the shortcut choices), and starts the new version.

## Publishing a version

1. Set the new version in `VERSION` (for example `0.0.3`).
2. Add a section `## DrawIt-RaceIt 0.0.3` at the top of `RELEASE_NOTES.md`. Its bullet lines are
   the "what's new" text shown in the game and on the release page.
3. Test locally:
   ```powershell
   .\tools\package.ps1 -Test     # build, unit and render tests, installer, install / run / uninstall
   .\tools\test-update.ps1       # an old test version updates itself to a newer one (local server)
   ```
4. Commit, push, then tag and push the tag:
   ```powershell
   git tag v0.0.3
   git push origin v0.0.3
   ```
5. The **Release** workflow (`.github/workflows/release.yml`) checks that the tag matches `VERSION`
   and that release notes exist, builds and tests everything, signs `update.json` with the
   `DRAWITRACEIT_UPDATE_SIGNING_KEY` secret and publishes the release as the latest one. From then on, installed
   games offer the update.

## The signing key

- The private key lives in `%USERPROFILE%\.drawit-raceit\update-signing-key.json` on the developer
  PC and in the repository secret `DRAWITRACEIT_UPDATE_SIGNING_KEY` (GitHub → Settings → Secrets and variables →
  Actions → New repository secret; the value is the whole content of that file). It is never
  committed.
- Keep a backup of that file somewhere safe (a password manager, for example). Without it, new
  releases cannot be signed for games that are already installed.
- `tools\make-signing-key.ps1` creates a key and prints the public half for `game/update_key.h`. It
  refuses to overwrite an existing key. Replacing the key means every installed copy must be
  updated by hand once, because old games only trust the old key.
- If the key leaks: create a new one, put its public half in `game/update_key.h`, publish a release
  signed with the **old** key that contains the new public key, then switch the secret to the new
  key.

## Signing locally

`tools\make-update-json.ps1 -Setup dist\DrawIt-RaceIt-Setup-<version>.exe` writes `update.json` and
`update.json.sig` next to the Setup, using the key file (or `UPDATE_SIGNING_KEY` if set). `-Url`
changes the download address; the update test uses it to point at a local server.
