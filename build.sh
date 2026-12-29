#!/bin/sh
# Builds the firmware, then the screen app with the firmware inside, and puts the app where GitHub Pages serves it.
# Needs Python 3 and: pip install ziglang==0.17.1
set -e
cd "$(dirname "$0")"
sh firmware/build.sh
sh app/build.sh
cp app/screen_app.html docs/index.html
touch docs/.nojekyll
version="$(python3 -c "print(open('firmware/sampler.bin', 'rb').read()[0x120:0x148].split(b'\\0')[0].decode())")"
rm -rf dist; mkdir dist; cp firmware/sampler.bin "dist/$version.bin"
echo "Built $version"
