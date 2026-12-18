#!/usr/bin/env bash
# Publishes release/b<N> (from scripts/fork_release.sh) for this fork:
#
#   - a GitHub release, tag arrow-b<N> on HEAD, with the update file, the USB image and SHA256SUMS;
#   - the update feed on the gh-pages branch: firmware/latest.json and the newest update file, which
#     GitHub Pages serves at https://<owner>.github.io/<repo>/firmware/ for the clock's /update page.
#     Pages sends Access-Control-Allow-Origin: *, which the page needs; release downloads don't.
#
# The tag does not match the upstream workflows' "v-*", so they stay idle.
#
# Usage: scripts/fork_publish.sh <N> [remote, default fork]

set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
GH=${GH:-gh}
build=${1:?usage: fork_publish.sh <build> [remote]}
remote=${2:-fork}
dir="$ROOT/release/b$build"
tag="arrow-b$build"
cd "$ROOT"

[[ -f $dir/latest.json ]] || { echo "No release files in $dir; run scripts/fork_release.sh" >&2; exit 1; }
[[ -z $(git status --porcelain --untracked-files=no) ]] || { echo "Commit first: the tag goes on HEAD" >&2; exit 1; }
url=$(git remote get-url "$remote")
repo=$(sed -E 's#(git@github.com:|https://github.com/)##; s#\.git$##' <<<"$url")
update=$(python3 -c "import json,sys; print(json.load(open(sys.argv[1]))['file'])" "$dir/latest.json")
version=$(python3 -c "import json,sys; print(json.load(open(sys.argv[1]))['version'])" "$dir/latest.json")

git push "$remote" HEAD
git tag -a "$tag" -m "Graph, value and arrow fork, build $build"
git push "$remote" "$tag"
"$GH" release create "$tag" --repo "$repo" --verify-tag --latest \
    --title "Graph, value and arrow fork $version build $build" \
    --notes "Install over WiFi from the clock's /update page (Download and install, or pick ${update}).

First time, or a clock that has no /update page yet: write the complete image *-full.bin at address 0x0 over USB (see docs/flashing-tc001.md). That changes the flash layout, so the clock's settings start fresh unless you carry them over as that guide shows." \
    "$dir"/*.bin "$dir/SHA256SUMS"

# The feed: a gh-pages branch holding only the newest release, so old binaries don't pile up there.
work=$(mktemp -d)
trap 'git worktree remove --force "$work" >/dev/null 2>&1 || true' EXIT
if git ls-remote --exit-code --heads "$remote" gh-pages >/dev/null; then
    git fetch -q "$remote" gh-pages
    git worktree add -q "$work" FETCH_HEAD
    git -C "$work" switch -q -C gh-pages
else
    git worktree add -q --detach "$work"
    git -C "$work" switch -q --orphan gh-pages
fi
git -C "$work" rm -rq --ignore-unmatch . >/dev/null
mkdir -p "$work/firmware"
cp "$dir/latest.json" "$dir/$update" "$work/firmware/"
touch "$work/.nojekyll"
cat >"$work/index.html" <<EOF
<!DOCTYPE html><meta charset="utf-8"><title>Nightscout Clock fork: firmware feed</title>
<p>The update feed for the Graph, value and arrow fork of Nightscout Clock. Clocks read
<a href="firmware/latest.json">firmware/latest.json</a> from their /update page.
Releases: <a href="https://github.com/$repo/releases">github.com/$repo/releases</a>.</p>
EOF
git -C "$work" add -A
git -C "$work" commit -q -m "Feed: $version build $build"
git -C "$work" push -q "$remote" gh-pages

# Pages, once: served from the gh-pages branch.
if ! "$GH" api "repos/$repo/pages" >/dev/null 2>&1; then
    "$GH" api -X POST "repos/$repo/pages" -f "source[branch]=gh-pages" -f "source[path]=/" >/dev/null
    echo "GitHub Pages turned on for $repo (gh-pages); the first deploy takes a minute or two."
fi
echo "Published $tag; feed at https://${repo%%/*}.github.io/${repo##*/}/firmware/latest.json"
