# Omago's clipboard capture, run by `wl-paste --watch` on every new
# selection with the selection on stdin; $1 is Omago's clipboard folder
# (0700). Prints one JSON line per copy. Images and text of 30720 bytes or
# more are saved in that folder under their hash; shorter text travels in
# the JSON line, never on a command line. Password managers' copies
# (x-kde-passwordManagerHint, CLIPBOARD_STATE sensitive) are dropped before
# anything is read or written. Ported from omacast's ClipboardWatcher.qml
# (MIT, (c) 2026 typecraft and omacast contributors).
dir=$1
umask 077
[[ ${CLIPBOARD_STATE:-} == data ]] || exit 0
tmp=$(mktemp -p "$dir" .capture.XXXXXX) || exit 0
trap 'rm -f -- "$tmp"' EXIT
types=$(timeout 1s wl-paste --list-types 2>/dev/null)
grep -qx x-kde-passwordManagerHint <<<"$types" && exit 0
# The selection's owner streams the copy and can stall; a cut-off copy is
# dropped.
timeout 2s cat >"$tmp" 2>/dev/null || exit 0
hash_of() { local h; h=$(md5sum <"$1") && echo "${h%% *}"; }
image=$(grep -m1 -xE "image/(png|jpeg|webp|gif|bmp)" <<<"$types")
if [[ $image ]]; then
  timeout 2s wl-paste --type "$image" >"$tmp" 2>/dev/null && [[ -s $tmp ]] || exit 0
  hash=$(hash_of "$tmp") || exit 0
  ext=${image#image/}; [[ $ext == jpeg ]] && ext=jpg
  file=$dir/$hash.$ext
  [[ -e $file ]] || mv -- "$tmp" "$file" || exit 0
  jq -cn --arg mime "$image" --arg path "$file" --arg hash "$hash" --argjson bytes "$(stat -c %s -- "$file")" \
    '{type:"image", mime:$mime, path:$path, hash:$hash, bytes:$bytes}'
  exit 0
fi
grep -qE "^(text/|UTF8_STRING$|STRING$|TEXT$)" <<<"$types" || exit 0
mime=text/plain
# Files copied in a file manager: their URI list, not the paths as text.
if grep -qx text/uri-list <<<"$types"; then
  uris=$(timeout 2s wl-paste --type text/uri-list 2>/dev/null)
  if [[ $uris == file://* ]]; then printf %s "$uris" >"$tmp"; mime=text/uri-list; fi
fi
[[ -s $tmp ]] || exit 0
bytes=$(stat -c %s -- "$tmp")
hash=$(hash_of "$tmp") || exit 0
if (( bytes >= 30720 )); then
  file=$dir/file-$hash.txt
  [[ -e $file ]] || cp -- "$tmp" "$file" || exit 0
  head -c 30720 -- "$file" | jq -cRs --arg mime "$mime" --arg path "$file" --arg hash "$hash" --argjson bytes "$bytes" \
    '{type:"text", text:., mime:$mime, path:$path, hash:$hash, bytes:$bytes}'
else
  jq -cRs --arg mime "$mime" --arg hash "$hash" --argjson bytes "$bytes" \
    '{type:"text", text:., mime:$mime, hash:$hash, bytes:$bytes}' <"$tmp"
fi
