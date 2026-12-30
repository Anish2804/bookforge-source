#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout c3bc1352c3384abffdd3f4161c5ecdee25c9b675
exec tools/bf bench builds
