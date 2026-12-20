#!/bin/sh
# beta-release.sh promote|withdraw <tag> [--dry-run] [--now] : the beta channel of a Peanuts Native app release (peanuts-docs/project/RELEASING.md, Beta channel).
#
# promote: a pre-release that has run a day (24 hours since it was published; --now skips the wait) becomes a full release, offered to every app.
# withdraw: a release with a fault that must reach nobody else goes back to a draft. No app offers a draft, also not the apps up to 0.1.10 that offer a
#   pre-release at once. Its tag stays. The fix is the next version (a hotfix vX.Y.Z.W): no app takes a lower version code, so nobody is moved back.
# Only app release tags (vX.Y.Z-N, vX.Y.Z.W), never the kits release. PN_APP_REPO names another repository (a fork). --dry-run shows the edit, makes none.
set -u
usage() { echo "usage: beta-release.sh promote|withdraw <tag> [--dry-run] [--now]" >&2; exit 2; }
[ $# -ge 2 ] || usage
what=$1 tag=$2
shift 2
dry=0 now=0
for a in "$@"; do case $a in --dry-run) dry=1 ;; --now) now=1 ;; *) usage ;; esac; done
case $what in promote|withdraw) ;; *) usage ;; esac
repo=${PN_APP_REPO:-igawa6/peanuts-native}
printf '%s\n' "$tag" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+(\.[0-9]+)?(-[0-9]+)?$' || { echo "beta-release: $tag is no app release tag (vX.Y.Z-N or vX.Y.Z.W)" >&2; exit 1; }
info=$(gh release view "$tag" --repo "$repo" --json isDraft,isPrerelease,publishedAt --jq '[.isDraft, .isPrerelease, .publishedAt] | @tsv') || { echo "beta-release: no release $tag in $repo" >&2; exit 1; }
draft=$(printf '%s' "$info" | cut -f1) pre=$(printf '%s' "$info" | cut -f2) at=$(printf '%s' "$info" | cut -f3)
run() { if [ $dry = 1 ]; then echo "would run: $*"; else "$@"; fi; }

case $what in
promote)
    [ "$draft" = false ] || { echo "beta-release: $tag is a draft: publish it as a pre-release first" >&2; exit 1; }
    [ "$pre" = true ] || { echo "$tag is a full release already"; exit 0; }
    if [ $now = 0 ]; then
        # GNU date (Linux, Git for Windows), else BSD date (macOS)
        t=$(date -u -d "$at" +%s 2>/dev/null || date -u -j -f %Y-%m-%dT%H:%M:%SZ "$at" +%s 2>/dev/null) || { echo "beta-release: cannot read the publish time '$at'" >&2; exit 1; }
        age=$(( $(date -u +%s) - t ))
        [ $age -ge 86400 ] || { echo "beta-release: $tag is a pre-release for $((age / 3600)) hours. A beta runs a day before it becomes a full release; --now promotes it anyway" >&2; exit 1; }
    fi
    run gh release edit "$tag" --repo "$repo" --prerelease=false
    [ $dry = 1 ] || echo "$tag is a full release" ;;
withdraw)
    [ "$draft" = false ] || { echo "$tag is a draft already"; exit 0; }
    run gh release edit "$tag" --repo "$repo" --draft=true
    [ $dry = 1 ] || echo "$tag is a draft again: no app offers it. Publish the fix as the next version" ;;
esac
