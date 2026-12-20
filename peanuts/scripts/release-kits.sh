#!/bin/sh
# Publishes the build kits of a release (peanuts-docs/development/BUILD-KITS.md) to the kits pre-release of its line in the app's own repository ("kits" for 0.1.x,
# "kits-<major>.<minor>" from 0.2.0 on: kits.py tag), where a remote APK
# (-PnxKits=remote: a release built after its kits are published) downloads them. Run it after the release APK is built, from the same tree:
#
#   PN_PREWARM_SEEDS=<the release seeds> python3 peanuts/scripts/kits.py build --version <version>   (writes android/app/build/nxkits)
#   peanuts/scripts/release-kits.sh <version> [--only <title ID>]... [--allow] [--dry-run]
#   peanuts/scripts/release-kits.sh --mods [--dry-run]
#
# --mods publishes the mod kits alone (BUILD-KITS.md, "Mod kits") to the release of the tree's line (peanuts/VERSION): they belong to no app version of it, so a fix of a mod's conversion is this from a tree that has it
# committed. A version's publish without --only brings them along: its APK names them. Their list (modkits.tsv) is signed like the rest, and no mod kit is ever deleted:
# a player can go back to every version.
#
# In this order, and nothing is uploaded before every check passed:
# - kits.py verify: every kit and the manifest are right (with every release game's kit, or each --only game's);
# - the profiles are committed (dm/games has no change, new or ignored file): a published kit must come back from the tagged tree byte for byte;
# - a fix (this version's manifest is published already) changes nothing outside dm/games/<title ID>/ and peanuts/kits/, and no patches.py, against the release's tag
#   v<version>-N, the highest N (or v<version>): the app version's own tools and host read the kit. --allow publishes anyway. The first publish of a version takes every game;
#   --only <title ID> then publishes those games' kits into the published manifest and keeps every other row. A game's patch tables (patches.tsv) are data and
#   ride in its kit, so a fix may change them (kits.py verify reads them with the rewriter's own reader); they are in the game's rewrite key, so each
#   player's pack of that game rewrites its game code once at its next build (shaders are kept), and the script names such games;
# - the versions: each kit is the one its game's newest version stands for (kits.py verify; kits.py next and kits.py stamp write them, peanuts/kits/games/), no
#   published version has another kit, and none is gone.
# Then it makes the line's release when it is not there (a pre-release, never Latest; the updater only offers releases with an .apk, so it ignores this
# one), uploads the kits whose file is not there yet (a kit's name carries its SHA-256: an unchanged kit is never uploaded twice, a fixed one is a new file
# no cache can confuse with the old), the manifest kits-<version>.tsv and the game index kits-index-<version>.tsv over the old ones (a fix with --only
# changes those games' rows only) and the history (kits.py history) as kits-history.tsv, and deletes the kits no manifest of the last three versions names.
#
# --dry-run checks everything and downloads what it compares with, but uploads, deletes and writes nothing: each such step is printed.
# PN_KITS_REPO=<owner/name> publishes to another repository, for a test.
# PN_KITS_KEY=<private key file> signs the manifest, the index and the history (kits.py sign): a remote app takes none of them unsigned, so a publish
# without it is refused; a dry run without it says what it would sign.
#
# Developed by @davdxpx.

set -eu
cd "$(git rev-parse --show-toplevel)"
usage='usage: release-kits.sh <version> [--only <title ID>]... [--allow] [--dry-run], or release-kits.sh --mods [--dry-run]'
version='' only='' allow='' dry='' mods=''
while [ $# -gt 0 ]; do
    case $1 in
        --only) [ $# -ge 2 ] || { echo "$usage" >&2; exit 2; }; only="$only $2"; shift 2 ;;
        --allow) allow=1; shift ;;
        --dry-run) dry=1; shift ;;
        --mods) mods=1; shift ;;
        -*) echo "$usage" >&2; exit 2 ;;
        *) [ -z "$version" ] || { echo "$usage" >&2; exit 2; }; version=$1; shift ;;
    esac
done
[ -n "$version$mods" ] && [ -z "$version" -o -z "$mods" ] && [ -z "$only$allow" -o -z "$mods" ] || { echo "$usage" >&2; exit 2; }
key=${PN_KITS_KEY:-}
[ -n "$key" ] || [ -n "$dry" ] || { echo "PN_KITS_KEY=<the releases' private key file> is not set: the app takes no manifest, index or history unsigned" >&2; exit 1; }
repo=${PN_KITS_REPO:-igawa6/peanuts-native}
dir=android/app/build/nxkits
manifest=$dir/kits-$version.tsv
index=$dir/kits-index-$version.tsv
kits() { python3 peanuts/scripts/kits.py "$@"; }
# the release of this version's line (BUILD-KITS.md, "One release a line"): kits for 0.1.x, kits-<major>.<minor> from 0.2.0 on; --mods: the tree's line
kits_tag=$(kits tag ${version:+"$version"}) line=${kits_tag#kits}; line=${line#-}
run() { if [ -n "$dry" ]; then echo "would run: $*"; else "$@"; fi; }
only_args=''
for id in $only; do only_args="$only_args --only $id"; done

if [ -z "$mods" ]; then
[ -f "$manifest" ] || { echo "no $manifest: run python3 peanuts/scripts/kits.py build --version $version first" >&2; exit 1; }
head -1 "$manifest" | grep -q "	app $version	" || { echo "$manifest is not for $version" >&2; exit 1; }

# the kits are right
if [ -n "$only" ]; then kits verify "$dir" $only_args; else kits verify "$dir" --complete; fi

# the profiles and the versions are committed
dirty=$(git status --porcelain --ignored --untracked-files=all -- dm/games peanuts/kits/games)
if [ -n "$dirty" ]; then
    echo "dm/games or peanuts/kits/games is not as committed, so the kits could not be made again from the tag:" >&2
    echo "$dirty" | sed 's/^/  /' >&2
    [ -n "$allow" ] || { echo "(--allow publishes anyway)" >&2; exit 1; }
fi
fi   # not --mods

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/online" "$tmp/prev"
release=''
if gh release view "$kits_tag" --repo "$repo" >/dev/null 2>&1; then
    release=1
    gh release view "$kits_tag" --repo "$repo" --json assets --jq '.assets[].name' > "$tmp/there"
else
    : > "$tmp/there"
fi
fetch() { [ -f "$2/$1" ] || gh release download "$kits_tag" --repo "$repo" --pattern "$1" --dir "$2" >/dev/null; }
made=$release   # the release is there, or was made by this run
make_release() {
    [ -n "$made" ] || run gh release create "$kits_tag" --repo "$repo" --prerelease --title "Build kits${line:+ $line}" \
        --notes "Each game's build kit for the app's builds, one manifest per app version and the kits' history, and the mod kits with their list. The app downloads them itself; nothing to do here. Developed by @davdxpx."
    made=1
}

# the mod kits: checked and their list signed (mod_list: the list to publish, '' when there is nothing new) before anything is uploaded
moddir=android/app/build/nxmodkits mod_list=''
mod_check() {
    dirty=$(git status --porcelain --ignored --untracked-files=all -- 'dm/games/*/mod_ports' peanuts/kits/mods peanuts/catalog)   # the list carries the catalogue's entries
    if [ -n "$dirty" ]; then
        echo "the mod kits' recipes or notes, or the catalogue, are not as committed, so they could not be made again from the tree:" >&2
        echo "$dirty" | sed 's/^/  /' >&2
        exit 1
    fi
    kits mods build "$moddir"
    kits mods verify "$moddir"
    online=-
    if grep -qx modkits.tsv "$tmp/there"; then fetch modkits.tsv "$tmp/online"; online=$tmp/online/modkits.tsv; fi
    kits mods merge "$online" "$moddir/modkits.tsv" > "$tmp/modkits.tsv"
    if [ "$online" != - ] && cmp -s "$online" "$tmp/modkits.tsv"; then echo "mod kits on $repo: nothing new"; return 0; fi
    if ! grep -q "^kit" "$tmp/modkits.tsv"; then echo "mod kits: no port has its 1.0.0 yet, nothing to publish"; return 0; fi
    if [ -n "$key" ]; then kits sign "$key" "$tmp/modkits.tsv"; else echo "would sign with PN_KITS_KEY: modkits.tsv"; fi
    mod_list=$tmp/modkits.tsv
}
mod_publish() {
    [ -n "$mod_list" ] || return 0
    make_release
    n=0
    for f in $(awk -F'\t' 'NR == FNR { if ($1 == "kit") here[$7] = 1; next } $1 == "kit" && ($7 in here) { print $7 }' "$moddir/modkits.tsv" "$mod_list"); do
        if grep -qx "$f" "$tmp/there"; then continue; fi
        run gh release upload "$kits_tag" "$moddir/$f" --repo "$repo"
        n=$((n + 1))
    done
    run gh release upload "$kits_tag" "$mod_list" "$mod_list.sig" --repo "$repo" --clobber
    echo "mod kits on $repo: $n uploaded, and the list${dry:+ (dry run: nothing changed)}"
}
if [ -n "$mods" ]; then
    mod_check
    mod_publish
    exit 0
fi

# a fix changes only the profiles
if grep -qx "kits-$version.tsv" "$tmp/there"; then
    # the release's newest tag: v<version>-N with the highest N (a version tagged again for a re-release, v0.2.0-2, is the one players have)
    tag=$(git tag -l "v$version-*" | grep -E "^v$(echo "$version" | sed 's/[.]/\\./g')-[0-9]+\$" | sort -t- -k2,2n | tail -1 || true)
    [ -n "$tag" ] || tag=v$version   # a hotfix may be tagged without the -N (v0.1.11.1, peanuts-docs/development/UPDATES.md)
    if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
        changed=$(git diff --name-only "$tag")
        # code (a profile's patches.py) never comes with a kit: a change to it needs an app release, like a change to the tools
        outside=$( { echo "$changed" | grep -Ev '^(dm/games/[0-9A-F]{16}/|peanuts/kits/)'; echo "$changed" | grep -E '^dm/games/[0-9A-F]{16}/.*\.py$'; } | grep . || true)
    else
        outside="(no tag $tag to compare with)"
    fi
    if [ -n "$outside" ]; then
        echo "kits-$version.tsv is published, so this is a fix, and the tree differs from $tag outside dm/games/<title ID>/ and peanuts/kits/, or in code:" >&2
        echo "$outside" | sed 's/^/  /' >&2
        [ -n "$allow" ] || { echo "a fix must not change the tools or a patches.py, which only an app release brings (--allow publishes the kits without it)" >&2; exit 1; }
    fi
    # patch tables are kit data, but they are in the game's rewrite key (pack_android.py rewrite_keys, the launcher's RewriteKey): say what that means for players
    tables=$(echo "${changed:-}" | grep -E '^dm/games/[0-9A-F]{16}/patches\.tsv$' || true)
    if [ -n "$tables" ]; then
        echo "the fix changes patch tables (patches.tsv): each player's pack of these games rewrites its game code once at its next build (shaders are kept):"
        echo "$tables" | sed 's/^/  /'
    fi
    if [ -n "$only" ]; then
        fetch "kits-$version.tsv" "$tmp/online"
        kits merge "$tmp/online/kits-$version.tsv" "$manifest" $only_args > "$tmp/kits-$version.tsv"
        # the index likewise: the published one with these games' rows, or these rows alone (the app keeps its own row of every other game)
        published=-
        if grep -qx "kits-index-$version.tsv" "$tmp/there"; then fetch "kits-index-$version.tsv" "$tmp/online"; published=$tmp/online/kits-index-$version.tsv; fi
        kits merge "$published" "$index" $only_args > "$tmp/kits-index-$version.tsv"
    else
        cp "$manifest" "$tmp/kits-$version.tsv"
        cp "$index" "$tmp/kits-index-$version.tsv"
    fi
elif [ -n "$only" ]; then
    echo "kits-$version.tsv is not published yet: the first publish of a version takes every game (no --only)" >&2
    exit 1
else
    cp "$manifest" "$tmp/kits-$version.tsv"
    cp "$index" "$tmp/kits-index-$version.tsv"
fi

# a published version never changes: against every published manifest, and the published history has no version the tree lacks
old=''
for f in $(grep -E '^kits-[0-9][0-9.]*\.tsv$' "$tmp/there" || true); do fetch "$f" "$tmp/online"; old="$old $tmp/online/$f"; done
if grep -qx kits-history.tsv "$tmp/there"; then fetch kits-history.tsv "$tmp/online"; old="$old --history $tmp/online/kits-history.tsv"; fi
kits published "$tmp/kits-$version.tsv" $old
kits history "$tmp/kits-history.tsv"

# sign, before anything is uploaded: a key that is not the APK key's pair stops here
signed="$tmp/kits-$version.tsv $tmp/kits-index-$version.tsv $tmp/kits-history.tsv"
if [ -n "$key" ]; then kits sign "$key" $signed; else echo "would sign with PN_KITS_KEY: kits-$version.tsv, kits-index-$version.tsv, kits-history.tsv"; fi
if [ -z "$only" ] && [ -d peanuts/kits/mods ]; then mod_check; fi

# publish
make_release
new=0 kept=0 bytes=0
for f in $(awk -F'\t' '!/^#/ { print $3 }' "$tmp/kits-$version.tsv"); do
    if grep -qx "$f" "$tmp/there"; then kept=$((kept + 1)); continue; fi
    [ -f "$dir/$f" ] || { echo "$f: the manifest names it, neither $dir nor the release has it" >&2; exit 1; }
    run gh release upload "$kits_tag" "$dir/$f" --repo "$repo"
    new=$((new + 1)); bytes=$((bytes + $(wc -c < "$dir/$f")))
done
for f in $signed; do run gh release upload "$kits_tag" "$f" "$f.sig" --repo "$repo" --clobber; done

# prune: the kits no manifest of the last three versions names (nor this one's)
cp "$tmp/kits-$version.tsv" "$tmp/keep-$version.tsv"
for v in $( { sed -n 's/^kits-\([0-9].*\)\.tsv$/\1/p' "$tmp/there"; echo "$version"; } | sort -u -t. -k1,1n -k2,2n -k3,3n -k4,4n | tail -3); do   # a hotfix X.Y.Z.W is a version of its own
    [ -f "$tmp/keep-$v.tsv" ] || { fetch "kits-$v.tsv" "$tmp/online" && cp "$tmp/online/kits-$v.tsv" "$tmp/keep-$v.tsv"; }
done
awk -F'\t' '!/^#/ { print $3 }' "$tmp"/keep-*.tsv | sort -u > "$tmp/keep"
gone=0
for f in $(grep -x 'kit-[0-9A-F]*-[0-9a-f]*\.zip' "$tmp/there" || true); do
    grep -qx "$f" "$tmp/keep" && continue
    run gh release delete-asset "$kits_tag" "$f" --repo "$repo" -y
    gone=$((gone + 1))
done

mod_publish
echo "build kits for $version on $repo: $new uploaded ($((bytes / 1024)) KB), $kept already there, $gone old ones deleted${dry:+ (dry run: nothing changed)}"
