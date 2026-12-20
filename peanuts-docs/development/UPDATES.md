# App updates

How the app finds, downloads and installs its own newer version (`dev.peanuts.update`, `dev.peanuts.ui.UpdatePage`). Upstream's `Updater` still asks the sources and
picks the release (`UpdateCheck`); everything after that is here, through marked hooks in `Updater`. A build kit's download is
[BUILD-KITS.md](BUILD-KITS.md).

## What the player sees

- Once a start the app asks GitHub for a newer version (a pre-release only with **Beta updates** on). A newer one opens its page once. After that a button in Home's header (its caption: **Update**, the percent,
  **Paused**, **Install**) and Settings › App › **App update** lead to it. **Skip** removes the button until the next version; **Check for updates** still finds it.
- A pre-release is a beta: "(beta)" after its version, and on its page a note on what that means. Switching **Beta updates** changes the offer at once
  (`Updates.betaChanged`, [RELEASING.md](../project/RELEASING.md#beta-channel)).
- **Update** downloads, checks and hands the file to Android, which always asks. Leaving the page does not stop the download; the app closing pauses it.
- Every failure says what happened, what is kept and what to do (`Problem`), with the button that does it. The installed app stays as it is, always.
- After the update a pop-up says so. Settings › App › **Changelog** opens the notes of the version that runs in the same view: kept by the update, else asked of GitHub
  once when the player opens it, and shown without internet after that.

Nothing is downloaded or installed unless the player asked for it. A finished download goes on to Android's question by itself only while its page is open.

## The parts

| Class | What |
|---|---|
| `Updates` | The state (`Phase`): it outlives a screen, and a process finds its files. The check, the download, the install, what the screens draw |
| `ApkDownload` | The file: `cache/app-update/update.part`, `.apk`, `.tsv`. Plain Java |
| `HttpWeb` | Its HTTP: https only, no redirect followed |
| `ApkCheck`, `Install` | What an APK must be, Android's installer and its answers |
| `Problem` | Every failure's words and the next step. Plain Java |
| `TestRelease` | A release in a folder, test builds only |
| `ui.UpdatePage`, `ReleaseView`, `UpdateHint` | The page, its notes, the button on Home |
| `ui.GitHubText.parseRelease` | The notes' Markdown and HTML as blocks. Plain Java |

## The download

- The release must list a size and a SHA-256, and the link must be on its source's hosts. Every redirect is followed by hand and checked the same way
  (`github.com`, `objects.githubusercontent.com` and, for the APK only, `release-assets.githubusercontent.com`, where GitHub keeps release files).
- It goes on where it stopped (`Range` with `If-Range`). Bytes of an earlier run that turn out wrong are dropped and the whole file is asked for once more; a file that
  is wrong again is deleted. A checked file is checked again when it is written into Android's installer, so no file changed in between is installed.
- Before it starts: room for the rest, for the copy Android makes, and 64 MB. Before each connection: a metered network needs the player's yes.
- Up to four tries that bring nothing new, slower each time. 403 and 429 are GitHub's limits (60 requests an hour for an address): the message names the time.

## The install

`Install` refuses while a game or a build runs, reads the APK first (this app, its signer or one its key was rotated from, no lower version code) and always asks for
Android's own question (`USER_ACTION_REQUIRED`). The question is shown when the app is in front: Android drops a screen opened from the background. Sessions an earlier
process left are removed at the start. The file is kept until the new version runs, so a refused or cancelled install costs no second download.

## The notes

A release's body is untrusted text: no HTML is run, only https links open (in the browser, on a tap), pictures come only from the hosts `UpdateCheck.allowedImage` allows
and otherwise show their alternative text. Length, lines, blocks and nesting are bounded; a text that breaks the parser is shown as text. Read: headings, lists, tables,
quotes and GitHub's notes, code, pictures and folded sections (`<details>`), up to GitHub's 125,000 characters.

A picture attached to a release on github.com (`github.com/user-attachments/assets/<id>`) redirects to GitHub's own attachment storage. The app follows that one redirect
(`UpdateCheck.allowedImageRedirect`); the storage is never asked for directly. A picture that cannot be had leaves its alternative text, or nothing when the title under it
says the same.

## For a release

- One `.apk` in a release: every app up to 0.1.10 takes the first one in the list.
- Tags, hotfixes (`vX.Y.Z.W`, seen from 0.1.11 on), version codes and the beta channel (pre-releases only with Settings › App › **Beta updates**): [RELEASING.md](../project/RELEASING.md).
- A release's SHA-256 is GitHub's own digest of the file; without one the app does not install it.

## Trying it

A test build reads `update.txt` in its files folder (`Android/data/<app>/files`); the release never does. `dir=<folder>` takes a release from a folder: `releases.json`
as GitHub's API gives it (a tag, `assets[]` with `name`, `size`, `digest`, `browser_download_url` on github.com) and the APK under the link's last part.
`version=0.1.9` is the version the app takes as its own, `kbs=400` the speed, `cut=3000000` breaks each answer there, `offline=1` and `metered=1` are the network.
`adb shell am start -n <app>/dev.nxnative.android.MainActivity --ez release_page_sample true` opens the page with a sample.

Tests: `peanuts/tests/test_app_update.py`, `test_github_text.py`, `dm/tools/tests/test_android_update.py`.
