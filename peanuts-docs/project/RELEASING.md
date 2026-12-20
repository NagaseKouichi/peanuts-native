# Releasing

Version numbers, tags, version codes, hotfix branches and the beta channel of the Peanuts Native app. How the app finds and installs an update is
[UPDATES.md](../development/UPDATES.md); build kits are [BUILD-KITS.md](../development/BUILD-KITS.md).

## Version numbers

`X.Y.Z.W`, in `peanuts/VERSION` and `-PnxVersion`:

- `Y` is a large release (0.2.0), `Z` a regular one (0.1.11).
- `W` is a hotfix of `X.Y.Z` (0.1.11.1): fixes only, nothing new. A version without it is `W` = 0 and is written with three numbers.

After a change to `peanuts/VERSION`, run `peanuts/scripts/games_catalog.py` and `peanuts/scripts/issue_forms.py` (CI checks both).

## Tags

- A regular or large release is tagged `vX.Y.Z-1`. 0.1.1 and 0.1.2 take only a bare `vX.Y.Z` and close on Android 13 and older when their update page opens,
  so every release tag keeps a `-<number>`. The `-<number>` is not part of the version: `v0.1.11-2` is never offered to 0.1.11.
- A hotfix is tagged `vX.Y.Z.W` (`v0.1.11.1`). Every app up to 0.1.10 matches a tag whole against three numbers and passes over a hotfix tag, with or
  without a `-<number>`: no offer, no page, so 0.1.1 and 0.1.2 cannot close on it. Only apps from 0.1.11 on are offered a hotfix. Older apps get it in
  two steps, through the `vX.Y.Z-1` release, so that release stays published.

## Version code

Without `-PnxVersionCode`, `android/app/build.gradle` computes it from `-PnxVersion`: `X·10⁷ + Y·10⁵ + Z·10² + W` (0.1.11 is 101100, 0.1.11.1 is 101101,
0.2.0 is 200000). It rises with every release and hotfix, and Android and the updater (`ApkCheck`) refuse a lower one. `Y` up to 99, `Z` up to 999 and `W`
up to 99 fit; another version stops the build unless `-PnxVersionCode` is given. A build without a version (`0.1-bringup`) keeps version code 1.

## Branches

- Every fix lands on `dev` first.
- A hotfix is made on `hotfix-X.Y.Z.W`, branched from the release's tag (`vX.Y.Z-1`, or the previous hotfix's tag). It takes only the fixes, cherry-picked
  from `dev` (`git cherry-pick -x`), and sets `peanuts/VERSION` to `X.Y.Z.W`. The hotfix is built and tagged from that branch.

## Beta channel

Every app release and hotfix is published as a GitHub pre-release first (`gh release create <tag> --prerelease`). After a day without a regression it is
made a full release, with the same tag and APK:

```sh
peanuts/scripts/beta-release.sh promote v0.1.12-1        # refuses before 24 hours; --now to promote anyway, --dry-run to see the edit
peanuts/scripts/beta-release.sh withdraw v0.1.12-1       # a fault that must reach nobody else: the release becomes a draft again
```

A withdrawn release is offered by no app, old or new. Its tag stays. Players who installed it keep it, since no app takes a lower version code; the fix
reaches them as the next version, a hotfix `vX.Y.Z.W` (published as a pre-release like any other).

What the app does, from 0.1.11 on:

- It offers a pre-release only with Settings › App › **Beta updates** on (off by default). Drafts are never offered, and neither are the kits releases (`kits`, `kits-0.2`, ...: their tags are no version tags).
- The update page marks a pre-release as a beta: "(beta)" after the version, and a note on what a beta is. Home's and Settings' update lines say
  "(beta)" too.
- It knows when the version that runs is a pre-release (the release of its own version is one) and says "a beta" on the update page. With the switch off it
  adds that the next update is a full release.
- Switching **Beta updates** on checks again at once. Switching it off drops a beta on offer at once, with what was downloaded of it, unless Android is
  installing it already; then it checks again. A check the switch starts says nothing when it fails.
- A check that started before the switch changed never brings a beta back after it went off.

Apps up to 0.1.10 do not know the switch and offer a pre-release like a full release, at once. A withdrawn release reaches none of them either.

## Build kits of a hotfix

A remote app reads only the signed manifest and index of its own version (`kits-<version>.tsv`, `kits-index-<version>.tsv`), never another version's.
A hotfix therefore publishes its own, before its APK as every release does: `kits.py build --version X.Y.Z.W`, then `release-kits.sh X.Y.Z.W` from the
hotfix branch. Kits that did not change keep their file names and are not uploaded again. The prune keeps the kits of the last three versions, and a
hotfix counts as one of them.

## Without a new APK

Game profiles, shader maps and build kits keep coming through the kits release of the version's line (`peanuts/scripts/release-kits.sh`, [BUILD-KITS.md](../development/BUILD-KITS.md)).
A change to the app's code, its tools or a profile's `patches.py` needs an app release or a hotfix.
