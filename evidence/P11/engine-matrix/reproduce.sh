#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout bd6e867da6c998b207999d325b664aa462e424ae
exec tools/bf bench matrix --profile native
