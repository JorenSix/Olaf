#!/bin/sh
set -eu
mkdir -p "$1"
cc -O3 -std=gnu11 -Isrc -Isrc/vendored/pffft support/eval/triplets/peaks.c \
 src/olaf_features.c src/olaf_config.c src/olaf_ep_extractor.c src/olaf_fp_extractor.c \
 src/olaf_max_filter_perceptual_van_herk.c src/olaf_spectral_frontend.c \
 src/vendored/pffft/pffft.c -lm -o "$1/peaks"
lm=src/vendored/lmdb
cc -O3 -c "$lm/mdb.c" -o "$1/mdb.o"
cc -O3 -c "$lm/midl.c" -o "$1/midl.o"
c++ -std=c++17 -O3 -I"$lm" support/eval/triplets/replay.cpp "$1/mdb.o" "$1/midl.o" -pthread -o "$1/replay"
