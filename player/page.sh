#!/bin/sh
# Turns src/get.html into get_page.h, for get.c: page.sh FOLDER. Puts in our colors (theme/tokens.css) and the logo.
set -e
cd "$(dirname "$0")"
mkdir -p "$1"
awk '
  /^\/\*TOKENS\*\/$/ { while ((getline l < "../theme/tokens.css") > 0) { if (l ~ /^:root/) on = 1; if (on) print l; if (l ~ /^}/) on = 0 } next }
  { i = index($0, "<!--LOGO-->")
    if (i) { printf "%s", substr($0, 1, i - 1); while ((getline l < "../brand/logo.svg") > 0) print l; print substr($0, i + 11); next }
    print }' src/get.html > "$1/get_page"
(cd "$1" && xxd -i get_page) | sed 's/^unsigned char/static const unsigned char/; s/^unsigned int/static const unsigned/' > "$1/get_page.h"
