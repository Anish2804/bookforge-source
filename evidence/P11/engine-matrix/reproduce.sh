#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout f63d99e5fec94d56ffb9a52ee595b7a9b017adb9
exec tools/bf bench matrix --profile native
