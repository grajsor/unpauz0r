#!/bin/sh
# release.sh [TAG] - makes the release TAG on this server, and a copy of it on GitHub. Without TAG it is
# the version in CMakeLists.txt.
#
# The files come from the ref refs/setups/TAG, which is no branch, so that no mirror takes it along:
# the setup, its .sha256, and text.md for the page. Nobody sees a release before all its files are there
# and are the right ones. Running it again goes on where it stopped, and changes nothing that is out.
#
# SERVER_TOKEN: may write releases here. PUBLIC_RELEASE_TOKEN: a GitHub token that may write the contents
# of PUBLIC_REPO.
set -eu

: "${SERVER:?}" "${REPO:?}"
# These are variables for trying it out against a stand-in.
GIT_URL=${GIT_URL:-$SERVER/$REPO.git}
PUBLIC_API=${PUBLIC_API:-https://api.github.com}
PUBLIC_REPO=${PUBLIC_REPO:-grajsor/unpauz0r}
PAUSE=${PAUSE:-10}  # Seconds between two looks for something GitHub does not have yet.
SETUP=unpauz0r-setup.exe

die() { echo "error: $*" >&2; exit 1; }

tag=${1:-v$(sed -n 's/^project(unpauz0r VERSION \([0-9.]*\) .*/\1/p' CMakeLists.txt)}
case $tag in *[!v0-9.]*) tag= ;; esac  # A line break too, which grep would pass.
printf '%s' "$tag" | grep -Eqx 'v[0-9]+\.[0-9]+\.[0-9]+' || die "usage: release.sh v1.2.3"

dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
trap 'exit 1' HUP INT TERM  # dash runs no EXIT trap for these by itself.
mkdir "$dir/files"

# ask WHERE WANTED WHAT CURL-ARGUMENTS: the answer is in $dir/answer and its HTTP code in $code. Any other
# code than WANTED ends the script (- takes every code). A token goes in on curl's input, as a command
# line can be read by every user.
ask() {
    where=$1; want=$2; what=$3; shift 3
    if [ "$where" = GitHub ]; then token=${PUBLIC_RELEASE_TOKEN:-}; else token=${SERVER_TOKEN:-}; fi
    token=$(printf '%s' "$token" | tr -d ' \r\n')
    code=$({ [ -z "$token" ] || printf 'header = "Authorization: Bearer %s"\n' "$token"; } \
        | curl -sS -m 300 -K - -H 'Accept: application/json' -o "$dir/answer" -w '%{http_code}' "$@") || code=000
    [ "$want" = - ] || [ "$code" = "$want" ] \
        || die "$what: $where answered HTTP $code $(jq -r '.message // empty' "$dir/answer" 2>/dev/null || true)"
}

# --- Here

here=$SERVER/api/v1/repos/$REPO
ask Forgejo - "release $tag" "$here/releases/tags/$tag"
if [ "$code" = 200 ] && jq -e '.draft == false' "$dir/answer" >/dev/null; then
    echo "$tag is here already"
else
    [ "$code" = 404 ] || [ "$code" = 200 ] || die "cannot tell whether $tag is here (HTTP $code)"
    git init -q "$dir/setup"
    if ! git -C "$dir/setup" fetch -q --depth 1 "$GIT_URL" "refs/setups/$tag" 2>/dev/null; then
        echo "no setup was sent for $tag, so there is nothing to do"
        exit 0
    fi
    git -C "$dir/setup" checkout -q FETCH_HEAD
    cd "$dir/setup"
    if [ ! -s "$SETUP" ] || [ ! -s text.md ]; then die "the setup or the text is missing"; fi
    sha256sum -c --status "$SETUP.sha256" || die "the setup is not the file that its .sha256 names"
    # Forgejo would make a tag that is missing.
    ask Forgejo 200 "tag $tag" "$here/tags/$tag"

    # What an earlier run has left.
    ask Forgejo 200 "the drafts" "$here/releases?draft=true&limit=50"
    for draft in $(jq -r --arg t "$tag" '.[] | select(.draft and .tag_name == $t) | .id' "$dir/answer"); do
        ask Forgejo 204 "deleting an unfinished draft" -X DELETE "$here/releases/$draft"
    done
    jq -n --arg t "$tag" --rawfile text text.md \
        '{tag_name: $t, name: ("unpauz0r " + $t[1:]), body: $text, draft: true, prerelease: false}' > "$dir/new"
    ask Forgejo 201 "making the draft" -H 'Content-Type: application/json' --data-binary "@$dir/new" "$here/releases"
    id=$(jq -r .id "$dir/answer")
    for name in "$SETUP" "$SETUP.sha256"; do
        ask Forgejo 201 "sending $name" -F "attachment=@$name" "$here/releases/$id/assets?name=$name"
        [ "$(jq -r .size "$dir/answer")" = "$(wc -c < "$name" | tr -d ' ')" ] || die "$name did not arrive whole"
    done
    ask Forgejo 200 "publishing $tag" -X PATCH -H 'Content-Type: application/json' -d '{"draft": false}' "$here/releases/$id"
    echo "$tag is here now: $(jq -r .html_url "$dir/answer")"
fi

# --- The copy on GitHub, of what the page here has

there=$PUBLIC_API/repos/$PUBLIC_REPO
[ -n "${PUBLIC_RELEASE_TOKEN:-}" ] || die "there is no PUBLIC_RELEASE_TOKEN, so $tag does not get to GitHub"
ask GitHub - "release $tag" "$there/releases/tags/$tag"
case $code in
    200) echo "$tag is on GitHub already"; exit 0 ;;
    404) ;;
    401) die "GitHub does not take PUBLIC_RELEASE_TOKEN: it is wrong or has run out" ;;
    *) die "cannot tell whether $tag is on GitHub (HTTP $code)" ;;
esac

ask Forgejo 200 "release $tag" "$here/releases/tags/$tag"
cp "$dir/answer" "$dir/release"
jq -r '.assets[] | "\(.name) \(.browser_download_url)"' "$dir/release" > "$dir/names"
while read -r name url; do
    printf '%s' "$name" | grep -Eqx '[A-Za-z0-9][A-Za-z0-9._-]*' || die "a file of $tag has an odd name"
    curl -fsSL -m 300 --retry 2 -o "$dir/files/$name" "$url" || die "$name could not be downloaded"
done < "$dir/names"
cd "$dir/files"
sha256sum -c --status "$SETUP.sha256" || die "$SETUP is not the file that its .sha256 names"

# The mirror may still be on its way. The id of the tag itself, not only that of its commit.
mine=$(git ls-remote "$GIT_URL" "refs/tags/$tag" | cut -f1)
[ -n "$mine" ] || die "there is no tag $tag here"
looks=1
while ask GitHub - "tag $tag" "$there/git/ref/tags/$tag"; [ "$code" != 200 ] || [ "$(jq -r .object.sha "$dir/answer")" != "$mine" ]; do
    [ "$looks" -lt 13 ] || die "GitHub does not have this tag $tag (HTTP $code): is the mirror stuck?"
    looks=$((looks + 1)); sleep "$PAUSE"
done

# A draft has no address by its tag: it is only in the list.
ask GitHub 200 "the releases" "$there/releases?per_page=100"
drafts=$(jq -r --arg t "$tag" '.[] | select(.draft and .tag_name == $t) | .id' "$dir/answer")
newest=$({ echo "$tag"; jq -r '.[] | select(.draft | not) | .tag_name' "$dir/answer"; } | sort -V | tail -n 1)
latest=false
if [ "$newest" = "$tag" ]; then latest=true; fi
for draft in $drafts; do ask GitHub 204 "deleting an unfinished draft" -X DELETE "$there/releases/$draft"; done

jq '{tag_name, name, body, prerelease, draft: true}' "$dir/release" > "$dir/new"
ask GitHub 201 "making the draft" --data-binary "@$dir/new" "$there/releases"
id=$(jq -r .id "$dir/answer")
upload=$(jq -r .upload_url "$dir/answer"); upload=${upload%%\{*}
for name in *; do
    ask GitHub 201 "sending $name" -H 'Content-Type: application/octet-stream' --data-binary "@$name" "$upload?name=$name"
done

# What GitHub says it has, against what was sent.
sent=$(for name in *; do echo "$name sha256:$(sha256sum < "$name" | cut -d' ' -f1)"; done | LC_ALL=C sort)
looks=1
while ask GitHub 200 "reading the draft" "$there/releases/$id"; jq -e 'any(.assets[]; .digest == null)' "$dir/answer" >/dev/null && [ "$looks" -lt 7 ]; do
    looks=$((looks + 1)); sleep "$PAUSE"
done
have=$(jq -r '.assets[] | "\(.name) \(.digest)"' "$dir/answer" | tr -d '\r' | LC_ALL=C sort)
[ "$have" = "$sent" ] || die "GitHub has other files than were sent, so $tag stays a draft"
ask GitHub 200 "publishing $tag" -X PATCH -d "{\"draft\": false, \"make_latest\": \"$latest\"}" "$there/releases/$id"
jq -e '.draft == false' "$dir/answer" >/dev/null || die "GitHub still has $tag as a draft"
echo "$tag is on GitHub: $(jq -r .html_url "$dir/answer")"
